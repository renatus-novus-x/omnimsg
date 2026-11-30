/*
  test_self_filter.c - host-side unit tests for the self-
  reception filter in omni_core.c: is_self_packet(), the
  predicate omni_core_poll() applies to OM0/OM1/OM2O packets
  before peer_touch / on_chat / offer registration.

  A packet is "from myself" only when BOTH hold: the source
  address is one of this machine's own interface addresses,
  and the nick is byte-identical to ours (wire encoding). The
  cases below pin down the truth table:

    own address + own nick     -> self (drop)
    own address + other nick   -> peer (a sibling instance with
                                  a distinct --nick, or a relay-
                                  rig peer presented under this
                                  host's address)
    remote address + own nick  -> peer (another machine whose
                                  user chose the same nick)
    remote address + other     -> peer

  The local-address leg uses 127.0.0.1, which is a local
  address on every host; the remote leg uses 203.0.113.7
  (TEST-NET-3, RFC 5737), which is never a local address. The
  predicate's address probe is a UDP connect()+getsockname(),
  which sends nothing, so this test runs in the sandbox even
  though outbound sendto() is forbidden there. The send echo
  in omni_core_send_chat() is NOT exercised: it only fires
  after a successful sendto().

  Build and run (host, from the repository root):
    cc -std=c99 -Wall -Wextra -Isrc tests/test_self_filter.c -o test_self_filter
    ./test_self_filter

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

int main(void) {
  struct sockaddr_in loopback = make_addr(0x7f000001u, 24250);
  struct sockaddr_in remote = make_addr(0xcb007107u, 24250); /* 203.0.113.7 */

  /* omni_core_init() would fill this in; the predicate reads
     it directly. */
  snprintf(g_nick_wire, sizeof(g_nick_wire), "%s", "Tester");

  /* Sanity: the address leg itself, so a failure below can be
     attributed to the right half of the predicate. */
  CHECK(sock_is_local_ip(loopback.sin_addr.s_addr) == 1);
  CHECK(sock_is_local_ip(remote.sin_addr.s_addr) == 0);

  /* The truth table. */
  CHECK(is_self_packet(&loopback, "Tester") == 1);
  CHECK(is_self_packet(&loopback, "Sibling") == 0);
  CHECK(is_self_packet(&remote, "Tester") == 0);
  CHECK(is_self_packet(&remote, "Sibling") == 0);

  /* Defensive: NULL arguments are never "self". */
  CHECK(is_self_packet(NULL, "Tester") == 0);
  CHECK(is_self_packet(&loopback, NULL) == 0);

  if (failures == 0) {
    printf("test_self_filter: all cases passed\n");
    return 0;
  }
  printf("test_self_filter: %d failure(s)\n", failures);
  return 1;
}
