/*
  test_presence.c - host-side unit tests for the presence fast
  response in omni_core.c: peer_touch() reporting newly learned
  peers, and the hello-reply scheduler (queueing, dedupe, cap,
  jitter range).

  The actual unicast send is not exercised: process_hello_
  replies() needs a live UDP socket, and the build sandbox may
  forbid outbound UDP entirely. What is verified here is the
  decision logic that omni_core_poll() drives - who gets a
  reply, when, and that the queue cannot grow without bound.

  Build and run (host, from the repository root):
    cc -std=c99 -Wall -Wextra -Isrc tests/test_presence.c -o test_presence
    ./test_presence

  Exit status 0 means every case passed.
*/

#define main omnimsg_app_main
#include "../src/omni_core.c"
#undef main

static int failures = 0;

#define CHECK(cond)                         \
  do {                                      \
    if (!(cond)) {                          \
      printf("FAIL %s:%d: %s\n", __FILE__, \
             __LINE__, #cond);              \
      failures++;                           \
    }                                       \
  } while (0)

static struct sockaddr_in make_addr(uint32_t ip_host_order,
                                    uint16_t port) {
  struct sockaddr_in a;
  memset(&a, 0, sizeof(a));
  a.sin_family = AF_INET;
  a.sin_addr.s_addr = htonl(ip_host_order);
  a.sin_port = htons(port);
  return a;
}

static int replies_used(void) {
  int n = 0;
  int i;
  for (i = 0; i < HELLO_REPLY_SLOTS; i++) {
    if (g_hello_replies[i].used) n++;
  }
  return n;
}

int main(void) {
  /* ---- peer_touch: new vs refresh ---- */
  memset(g_peers, 0, sizeof(g_peers));
  CHECK(peer_touch("192.168.11.21", "Human68k") == 1);
  CHECK(peer_touch("192.168.11.21", "Human68k") == 0); /* refresh */
  /* Same address, different nick: a distinct peer (keyed by
     (ip, nick)), so this is a new learning too. */
  CHECK(peer_touch("192.168.11.21", "SX-Window") == 1);
  CHECK(peer_touch("192.168.11.22", "Human68k") == 1);
  CHECK(peer_touch(NULL, "x") == 0);
  CHECK(peer_touch("192.168.11.23", "") == 0);
  CHECK(omni_core_peer_count() == 3);

  /* ---- reply scheduling ---- */
  memset(g_hello_replies, 0, sizeof(g_hello_replies));
  g_rng_state = 12345u;
  {
    struct sockaddr_in a = make_addr(0xC0A80B15u, 24250);
    uint32_t before = now_ms();
    schedule_hello_reply(&a);
    uint32_t after = now_ms();
    CHECK(replies_used() == 1);
    /* Due time is now + 50..300 ms of jitter. */
    CHECK((int32_t)(g_hello_replies[0].due_ms - before) >= 50);
    CHECK((int32_t)(g_hello_replies[0].due_ms - after) <= 300);
    /* Same peer again: merged, no second slot. */
    schedule_hello_reply(&a);
    CHECK(replies_used() == 1);
    /* A different source port is a different peer endpoint. */
    {
      struct sockaddr_in b = make_addr(0xC0A80B15u, 24251);
      schedule_hello_reply(&b);
      CHECK(replies_used() == 2);
    }
  }

  /* Jitter stays inside 50..300 ms over many draws. */
  {
    int i;
    for (i = 0; i < 200; i++) {
      struct sockaddr_in a = make_addr(0x0A000001u + (uint32_t)i, 24250);
      uint32_t before, after;
      memset(g_hello_replies, 0, sizeof(g_hello_replies));
      before = now_ms();
      schedule_hello_reply(&a);
      after = now_ms();
      CHECK(replies_used() == 1);
      CHECK((int32_t)(g_hello_replies[0].due_ms - before) >= 50);
      CHECK((int32_t)(g_hello_replies[0].due_ms - after) <= 300);
    }
  }

  /* ---- cap: a full table drops further replies silently ---- */
  memset(g_hello_replies, 0, sizeof(g_hello_replies));
  {
    int i;
    for (i = 0; i < HELLO_REPLY_SLOTS; i++) {
      struct sockaddr_in a =
          make_addr(0x0A000100u + (uint32_t)i, 24250);
      schedule_hello_reply(&a);
    }
    CHECK(replies_used() == HELLO_REPLY_SLOTS);
    {
      struct sockaddr_in extra = make_addr(0x0A0001FFu, 24250);
      schedule_hello_reply(&extra);
      CHECK(replies_used() == HELLO_REPLY_SLOTS);
    }
  }

  /* ---- processing with no socket keeps the queue intact ---- */
  g_udp = INVALID_SOCKET;
  process_hello_replies();
  CHECK(replies_used() == HELLO_REPLY_SLOTS);

  if (failures == 0) {
    printf("test_presence: all cases passed\n");
    return 0;
  }
  printf("test_presence: %d failure(s)\n", failures);
  return 1;
}
