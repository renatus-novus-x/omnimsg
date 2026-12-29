/*
  test_transfer_nb.c - host-side test of the non-blocking
  transfer state machine (desktop path): chunked progress in
  bounded steps, completion callback, cancellation, stall
  timeout, and upload serving stepped alongside a reader.

  The server side is a forked child that dribbles the OM2D
  stream out slowly, so the parent can prove the download
  advances step by step (and that other work - here a counter
  standing in for chat handling - runs between steps) instead
  of blocking until the whole file has arrived.

  Build and run (host, from the repository root):
    cc -std=c99 -Wall -Wextra -Isrc tests/test_transfer_nb.c -o test_transfer_nb
    ./test_transfer_nb        (run it in a scratch directory)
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

static int g_complete_calls = 0;
static int g_complete_result = 99;
static uint64_t g_progress_last = 0;
static int g_progress_calls = 0;
static int g_progress_monotonic = 1;

static void t_complete(void *ud, uint32_t id, int result) {
  (void)ud; (void)id;
  g_complete_calls++;
  g_complete_result = result;
}

static void t_progress(void *ud, uint64_t done, uint64_t total) {
  (void)ud; (void)total;
  if (done < g_progress_last) {
    g_progress_monotonic = 0;
  }
  g_progress_last = done;
  g_progress_calls++;
}

static void reset_observers(void) {
  g_complete_calls = 0;
  g_complete_result = 99;
  g_progress_last = 0;
  g_progress_calls = 0;
  g_progress_monotonic = 1;
  memset(&g_cb, 0, sizeof(g_cb));
  g_cb.on_download_complete = t_complete;
  g_cb.on_download_progress = t_progress;
}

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

/* Listen on an ephemeral loopback port; returns the socket and
   stores the port. */
static sock_t listen_ephemeral(uint16_t *port_out) {
  sock_t ls = socket(AF_INET, SOCK_STREAM, 0);
  if (ls == INVALID_SOCKET) return INVALID_SOCKET;
  int yes = 1;
  (void)setsockopt(ls, SOL_SOCKET, SO_REUSEADDR, (const char *)&yes,
                   (socklen_t)sizeof(yes));
  struct sockaddr_in local;
  memset(&local, 0, sizeof(local));
  local.sin_family = AF_INET;
  local.sin_addr.s_addr = htonl(INADDR_LOOPBACK);
  local.sin_port = htons(0);
  if (bind(ls, (struct sockaddr *)&local, (socklen_t)sizeof(local)) != 0 ||
      listen(ls, 1) != 0) {
    sock_close(ls);
    return INVALID_SOCKET;
  }
  socklen_t ll = (socklen_t)sizeof(local);
  if (getsockname(ls, (struct sockaddr *)&local, &ll) != 0) {
    sock_close(ls);
    return INVALID_SOCKET;
  }
  *port_out = ntohs(local.sin_port);
  return ls;
}

static void make_remote_offer(offer_t *o, uint32_t id, uint16_t port,
                              const char *name, uint64_t size) {
  memset(o, 0, sizeof(*o));
  o->used = 1;
  o->is_local = 0;
  o->id = id;
  o->tcp_port = port;
  o->host.s_addr = htonl(INADDR_LOOPBACK);
  snprintf(o->nick, sizeof(o->nick), "%s", "Tester");
  snprintf(o->name, sizeof(o->name), "%s", name);
  o->size = size;
}

/* Child: accept, read OM2G, then dribble the OM2D stream out
   in small pieces with delays so the parent's state machine
   needs many steps. */
static void slow_server_child(sock_t ls, const char *path, uint32_t id,
                              const char *name, uint64_t size) {
  struct sockaddr_in cli;
  socklen_t cl = (socklen_t)sizeof(cli);
  sock_t c = accept(ls, (struct sockaddr *)&cli, &cl);
  if (c == INVALID_SOCKET) _exit(2);
  uint8_t req[8];
  if (sock_recv_all(c, req, (int)sizeof(req)) < 0) _exit(2);

  offer_t o;
  memset(&o, 0, sizeof(o));
  o.id = id;
  o.size = size;
  snprintf(o.name, sizeof(o.name), "%s", name);
  uint8_t hdr[18 + MAX_TEXT];
  int hdr_len = build_om2d_header(&o, hdr);
  if (sock_send_all(c, hdr, hdr_len) < 0) _exit(2);

  FILE *fp = fopen(path, "rb");
  if (!fp) _exit(2);
  uint8_t buf[4096];
  size_t n;
  while ((n = fread(buf, 1, sizeof(buf), fp)) > 0) {
    if (sock_send_all(c, buf, (int)n) < 0) _exit(2);
    usleep(2000); /* 2 ms per 4 KiB: a 256 KiB file takes ~130 ms */
  }
  fclose(fp);
  sock_close(c);
  _exit(0);
}

