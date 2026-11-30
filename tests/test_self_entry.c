/*
  test_self_entry.c - host-side unit tests for the member
  list's self entry in omni_core.c: self_register() and its
  presentation through omni_core_peer_count() /
  omni_core_peer_at().

  The core registers this node's own entry locally at init
  (NOT via the packet path - own packets are dropped by
  is_self_packet), so Members shows the local user on every
  platform. The cases below pin down:

    - before registration the table is empty;
    - after self_register() the self entry is index 0, with
      is_self set, our nick, and a printable address (the
      route/interface probes may legitimately yield 0.0.0.0
      on a host with no usable interface, so the exact value
      is not pinned - only that the string is present);
    - a remote peer learned via peer_touch() follows the
      self entry and is NOT marked self;
    - the expiry sweep removes the stale remote peer but
      never the self entry, however old its last_seen is.

  omni_core_init() is not called (it would need sockets and
  a live sendto for the first hello); the test drives the
  same statics init sets up. g_ndests is left at 0, so
  self_register() takes its interface-address fallback -
  the address-selection order itself is platform probing,
  not decision logic.

  Build and run (host, from the repository root):
    cc -std=c99 -Wall -Wextra -Isrc tests/test_self_entry.c -o test_self_entry
    ./test_self_entry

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

int main(void) {
  const omni_peer_info *p;

  /* ---- before registration: empty table ---- */
  memset(g_peers, 0, sizeof(g_peers));
  memset(&g_self_peer, 0, sizeof(g_self_peer));
  g_self_valid = 0;
  snprintf(g_nick_local, sizeof(g_nick_local), "%s", "Tester");
  g_ndests = 0;
  CHECK(omni_core_peer_count() == 0);
  CHECK(omni_core_peer_at(0) == NULL);

  /* ---- after self_register(): self at index 0 ---- */
  self_register();
  CHECK(g_self_valid == 1);
  CHECK(omni_core_peer_count() == 1);
  p = omni_core_peer_at(0);
  CHECK(p != NULL);
  CHECK(p && p->is_self == 1);
  CHECK(p && strcmp(p->nick, "Tester") == 0);
  CHECK(p && p->ip[0] != '\0'); /* dotted string, possibly
                                   "0.0.0.0" on an interfaceless
                                   host - not pinned further */
  CHECK(omni_core_peer_at(1) == NULL);
  CHECK(omni_core_peer_at(-1) == NULL);

  /* ---- a remote peer follows, unmarked ---- */
  CHECK(peer_touch("192.168.11.21", "Human68k") == 1);
  CHECK(omni_core_peer_count() == 2);
  p = omni_core_peer_at(0);
  CHECK(p && p->is_self == 1);
  p = omni_core_peer_at(1);
  CHECK(p != NULL);
  CHECK(p && p->is_self == 0);
  CHECK(p && strcmp(p->nick, "Human68k") == 0);
  CHECK(p && strcmp(p->ip, "192.168.11.21") == 0);
  CHECK(omni_core_peer_at(2) == NULL);

  /* Refreshing the remote peer creates nothing new. */
  CHECK(peer_touch("192.168.11.21", "Human68k") == 0);
  CHECK(omni_core_peer_count() == 2);

  /* ---- expiry: the remote goes, self stays ---- */
  {
    int i;
    for (i = 0; i < MAX_PEERS; i++) {
      if (g_peers[i].ip[0]) {
        g_peers[i].last_seen =
            (long)time(NULL) - (PEER_EXPIRE_SEC + 60);
      }
    }
  }
  g_self_peer.last_seen = (long)time(NULL) - (PEER_EXPIRE_SEC + 60);
  peers_expire();
  CHECK(omni_core_peer_count() == 1);
  p = omni_core_peer_at(0);
  CHECK(p && p->is_self == 1);
  CHECK(p && strcmp(p->nick, "Tester") == 0);
  CHECK(omni_core_peer_at(1) == NULL);

  if (failures == 0) {
    printf("test_self_entry: all cases passed\n");
    return 0;
  }
  printf("test_self_entry: %d failure(s)\n", failures);
  return 1;
}
