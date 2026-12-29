/*
  test_filetransfer.c - host-side end-to-end test of the TCP file
  transfer path (OM2G request / OM2D response) without UDP.

  The UDP offer exchange cannot run in every sandbox, so this test
  registers a local offer directly and drives serve_file_once() /
  download_file() over a loopback TCP connection (fork: the child
  serves, the parent downloads).

  Build and run (host, from the repository root):
    cc -std=c99 -Wall -Wextra -Isrc tests/test_filetransfer.c -o test_filetransfer
    ./test_filetransfer        (run it in a scratch directory)

  Exit status 0 means every case passed.
*/

#define OMNI_CORE_TEST_HOOKS 1
#define main omnimsg_app_main
#include "../src/omni_core.c"
#undef main

#include <sys/wait.h>

static int failures = 0;

#define CHECK(cond)                         \
  do {                                      \
    if (!(cond)) {                          \
      printf("FAIL %s:%d: %s\n", __FILE__, \
             __LINE__, #cond);              \
      failures++;                           \
    }                                       \
  } while (0)

static int write_test_file(const char *path, size_t size, unsigned seed) {
  FILE *fp = fopen(path, "wb");
  if (!fp) return -1;
  unsigned x = seed ? seed : 1;
  for (size_t i = 0; i < size; i++) {
    x = x * 1103515245u + 12345u;
    if (fputc((int)((x >> 16) & 0xFF), fp) == EOF) {
      fclose(fp);
      return -1;
    }
  }
  return fclose(fp) == 0 ? 0 : -1;
}

static int files_equal(const char *a, const char *b) {
  FILE *fa = fopen(a, "rb");
  FILE *fb = fopen(b, "rb");
  if (!fa || !fb) {
    if (fa) fclose(fa);
    if (fb) fclose(fb);
    return 0;
  }
  int eq = 1;
  for (;;) {
    int ca = fgetc(fa);
    int cb = fgetc(fb);
    if (ca != cb) { eq = 0; break; }
    if (ca == EOF) break;
  }
  fclose(fa);
  fclose(fb);
  return eq;
}

/* Serve one request in a child process; download in the parent. */
static int run_one_transfer(const char *srcpath, const char *name,
                            uint64_t size, uint32_t id,
                            const char *expect_out) {
  sock_t ls = socket(AF_INET, SOCK_STREAM, 0);
  if (ls == INVALID_SOCKET) return -1;

  int yes = 1;
  (void)setsockopt(ls, SOL_SOCKET, SO_REUSEADDR, (const char *)&yes,
                   (socklen_t)sizeof(yes));

  struct sockaddr_in local;
  memset(&local, 0, sizeof(local));
  local.sin_family = AF_INET;
  local.sin_addr.s_addr = htonl(INADDR_LOOPBACK);
  local.sin_port = htons(0); /* ephemeral */

  if (bind(ls, (struct sockaddr *)&local, (socklen_t)sizeof(local)) != 0 ||
      listen(ls, 1) != 0) {
    sock_close(ls);
    return -1;
  }
  socklen_t ll = (socklen_t)sizeof(local);
  if (getsockname(ls, (struct sockaddr *)&local, &ll) != 0) {
    sock_close(ls);
    return -1;
  }
  uint16_t port = ntohs(local.sin_port);

  if (offer_add_local("Tester", srcpath, id, port) != 0) {
    sock_close(ls);
    return -1;
  }

  pid_t pid = fork();
  if (pid == 0) {
    struct sockaddr_in cli;
    socklen_t cl = (socklen_t)sizeof(cli);
    sock_t c = accept(ls, (struct sockaddr *)&cli, &cl);
    int rc = (c == INVALID_SOCKET) ? -1 : serve_file_once(c);
    if (c != INVALID_SOCKET) sock_close(c);
    _exit(rc == 0 ? 0 : 2);
  }

  offer_t o;
  memset(&o, 0, sizeof(o));
  o.used = 1;
  o.is_local = 0;
  o.id = id;
  o.tcp_port = port;
  o.host.s_addr = htonl(INADDR_LOOPBACK);
  snprintf(o.nick, sizeof(o.nick), "%s", "Tester");
  snprintf(o.name, sizeof(o.name), "%s", name);
  o.size = size;

  int rc = download_file(&o);
  sock_close(ls);

  int status = 0;
  (void)waitpid(pid, &status, 0);
  if (rc != 0) return -1;
  if (!WIFEXITED(status) || WEXITSTATUS(status) != 0) return -1;
  return files_equal(srcpath, expect_out) ? 0 : -1;
}

int main(void) {
  /* Case 1: zero-byte file (must transfer successfully). */
  CHECK(write_test_file("t_empty.bin", 0, 7) == 0);
  CHECK(run_one_transfer("t_empty.bin", "t_empty.bin", 0, 101,
                         "recv_t_empty.bin") == 0);

  /* Case 2: small text-like file. */
  CHECK(write_test_file("t_small.bin", 1024, 42) == 0);
  CHECK(run_one_transfer("t_small.bin", "t_small.bin", 1024, 102,
                         "recv_t_small.bin") == 0);

  /* Case 3: 64 KiB binary. */
  CHECK(write_test_file("t_64k.bin", 65536, 1234) == 0);
  CHECK(run_one_transfer("t_64k.bin", "t_64k.bin", 65536, 103,
                         "recv_t_64k.bin") == 0);

  /* Case 4: 1 MiB binary. */
  CHECK(write_test_file("t_1m.bin", 1048576, 999) == 0);
  CHECK(run_one_transfer("t_1m.bin", "t_1m.bin", 1048576, 104,
                         "recv_t_1m.bin") == 0);

  /* Case 5: downloading the same name again must not overwrite the
     first copy; it must land in recv_<base>_1<ext> with equal
     content. */
  CHECK(run_one_transfer("t_small.bin", "t_small.bin", 1024, 105,
                         "recv_t_small_1.bin") == 0);
  CHECK(files_equal("t_small.bin", "recv_t_small.bin") == 1);

  /* Case 6: a size mismatch between offer and response is rejected.
     (Manually: register the local file under a different size by
     lying in the parent-side offer struct.) */
  {
    /* The server reports the real size (1024). The parent offer says
       2048, so download_file must fail and leave no output file. */
    sock_t ls = socket(AF_INET, SOCK_STREAM, 0);
    CHECK(ls != INVALID_SOCKET);
    int yes = 1;
    (void)setsockopt(ls, SOL_SOCKET, SO_REUSEADDR, (const char *)&yes,
                     (socklen_t)sizeof(yes));
    struct sockaddr_in local;
    memset(&local, 0, sizeof(local));
    local.sin_family = AF_INET;
    local.sin_addr.s_addr = htonl(INADDR_LOOPBACK);
    local.sin_port = htons(0);
    CHECK(bind(ls, (struct sockaddr *)&local, (socklen_t)sizeof(local)) == 0);
    CHECK(listen(ls, 1) == 0);
    socklen_t ll = (socklen_t)sizeof(local);
    CHECK(getsockname(ls, (struct sockaddr *)&local, &ll) == 0);
    uint16_t port = ntohs(local.sin_port);
    CHECK(offer_add_local("Tester", "t_small.bin", 106, port) == 0);

    pid_t pid = fork();
    if (pid == 0) {
      struct sockaddr_in cli;
      socklen_t cl = (socklen_t)sizeof(cli);
      sock_t c = accept(ls, (struct sockaddr *)&cli, &cl);
      int rc = (c == INVALID_SOCKET) ? -1 : serve_file_once(c);
      if (c != INVALID_SOCKET) sock_close(c);
      _exit(rc == 0 ? 0 : 2);
    }
    offer_t o;
    memset(&o, 0, sizeof(o));
    o.used = 1;
    o.id = 106;
    o.tcp_port = port;
    o.host.s_addr = htonl(INADDR_LOOPBACK);
    snprintf(o.name, sizeof(o.name), "%s", "t_mismatch.bin");
    o.size = 2048; /* the lie */
    remove("recv_t_mismatch.bin");
    remove("recv_t_mismatch.prt");
    CHECK(download_file(&o) != 0);
    FILE *probe = fopen("recv_t_mismatch.bin", "rb");
    CHECK(probe == NULL);
    if (probe) fclose(probe);
    sock_close(ls);
    int status = 0;
    (void)waitpid(pid, &status, 0);
  }

  if (failures == 0) {
    printf("test_filetransfer: all tests passed\n");
    return 0;
  }
  printf("test_filetransfer: %d failure(s)\n", failures);
  return 1;
}