int main(void) {
  const uint64_t size = 262144; /* 256 KiB */
  CHECK(write_test_file("nb_src.bin", (size_t)size, 4242) == 0);

  /* Case 1: stepped download with progress + completion, and
     proof that steps return control while data is in flight. */
  {
    uint16_t port = 0;
    sock_t ls = listen_ephemeral(&port);
    CHECK(ls != INVALID_SOCKET);
    pid_t pid = fork();
    if (pid == 0) {
      slow_server_child(ls, "nb_src.bin", 201, "nb_src.bin", size);
    }
    offer_t o;
    make_remote_offer(&o, 201, port, "nb_src.bin", size);
    reset_observers();
    remove("recv_nb_src.bin");
    remove("recv_nb_src.prt");
    CHECK(start_download(&o) == 0);
    CHECK(download_active());
    int steps = 0;
    int interleaved = 0; /* stands in for chat handling */
    while (download_active() && steps < 100000) {
      dl_step();
      interleaved++;
      steps++;
      usleep(1000);
    }
    CHECK(steps > 10);          /* did not finish in one step */
    CHECK(interleaved == steps);
    CHECK(g_complete_calls == 1);
    CHECK(g_complete_result == 0);
    CHECK(g_progress_calls > 1);
    CHECK(g_progress_monotonic);
    CHECK(g_progress_last == size);
    CHECK(files_equal("nb_src.bin", "recv_nb_src.bin"));
    sock_close(ls);
    int status = 0;
    (void)waitpid(pid, &status, 0);
  }

  /* Case 2: cancel mid-download removes the partial file and
     completes with -1. */
  {
    uint16_t port = 0;
    sock_t ls = listen_ephemeral(&port);
    CHECK(ls != INVALID_SOCKET);
    pid_t pid = fork();
    if (pid == 0) {
      slow_server_child(ls, "nb_src.bin", 202, "nb_cancel.bin", size);
    }
    offer_t o;
    make_remote_offer(&o, 202, port, "nb_cancel.bin", size);
    reset_observers();
    remove("recv_nb_cancel.bin");
    remove("recv_nb_cancel.prt");
    CHECK(start_download(&o) == 0);
    /* Step until some data has landed. */
    for (int i = 0; i < 1000 && g_dl.done == 0; i++) {
      dl_step();
      usleep(1000);
    }
    CHECK(g_dl.done > 0);
    CHECK(g_dl.done < size);
    CHECK(omni_core_cancel_download() == 0);
    CHECK(!download_active());
    CHECK(g_complete_calls == 1);
    CHECK(g_complete_result == -1);
    FILE *probe = fopen("recv_nb_cancel.prt", "rb");
    CHECK(probe == NULL);
    if (probe) fclose(probe);
    probe = fopen("recv_nb_cancel.bin", "rb");
    CHECK(probe == NULL);
    if (probe) fclose(probe);
    CHECK(omni_core_cancel_download() == -1); /* nothing active */
    sock_close(ls);
    int status = 0;
    (void)waitpid(pid, &status, 0);
  }

  /* Case 3: stall timeout aborts a download that stops
     making progress. */
  {
    uint16_t port = 0;
    sock_t ls = listen_ephemeral(&port);
    CHECK(ls != INVALID_SOCKET);
    pid_t pid = fork();
    if (pid == 0) {
      /* Accept and then say nothing. */
      struct sockaddr_in cli;
      socklen_t cl = (socklen_t)sizeof(cli);
      sock_t c = accept(ls, (struct sockaddr *)&cli, &cl);
      if (c != INVALID_SOCKET) {
        sleep(5);
        sock_close(c);
      }
      _exit(0);
    }
    offer_t o;
    make_remote_offer(&o, 203, port, "nb_stall.bin", size);
    reset_observers();
    CHECK(start_download(&o) == 0);
    dl_step(); /* connect / send request */
    /* Pretend the last progress was long ago. */
    g_dl.last_progress_ms = now_ms() - (XFER_STALL_MS + 1000);
    dl_step();
    CHECK(!download_active());
    CHECK(g_complete_calls == 1);
    CHECK(g_complete_result == -1);
    sock_close(ls);
    kill(pid, SIGKILL);
    int status = 0;
    (void)waitpid(pid, &status, 0);
  }

  /* Case 4: upload serving stepped alongside a slow reader;
     progress fires and the bytes arrive intact. */
  {
    CHECK(offer_add_local("Tester", "nb_src.bin", 204, 0) == 0);
    uint16_t port = 0;
    sock_t ls = listen_ephemeral(&port);
    CHECK(ls != INVALID_SOCKET);

    sock_t cli = socket(AF_INET, SOCK_STREAM, 0);
    CHECK(cli != INVALID_SOCKET);
    struct sockaddr_in addr;
    memset(&addr, 0, sizeof(addr));
    addr.sin_family = AF_INET;
    addr.sin_port = htons(port);
    addr.sin_addr.s_addr = htonl(INADDR_LOOPBACK);
    CHECK(connect(cli, (struct sockaddr *)&addr,
                  (socklen_t)sizeof(addr)) == 0);

    struct sockaddr_in from;
    socklen_t fl = (socklen_t)sizeof(from);
    sock_t srv = accept(ls, (struct sockaddr *)&from, &fl);
    CHECK(srv != INVALID_SOCKET);
    (void)sock_set_nonblock(srv);
    (void)sock_set_nonblock(cli);
    reset_observers();
    g_cb.on_upload_progress = t_progress;
    start_upload_pull(srv);

    uint8_t req[8];
    memcpy(req, "OM2G", 4);
    write_be32(req + 4, 204);
    CHECK(sock_send_all(cli, req, (int)sizeof(req)) == (int)sizeof(req));

    /* Drain the response slowly, stepping the upload between
       reads; collect everything and verify the payload. */
    static uint8_t got[18 + 64 + 262144];
    size_t got_len = 0;
    int steps = 0;
    while (upload_active() && steps < 100000) {
      ul_step();
      steps++;
      uint8_t buf[8192];
      int n = (int)recv(cli, (char *)buf, sizeof(buf), 0);
      if (n > 0 && got_len + (size_t)n <= sizeof(got)) {
        memcpy(got + got_len, buf, (size_t)n);
        got_len += (size_t)n;
      }
      usleep(500);
    }
    /* Final drain. */
    for (;;) {
      uint8_t buf[8192];
      int n = (int)recv(cli, (char *)buf, sizeof(buf), 0);
      if (n <= 0) break;
      if (got_len + (size_t)n <= sizeof(got)) {
        memcpy(got + got_len, buf, (size_t)n);
        got_len += (size_t)n;
      }
    }
    CHECK(g_ul_last_result == 0);
    CHECK(g_progress_calls > 1);
    CHECK(g_progress_last == size);
    CHECK(got_len > 18);
    CHECK(memcmp(got, "OM2D", 4) == 0);
    uint16_t nlen = read_be16(got + 16);
    CHECK(got_len == 18u + nlen + (size_t)size);
    {
      FILE *fp = fopen("nb_src.bin", "rb");
      static uint8_t want[262144];
      CHECK(fp != NULL);
      CHECK(fread(want, 1, sizeof(want), fp) == sizeof(want));
      fclose(fp);
      CHECK(memcmp(got + 18 + nlen, want, (size_t)size) == 0);
    }
    sock_close(cli);
    sock_close(ls);
  }

  /* Case 5: a download larger than the free disk space is
     refused before connecting. */
  {
    offer_t o;
    make_remote_offer(&o, 205, 9, "nb_huge.bin", UINT64_MAX / 2);
    reset_observers();
    CHECK(start_download(&o) != 0);
    CHECK(!download_active());
    CHECK(g_complete_calls == 0);
  }

  if (failures == 0) {
    printf("test_transfer_nb: all tests passed\n");
    return 0;
  }
  printf("test_transfer_nb: %d failure(s)\n", failures);
  return 1;
}
