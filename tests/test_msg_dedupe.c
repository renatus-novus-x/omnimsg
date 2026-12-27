/*
  test_msg_dedupe.c - host-side unit tests for chat message-ID
  deduplication in omni_core.c: format_chat_packet(),
  parse_chat_packet_id() and the bounded seen-cache
  msg_seen_before(), plus duplicate remote-offer suppression
  in offer_add_remote().

  Background: on a LAN where sender and receiver are both
  dual-homed (wired + Wi-Fi on the same subnet), one broadcast
  chat packet is delivered twice and used to display twice.
  Chat packets now carry OM1|<nick>|#<msgid>|<text>, msgid
  being 16 hex digits (per-process boot value + per-message
  sequence); receivers drop (nick, msgid) pairs already seen.
  Legacy OM1|<nick>|<text> packets are still accepted and are
  never deduplicated.

  Build and run (host, from the repository root):
    cc -std=c99 -Wall -Wextra -Isrc tests/test_msg_dedupe.c -o test_msg_dedupe
    ./test_msg_dedupe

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

static void cache_clear(void) {
  memset(g_msg_seen, 0, sizeof(g_msg_seen));
  g_msg_seen_next = 0;
}

int main(void) {
  char pkt[MAX_PKT];
  char nick[MAX_NICK];
  char text[MAX_TEXT];
  uint32_t boot = 0, seq = 0;
  int has_id = -1;
  int i;

  /* Format + parse round trip, '|' inside the body kept. */
  format_chat_packet(pkt, (int)sizeof(pkt), "DESKTOP", "hello|world",
                     0x0123abcd, 42);
  CHECK(strcmp(pkt, "OM1|DESKTOP|#0123abcd0000002a|hello|world") == 0);
  CHECK(parse_chat_packet_id(pkt, nick, (int)sizeof(nick),
                             text, (int)sizeof(text),
                             &boot, &seq, &has_id) == 0);
  CHECK(strcmp(nick, "DESKTOP") == 0);
  CHECK(strcmp(text, "hello|world") == 0);
  CHECK(has_id == 1 && boot == 0x0123abcd && seq == 42);

  /* Duplicate delivery dropped; same text with a fresh ID and
     same ID from another nick both kept. */
  cache_clear();
  CHECK(msg_seen_before("DESKTOP", 0x0123abcd, 42) == 0);
  CHECK(msg_seen_before("DESKTOP", 0x0123abcd, 42) == 1);
  CHECK(msg_seen_before("DESKTOP", 0x0123abcd, 43) == 0);
  CHECK(msg_seen_before("A1993", 0x0123abcd, 42) == 0);

  /* Restart separation: same nick and sequence under a new
     boot value is a different message. */
  CHECK(msg_seen_before("DESKTOP", 0x99aabbcc, 42) == 0);
  CHECK(msg_seen_before("DESKTOP", 0x99aabbcc, 42) == 1);

  /* Legacy packet: parsed, no ID, body verbatim incl. '|'. */
  CHECK(parse_chat_packet_id("OM1|Old|hello|world",
                             nick, (int)sizeof(nick),
                             text, (int)sizeof(text),
                             &boot, &seq, &has_id) == 0);
  CHECK(has_id == 0);
  CHECK(strcmp(nick, "Old") == 0);
  CHECK(strcmp(text, "hello|world") == 0);

  /* Bodies that merely look id-ish stay legacy bodies. */
  CHECK(parse_chat_packet_id("OM1|Old|#123|hi",
                             nick, (int)sizeof(nick),
                             text, (int)sizeof(text),
                             &boot, &seq, &has_id) == 0);
  CHECK(has_id == 0 && strcmp(text, "#123|hi") == 0);
  CHECK(parse_chat_packet_id("OM1|Old|#0123abcd0000002g|hi",
                             nick, (int)sizeof(nick),
                             text, (int)sizeof(text),
                             &boot, &seq, &has_id) == 0);
  CHECK(has_id == 0 && strcmp(text, "#0123abcd0000002g|hi") == 0);

  /* Cache is bounded: after MSG_DEDUPE_SLOTS newer messages
     the oldest entry has been evicted (and only the oldest). */
  cache_clear();
  for (i = 0; i < MSG_DEDUPE_SLOTS + 1; i++) {
    CHECK(msg_seen_before("N", 7, (uint32_t)i) == 0);
  }
  CHECK(msg_seen_before("N", 7, 0) == 0); /* evicted */
  CHECK(msg_seen_before("N", 7, 2) == 1); /* still cached */
  CHECK(msg_seen_before("N", 7, MSG_DEDUPE_SLOTS) == 1);

  /* Duplicate remote offers: second delivery (even from the
     sender's other interface address) is not new; a different
     offer id from the same nick is. */
  memset(g_offers, 0, sizeof(g_offers));
  {
    struct in_addr wired, wifi;
    wired.s_addr = htonl(0xC0A80B0Fu); /* 192.168.11.15 */
    wifi.s_addr = htonl(0xC0A80B11u);  /* 192.168.11.17 */
    CHECK(offer_add_remote("DESKTOP", wired, 1234, 24251,
                           "a.txt", 10) == 1);
    CHECK(offer_add_remote("DESKTOP", wired, 1234, 24251,
                           "a.txt", 10) == 0);
    CHECK(offer_add_remote("DESKTOP", wifi, 1234, 24251,
                           "a.txt", 10) == 0);
    CHECK(offer_add_remote("DESKTOP", wifi, 1235, 24251,
                           "b.txt", 20) == 1);
    /* One entry for id 1234, host refreshed to the Wi-Fi copy. */
    {
      int count = 0;
      uint32_t host = 0;
      for (i = 0; i < MAX_OFFERS; i++) {
        if (g_offers[i].used && g_offers[i].id == 1234) {
          count++;
          host = g_offers[i].host.s_addr;
        }
      }
      CHECK(count == 1);
      CHECK(host == wifi.s_addr);
    }
  }

  if (failures == 0) {
    printf("test_msg_dedupe: all checks passed\n");
    return 0;
  }
  printf("test_msg_dedupe: %d failure(s)\n", failures);
  return 1;
}
