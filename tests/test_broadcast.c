/*
  test_broadcast.c - host-side unit tests for the broadcast
  destination handling in omni_core.c: the comma-separated list
  parser, the destination cap/dedupe, the summary string, and
  the directed-broadcast computation in net_compat.h.

  Build and run (host, from the repository root):
    cc -std=c99 -Wall -Wextra -Isrc tests/test_broadcast.c -o test_broadcast
    ./test_broadcast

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

/* Destinations are stored in network byte order; compare in
   host order for readability. */
static uint32_t dest_host_order(int idx) {
  return ntohl(g_dests[idx].sin_addr.s_addr);
}

int main(void) {
  /* ---- directed broadcast computation ---- */
  /* 192.168.11.22/24 -> 192.168.11.255 */
  CHECK(omni_directed_broadcast(0xC0A80B16u, 24) == 0xC0A80BFFu);
  /* 10.0.0.5/8 -> 10.255.255.255 */
  CHECK(omni_directed_broadcast(0x0A000005u, 8) == 0x0AFFFFFFu);
  /* 172.16.3.4/12 -> 172.31.255.255 */
  CHECK(omni_directed_broadcast(0xAC100304u, 12) == 0xAC1FFFFFu);
  /* 192.168.11.22/25 -> 192.168.11.127 */
  CHECK(omni_directed_broadcast(0xC0A80B16u, 25) == 0xC0A80B7Fu);
  /* /32 is the address itself; /0 is the limited broadcast */
  CHECK(omni_directed_broadcast(0xC0A80B16u, 32) == 0xC0A80B16u);
  CHECK(omni_directed_broadcast(0xC0A80B16u, 0) == 0xFFFFFFFFu);
  /* Out-of-range prefix lengths are clamped. */
  CHECK(omni_directed_broadcast(0xC0A80B16u, 40) == 0xC0A80B16u);
  CHECK(omni_directed_broadcast(0xC0A80B16u, -3) == 0xFFFFFFFFu);

  /* ---- list parsing ---- */
  CHECK(parse_broadcast_list("192.168.11.255", 24250) == 0);
  CHECK(g_ndests == 1);
  CHECK(dest_host_order(0) == 0xC0A80BFFu);
  CHECK(ntohs(g_dests[0].sin_port) == 24250);

  /* The limited broadcast must parse (it equals INADDR_NONE,
     which parse_ipv4 special-cases). */
  CHECK(parse_broadcast_list("255.255.255.255", 24250) == 0);
  CHECK(g_ndests == 1);
  CHECK(dest_host_order(0) == 0xFFFFFFFFu);

  /* Several entries, with spaces. */
  CHECK(parse_broadcast_list("192.168.11.255, 10.0.0.255", 24250) == 0);
  CHECK(g_ndests == 2);
  CHECK(dest_host_order(0) == 0xC0A80BFFu);
  CHECK(dest_host_order(1) == 0x0A0000FFu);

  /* Duplicates collapse into one destination. */
  CHECK(parse_broadcast_list("192.168.11.255,192.168.11.255", 24250) == 0);
  CHECK(g_ndests == 1);

  /* Summary string joins the effective destinations. */
  CHECK(parse_broadcast_list("192.168.11.255, 10.0.0.255", 24250) == 0);
  build_dests_summary();
  CHECK(strcmp(g_dests_summary, "192.168.11.255, 10.0.0.255") == 0);

  /* Invalid lists are rejected. */
  CHECK(parse_broadcast_list("not.an.ip", 24250) == -1);
  CHECK(parse_broadcast_list("", 24250) == -1);
  CHECK(parse_broadcast_list("192.168.11.255,", 24250) == -1);
  CHECK(parse_broadcast_list("192.168.11.255,,10.0.0.255", 24250) == -1);
  CHECK(parse_broadcast_list("192.168.11.255,bogus", 24250) == -1);
  CHECK(parse_broadcast_list(NULL, 24250) == -1);

  /* More than MAX_BCAST_DESTS entries are capped, not an error. */
  CHECK(parse_broadcast_list("10.0.0.255,10.0.1.255,10.0.2.255,10.0.3.255,"
                             "10.0.4.255,10.0.5.255,10.0.6.255,10.0.7.255,"
                             "10.0.8.255,10.0.9.255", 24250) == 0);
  CHECK(g_ndests == MAX_BCAST_DESTS);

  /* ---- automatic destinations ---- */
  /* Whatever the host offers, auto mode must end up with at
     least the fallback destination, and a printable summary. */
  build_auto_dests(24250);
  CHECK(g_ndests >= 1);
  build_dests_summary();
  CHECK(g_dests_summary[0] != '\0');

  if (failures == 0) {
    printf("test_broadcast: all checks passed (auto dests: %s)\n",
           g_dests_summary);
    return 0;
  }
  printf("test_broadcast: %d check(s) failed\n", failures);
  return 1;
}
