/*
  omni_core.c
  Omni Messenger (omnimsg) - UI-independent core. See omni_core.h.

  This is the protocol/transfer half of the original omnimsg.c,
  with all printing replaced by callbacks and all input removed.
  The console frontend (omnimsg.c) reproduces the classic
  interactive behaviour on top of this API.

  Wire protocol (docs/protocol.md):
    chat     OM1|<nick>|#<msgid>|<text>   (msgid: 16 hex digits,
             boot value + sequence; legacy OM1|<nick>|<text>
             without a msgid is still accepted, undeduplicated)
    offer    OM2O|<nick>|<id>|<tcp_port>|<name>|<size>
             (tcp_port 0 = reverse fetch: the server cannot
             accept TCP connections; see OM2R)
    presence OM0|<nick>            (hello; also learned from OM1/OM2O)
    reverse  OM2R|<id>|<ip>|<tcp_port>
             (fetch request for a port-0 offer: the server
             connects OUT to ip:tcp_port and pushes the file)
    TCP      "OM2G"+u32 id / "OM2D"+u32 id+u64 size+u16 len+name+data
  All wire text is Shift_JIS; integers in the TCP header are
  big-endian and encoded byte by byte (net_serialize.h).
*/

/* gethostname() needs the default feature set under -std=c99. */
#if !defined(_WIN32) && !defined(__human68k__) && !defined(_DEFAULT_SOURCE)
  #define _DEFAULT_SOURCE 1
#endif

#include "omni_core.h"
#include "net_compat.h"
#include "net_serialize.h"
#include "recv_name.h"
#include "sjis.h"

#include <stdarg.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <time.h>

#if defined(_WIN32)
  #include <windows.h>
#else
  #include <unistd.h>
  #include <poll.h>
  #include <signal.h>
#endif

#if defined(__human68k__)
  #include <x68k/iocs.h>
#endif

#define DEFAULT_PORT 24250
#define MAX_NICK OMNI_MAX_NICK
#define MAX_TEXT OMNI_MAX_TEXT
#define MAX_PKT  768
#define MAX_OFFERS OMNI_MAX_OFFERS
#define MAX_PEERS OMNI_MAX_PEERS
#define OM_MAX_PATH 260

#define HELLO_INTERVAL_SEC 45
#define PEER_EXPIRE_SEC 135
#define HELLO_STARTUP_RESEND_MS 5000
#define HELLO_REPLY_SLOTS 8
#define HELLO_REPLY_JITTER_MIN_MS 50
#define HELLO_REPLY_JITTER_SPAN_MS 251 /* 50..300 ms */

typedef struct {
  int used;
  int is_local; /* 1 if we can serve this file */
  uint32_t id;
  uint16_t tcp_port;
  struct in_addr host;
  char nick[MAX_NICK];
  char name[MAX_TEXT];
  char path[OM_MAX_PATH];
  uint64_t size;
} offer_t;

/* ---------------- core state ---------------- */

static omni_callbacks g_cb;
static int g_ready = 0;
static sock_t g_udp = INVALID_SOCKET;
static offer_t g_offers[MAX_OFFERS];
static sock_t g_tcp_listen = INVALID_SOCKET;
/* Broadcast destinations: OM0/OM1/OM2O are sent to every entry.
   Built in omni_core_init() from cfg->broadcast (an explicit
   comma-separated list) or automatically (the subnet-directed
   broadcast of each local interface, falling back to
   255.255.255.255). See docs/protocol.md. */
#define MAX_BCAST_DESTS 8
static struct sockaddr_in g_dests[MAX_BCAST_DESTS];
static int g_ndests = 0;
static char g_dests_summary[MAX_BCAST_DESTS * 16 + 8];
static char g_nick_wire[MAX_NICK];
static char g_nick_local[OMNI_MAX_NICK * 2];
static uint16_t g_tcp_port = 0;
static omni_peer_info g_peers[MAX_PEERS];
/* This node's own member-list entry, registered locally by
   self_register() during omni_core_init(). Deliberately NOT a
   g_peers[] slot: the peer table is driven by received packets
   (peer_touch) and the expiry sweep, while the self entry must
   be neither refreshed by packets (own packets are dropped by
   is_self_packet before they can reach the table) nor expired.
   omni_core_peer_count()/omni_core_peer_at() present it as
   index 0, ahead of the remote peers. */
static omni_peer_info g_self_peer;
static int g_self_valid = 0;
static omni_offer_info g_offer_view[MAX_OFFERS];
static time_t g_last_hello = 0;

/* Presence fast response (see docs/protocol.md): unicast OM0
   replies owed to peers we have just learned from their OM0.
   Each slot is one peer address plus the millisecond time at
   which the reply may be sent (a small jitter spreads replies
   when many peers appear at once). */
typedef struct {
  int used;
  struct sockaddr_in addr;
  uint32_t due_ms;
} hello_reply_t;
static hello_reply_t g_hello_replies[HELLO_REPLY_SLOTS];
static uint32_t g_rng_state = 0;
/* Chat message-ID deduplication: a dual-homed sender/receiver
   pair delivers the same broadcast twice (once per interface
   pair), so every chat packet carries a message ID - a random
   per-process boot value plus a per-message sequence - and
   receivers drop (nick, msgid) pairs already seen. The nick,
   not the source address, is part of the key: duplicates may
   arrive from different interface addresses of the sender.
   Modelled on IP Messenger, whose packets carry a packet
   number and whose receiver keeps a cache of seen packets. */
#define MSG_DEDUPE_SLOTS 128
typedef struct {
  int used;
  char nick[MAX_NICK];
  uint32_t boot;
  uint32_t seq;
} msg_seen_t;
static msg_seen_t g_msg_seen[MSG_DEDUPE_SLOTS];
static int g_msg_seen_next = 0;
static uint32_t g_msg_boot = 0;
static uint32_t g_msg_seq = 0;
/* One-shot startup re-send of the hello, HELLO_STARTUP_RESEND_MS
   after init (0 = not pending). */
static uint32_t g_startup_resend_due_ms = 0;

/* Monotonic milliseconds for sub-second scheduling. Unsigned
   32-bit; all due-time comparisons use signed differences, so
   wraparound is harmless. */
static uint32_t now_ms(void) {
#if defined(_WIN32)
  return (uint32_t)GetTickCount();
#elif defined(__human68k__)
  /* IOCS _ONTIME (D0=0x7F) returns centiseconds in D0. */
  uint32_t cs;
  __asm__ volatile(
    "moveq  #0x7F,%%d0 \n\t"
    "trap   #15        \n\t"
    "move.l %%d0,%0    \n\t"
    : "=d"(cs)
    :
    : "d0", "d1", "a0", "cc", "memory");
  return cs * 10u;
#else
  struct timespec ts;
  if (clock_gettime(CLOCK_MONOTONIC, &ts) != 0) {
    return (uint32_t)time(NULL) * 1000u;
  }
  return (uint32_t)((uint64_t)ts.tv_sec * 1000u +
                    (uint64_t)ts.tv_nsec / 1000000u);
#endif
}

static int time_due(uint32_t due_ms, uint32_t now) {
  return (int32_t)(due_ms - now) <= 0;
}

/* Small LCG for the reply jitter; no library dependency and no
   need for cryptographic quality. Seeded once in init. */
static uint32_t rng_next(void) {
  g_rng_state = g_rng_state * 1664525u + 1013904223u;
  return g_rng_state >> 16;
}

/* ---------------- notice helper ---------------- */

static void noticef(const char *fmt, ...) {
  char buf[MAX_TEXT * 2 + 256];
  va_list ap;
  if (!g_cb.on_notice) {
    return;
  }
  va_start(ap, fmt);
  vsnprintf(buf, sizeof(buf), fmt, ap);
  va_end(ap);
  g_cb.on_notice(g_cb.ud, buf);
}

/* ---------------- small helpers ---------------- */

static const char *file_basename(const char *path) {
  const char *base = path ? path : "file";
  /* Shift_JIS aware: a '\\' byte can be the trail byte of a
     2-byte character in the file name itself, so walk character
     by character and only test bytes at character boundaries. */
  for (const char *p = base; p && *p; p += sjis_char_len(p)) {
    if (*p == '/' || *p == '\\' || *p == ':') {
      base = p + 1;
    }
  }
  return (base && *base) ? base : "file";
}

static int parse_ipv4(const char *s, uint32_t *out_addr_be) {
  /* inet_addr() returns INADDR_NONE on failure, but 255.255.255.255 is also INADDR_NONE. */
  if (!s || !out_addr_be) {
    return -1;
  }
  uint32_t a = (uint32_t)inet_addr(s);
  if (a == (uint32_t)INADDR_NONE && strcmp(s, "255.255.255.255") != 0) {
    return -1;
  }
  *out_addr_be = a;
  return 0;
}

/* Add one broadcast destination (network-byte-order address).
   Duplicates and entries beyond MAX_BCAST_DESTS are dropped. */
static void dest_add(uint32_t addr_be, uint16_t port) {
  int i;
  for (i = 0; i < g_ndests; i++) {
    if (g_dests[i].sin_addr.s_addr == addr_be) {
      return;
    }
  }
  if (g_ndests >= MAX_BCAST_DESTS) {
    return;
  }
  memset(&g_dests[g_ndests], 0, sizeof(g_dests[g_ndests]));
  g_dests[g_ndests].sin_family = AF_INET;
  g_dests[g_ndests].sin_port = htons(port);
  g_dests[g_ndests].sin_addr.s_addr = addr_be;
  g_ndests++;
}

/* Parse a comma-separated IPv4 list ("192.168.11.255, 10.0.0.255")
   into g_dests. Spaces around entries are allowed. Returns 0 on
   success, -1 if any entry is invalid or the list is empty. */
static int parse_broadcast_list(const char *s, uint16_t port) {
  char buf[256];
  char *p;
  if (!s || strlen(s) >= sizeof(buf)) {
    return -1;
  }
  strcpy(buf, s);
  g_ndests = 0;
  p = buf;
  for (;;) {
    char *comma = strchr(p, ',');
    char *tok_end = comma ? comma : p + strlen(p);
    char *a = p;
    char *b = tok_end;
    uint32_t addr_be = 0;
    while (a < b && (*a == ' ' || *a == '\t')) {
      a++;
    }
    while (b > a && (b[-1] == ' ' || b[-1] == '\t')) {
      b--;
    }
    if (a == b) {
      return -1; /* empty entry */
    }
    *b = '\0';
    if (parse_ipv4(a, &addr_be) != 0) {
      return -1;
    }
    dest_add(addr_be, port);
    if (!comma) {
      break;
    }
    p = comma + 1;
  }
  return (g_ndests > 0) ? 0 : -1;
}

/* Automatic destinations: the subnet-directed broadcast of each
   local interface (net_broadcast_addrs in net_compat.h). Falls
   back to the single destination 255.255.255.255 when the
   platform cannot determine any. */
static void build_auto_dests(uint16_t port) {
  uint32_t addrs[OMNI_MAX_BCAST_ADDRS];
  int n = net_broadcast_addrs(addrs, OMNI_MAX_BCAST_ADDRS);
  int i;
  g_ndests = 0;
  for (i = 0; i < n; i++) {
    dest_add(addrs[i], port);
  }
  if (g_ndests == 0) {
    uint32_t addr_be = 0;
    if (parse_ipv4("255.255.255.255", &addr_be) == 0) {
      dest_add(addr_be, port);
    }
  }
}

/* "192.168.11.255, 10.0.0.255" form of g_dests, for banners. */
static void build_dests_summary(void) {
  int off = 0;
  int i;
  g_dests_summary[0] = '\0';
  if (g_ndests == 0) {
    snprintf(g_dests_summary, sizeof(g_dests_summary), "(none)");
    return;
  }
  for (i = 0; i < g_ndests; i++) {
    const unsigned char *b =
        (const unsigned char *)&g_dests[i].sin_addr.s_addr;
    int w = snprintf(g_dests_summary + off,
                     sizeof(g_dests_summary) - (size_t)off,
                     "%s%u.%u.%u.%u", (i > 0) ? ", " : "",
                     (unsigned)b[0], (unsigned)b[1], (unsigned)b[2],
                     (unsigned)b[3]);
    if (w < 0) {
      break;
    }
    off += w;
    if ((size_t)off >= sizeof(g_dests_summary)) {
      break;
    }
  }
}

/* Send one text packet to every broadcast destination. A failure
   on one destination does not stop the others (on X68000 the
   socket is non-blocking, so a failed sendto returns at once).
   Returns 0 if at least one send succeeded, -1 otherwise. */
static int sendto_all_dests(sock_t s, const char *pkt) {
  int ok = 0;
  int i;
  for (i = 0; i < g_ndests; i++) {
    if (sendto(s, pkt, (int)strlen(pkt), 0,
               (const struct sockaddr *)&g_dests[i],
               (socklen_t)sizeof(g_dests[i])) >= 0) {
      ok = 1;
    }
  }
  return ok ? 0 : -1;
}

/* Copy src into dst, truncating at dst_size - 1 bytes. The cut
   may split a character; callers that care follow up with
   text_truncate_local() / sjis_truncate(). */
static void copy_bounded(char *dst, int dst_size, const char *src) {
  int n = (int)strlen(src);
  if (n > dst_size - 1) {
    n = dst_size - 1;
  }
  memcpy(dst, src, (size_t)n);
  dst[n] = '\0';
}

/* ---------------- chat protocol ----------------
   Packet: OM1|<nick>|#<msgid>|<text>
     msgid is 16 lowercase hex digits: a random per-process
     boot value (8) followed by a per-message sequence (8).
   Legacy packets without the msgid field, OM1|<nick>|<text>,
   are still accepted (displayed, never deduplicated).
   Nick and text are Shift_JIS; the msgid is ASCII hex.
*/

static void format_chat_packet(char *out, int out_size,
                               const char *nick, const char *text,
                               uint32_t boot, uint32_t seq) {
  if (!out || out_size <= 0) {
    return;
  }
  if (!nick) {
    nick = "anon";
  }
  if (!text) {
    text = "";
  }
  /* Strip CR/LF from text. */
  char tmp[MAX_TEXT];
  int j = 0;
  for (int i = 0; text[i] && j < (int)sizeof(tmp) - 1; i++) {
    char c = text[i];
    if (c == '\r' || c == '\n') {
      continue;
    }
    tmp[j++] = c;
  }
  tmp[j] = '\0';
  /* The '#' + 16 hex digits field cannot be mistaken for the
     start of a legacy message body except by a body literally
     beginning "#<16 hex digits>|", which a legacy sender would
     have to type on purpose; see docs/protocol.md. ASCII hex
     only, so the field is Shift_JIS safe by construction. */
  snprintf(out, (size_t)out_size, "OM1|%s|#%08x%08x|%s", nick,
           (unsigned)boot, (unsigned)seq, tmp);
}

static int hex_digit_val(char c) {
  if (c >= '0' && c <= '9') return c - '0';
  if (c >= 'a' && c <= 'f') return c - 'a' + 10;
  if (c >= 'A' && c <= 'F') return c - 'A' + 10;
  return -1;
}

/* Parse OM1. On success returns 0; *has_id is 1 when a msgid
   field was present (boot/seq filled), 0 for a legacy packet. */
static int parse_chat_packet_id(const char *pkt,
                                char *nick_out, int nick_out_size,
                                char *text_out, int text_out_size,
                                uint32_t *boot_out, uint32_t *seq_out,
                                int *has_id_out) {
  if (!pkt || !nick_out || !text_out || nick_out_size <= 0 || text_out_size <= 0) {
    return -1;
  }
  nick_out[0] = '\0';
  text_out[0] = '\0';
  if (has_id_out) *has_id_out = 0;

  if (strncmp(pkt, "OM1|", 4) != 0) {
    return -1;
  }

  const char *p = pkt + 4;
  /* The nickname is Shift_JIS: a '|' byte can be the trail byte
     of a 2-byte character, so the separator must be searched at
     character boundaries only. */
  const char *bar = sjis_strchr(p, '|');
  if (!bar) {
    return -1;
  }

  int nlen = (int)(bar - p);
  if (nlen <= 0) {
    return -1;
  }
  if (nlen >= nick_out_size) {
    nlen = nick_out_size - 1;
  }
  memcpy(nick_out, p, (size_t)nlen);
  nick_out[nlen] = '\0';
  sjis_truncate(nick_out, (size_t)(nick_out_size - 1));

  p = bar + 1;
  /* Optional msgid field: '#' + exactly 16 hex digits + '|'.
     Anything else means the rest of the packet is the body of
     a legacy packet, '|' characters included. */
  if (p[0] == '#' && strlen(p) >= 18 && p[17] == '|') {
    uint32_t boot = 0, seq = 0;
    int ok = 1;
    int i;
    for (i = 0; i < 8; i++) {
      int v = hex_digit_val(p[1 + i]);
      if (v < 0) { ok = 0; break; }
      boot = (boot << 4) | (uint32_t)v;
    }
    if (ok) {
      for (i = 0; i < 8; i++) {
        int v = hex_digit_val(p[9 + i]);
        if (v < 0) { ok = 0; break; }
        seq = (seq << 4) | (uint32_t)v;
      }
    }
    if (ok) {
      if (boot_out) *boot_out = boot;
      if (seq_out) *seq_out = seq;
      if (has_id_out) *has_id_out = 1;
      p += 18;
    }
  }

  {
    int tlen = (int)strlen(p);
    if (tlen >= text_out_size) {
      tlen = text_out_size - 1;
    }
    memcpy(text_out, p, (size_t)tlen);
    text_out[tlen] = '\0';
    sjis_truncate(text_out, (size_t)(text_out_size - 1));
  }
  return 0;
}

/* 1 when (nick, boot, seq) was already seen - a duplicate
   delivery of the same message, dropped by the caller.
   Otherwise records it in the bounded ring cache (oldest
   entry evicted) and returns 0. The nick is the wire nick,
   compared byte-wise like is_self_packet(). */
static int msg_seen_before(const char *nick_wire,
                           uint32_t boot, uint32_t seq) {
  int i;
  for (i = 0; i < MSG_DEDUPE_SLOTS; i++) {
    if (g_msg_seen[i].used && g_msg_seen[i].boot == boot &&
        g_msg_seen[i].seq == seq &&
        strcmp(g_msg_seen[i].nick, nick_wire) == 0) {
      return 1;
    }
  }
  g_msg_seen[g_msg_seen_next].used = 1;
  copy_bounded(g_msg_seen[g_msg_seen_next].nick,
               (int)sizeof(g_msg_seen[g_msg_seen_next].nick),
               nick_wire);
  g_msg_seen[g_msg_seen_next].boot = boot;
  g_msg_seen[g_msg_seen_next].seq = seq;
  g_msg_seen_next = (g_msg_seen_next + 1) % MSG_DEDUPE_SLOTS;
  return 0;
}

/* ---------------- presence (OM0) ----------------
   Packet: OM0|<nick>   (nick is Shift_JIS)
   Broadcast at startup, once more 5 s later, and then every
   HELLO_INTERVAL_SEC. When an OM0 teaches us a peer we did not
   know, we answer that peer with one unicast OM0 after a small
   jitter, so a newcomer collects the whole member list within
   about a second instead of waiting for everyone's next
   periodic hello (the IP Messenger BR_ENTRY/ANSENTRY pattern).
   Peers are also learned from any OM1/OM2O packet (without a
   reply), so a peer that only chats still appears. Peers
   expire after PEER_EXPIRE_SEC without any packet.
*/

static int parse_hello_packet(const char *pkt,
                              char *nick_out, int nick_out_size) {
  if (!pkt || strncmp(pkt, "OM0|", 4) != 0) {
    return -1;
  }
  const char *p = pkt + 4;
  int nlen = (int)strlen(p);
  if (nlen <= 0) {
    return -1;
  }
  if (nlen >= nick_out_size) {
    nlen = nick_out_size - 1;
  }
  memcpy(nick_out, p, (size_t)nlen);
  nick_out[nlen] = '\0';
  sjis_truncate(nick_out, (size_t)(nick_out_size - 1));
  return 0;
}

/* 1 when a received packet originated from this node itself:
   its source address is one of this machine's own interface
   addresses AND its nick is byte-identical to ours. A multi-
   homed machine hears its own broadcasts on its other
   interfaces; without this filter it would register itself as
   a peer, answer its own hello, and display its own chat lines
   a second time next to the local echo (observed on Windows,
   where one line came back up to five times, once per
   destination/interface pair).

   Both conditions are required. Address alone would also drop
   real peers whose packets arrive carrying this host's own
   address - the hfsnet relay rig presents both guests' traffic
   with the host's LAN address - but their nicks differ, so they
   pass. Nick alone would drop a different machine whose user
   happened to choose the same nick.

   The nick is compared in the WIRE encoding (nick_wire against
   g_nick_wire): the parsers hand over the nick exactly as it
   arrived, and our own packets carry exactly g_nick_wire, so
   byte equality is the precise "did I send this" test.
   Comparing after conversion to the local encoding could
   conflate two distinct wire nicks that convert to the same
   local string (unrepresentable characters become '?') and
   drop a real peer.

   Two instances of omnimsg on one machine with the SAME nick
   are indistinguishable from self under this rule and will not
   see each other; that is accepted (IP Messenger collapses
   same-identity endpoints the same way). Give simultaneous
   instances distinct --nick values and they are normal peers:
   the address matches but the nick does not. */
static int is_self_packet(const struct sockaddr_in *from,
                          const char *nick_wire) {
  if (!from || !nick_wire) {
    return 0;
  }
  if (strcmp(nick_wire, g_nick_wire) != 0) {
    return 0;
  }
  return sock_is_local_ip(from->sin_addr.s_addr);
}

/* Returns 1 when a new peer entry was created, 0 when an
   existing entry was refreshed (or nothing was recorded). */
static int peer_touch(const char *ip, const char *nick_local) {
  int i;
  int free_idx = -1;
  if (!ip || !nick_local || !nick_local[0]) {
    return 0;
  }
  for (i = 0; i < MAX_PEERS; i++) {
    if (!g_peers[i].ip[0]) {
      if (free_idx < 0) free_idx = i;
      continue;
    }
    /* Peers are keyed by (ip, nick), not by ip alone: two
       instances can share one source ip (two processes on one
       host, or guests behind a relay/NAT that presents a single
       address), and matching the ip only would let each packet
       overwrite the other instance's nick, so the members list
       flapped between them and showed just one entry. */
    if (strcmp(g_peers[i].ip, ip) == 0 &&
        strcmp(g_peers[i].nick, nick_local) == 0) {
      g_peers[i].last_seen = (long)time(NULL);
      return 0;
    }
  }
  if (free_idx < 0) {
    return 0; /* table full: drop silently, chat still works */
  }
  memset(&g_peers[free_idx], 0, sizeof(g_peers[free_idx]));
  copy_bounded(g_peers[free_idx].ip, (int)sizeof(g_peers[free_idx].ip), ip);
  copy_bounded(g_peers[free_idx].nick, (int)sizeof(g_peers[free_idx].nick), nick_local);
  text_truncate_local(g_peers[free_idx].nick, (int)sizeof(g_peers[free_idx].nick) - 1);
  g_peers[free_idx].last_seen = (long)time(NULL);
  if (g_cb.on_peers_changed) {
    g_cb.on_peers_changed(g_cb.ud);
  }
  return 1;
}

static void peers_expire(void) {
  time_t now = time(NULL);
  int changed = 0;
  int i;
  for (i = 0; i < MAX_PEERS; i++) {
    if (g_peers[i].ip[0] &&
        (long)now - g_peers[i].last_seen > PEER_EXPIRE_SEC) {
      g_peers[i].ip[0] = '\0';
      g_peers[i].nick[0] = '\0';
      changed = 1;
    }
  }
  if (changed && g_cb.on_peers_changed) {
    g_cb.on_peers_changed(g_cb.ud);
  }
}

/* The one source of "our own primary address" for display
   purposes - the member-list self entry, the send echo, and
   the X68000 default nick's "(ip)" suffix all read it here so
   they can never disagree: the local address toward the first
   broadcast destination, falling back to the first local
   interface address, and 0 when neither can be determined.

   On X68000 both underlying probes (net_compat.h) read the
   TCPPACK driver's interface list through the TI call. A
   getsockname() probe must NOT be used there: under INETD.X
   it reports 0.0.0.0 for any socket that was never bound (the
   local address a desktop stack assigns on connect() is never
   assigned), which is how the nick suffix originally lost
   its address under INETD while hfsnet - whose getsockname()
   does fill it in - worked. Measured on pix68k + INETD.X
   1.20, 2026-11-30 (see docs/development.md). */
static uint32_t own_primary_addr(void) {
  uint32_t addr = 0;
  if (g_ndests > 0) {
    addr = sock_local_ip_toward(inet_ntoa(g_dests[0].sin_addr));
  }
  if (addr == 0) {
    addr = sock_first_local_ip();
  }
  return addr;
}

/* Register this node's own entry for the member list.

   IP Messenger shows the local user in Members: its receive
   path has no self-skip, so the node's own presence is
   registered when the startup broadcast loops back from the
   primary address (only alias copies arriving from the node's
   OTHER own addresses are filtered, by CheckSelfAlias). That
   makes the display depend on the stack looping broadcasts
   back, which several of our stacks do not guarantee, so
   omnimsg inserts the entry locally instead: the same visible
   result on every platform, with no packet involved. Own
   packets stay filtered exactly as before, so the entry can
   never be duplicated or refreshed by the packet path.

   The address shown is own_primary_addr() - the same
   address the send echo reports - or 0.0.0.0 when no local
   interface address can be determined at all; frontends
   render that case as a bare "(self)" without an address.

   Does not fire on_peers_changed: this runs inside
   omni_core_init(), before the frontend's UI exists (the
   FLTK window is created after init), and every frontend
   renders the member list once after init returns. */
static void self_register(void) {
  uint32_t addr;
  struct in_addr a;
  memset(&g_self_peer, 0, sizeof(g_self_peer));
  addr = own_primary_addr();
  a.s_addr = addr;
  copy_bounded(g_self_peer.ip, (int)sizeof(g_self_peer.ip),
               inet_ntoa(a));
  copy_bounded(g_self_peer.nick, (int)sizeof(g_self_peer.nick),
               g_nick_local);
  g_self_peer.last_seen = (long)time(NULL);
  g_self_peer.is_self = 1;
  g_self_valid = 1;
}

static void send_hello(void) {
  char pkt[MAX_PKT];
  if (g_udp == INVALID_SOCKET) {
    return;
  }
  snprintf(pkt, sizeof(pkt), "OM0|%s", g_nick_wire);
  (void)sendto_all_dests(g_udp, pkt);
  g_last_hello = time(NULL);
}

/* Queue a unicast OM0 reply to a peer we have just learned.
   Called only from the OM0 receive path and only when the peer
   was newly created, so each learning event produces at most
   one reply: when the reply itself teaches the other side a
   new peer (us), it answers exactly once, and after that both
   sides already know each other and no further reply is owed.
   The chain therefore always terminates. Duplicates for an
   address already queued are merged; a full table drops the
   reply silently (the peer still gets our periodic hello). */
static void schedule_hello_reply(const struct sockaddr_in *addr) {
  int i;
  int free_idx = -1;
  if (!addr) {
    return;
  }
  for (i = 0; i < HELLO_REPLY_SLOTS; i++) {
    if (!g_hello_replies[i].used) {
      if (free_idx < 0) free_idx = i;
      continue;
    }
    if (g_hello_replies[i].addr.sin_addr.s_addr == addr->sin_addr.s_addr &&
        g_hello_replies[i].addr.sin_port == addr->sin_port) {
      return; /* already queued for this peer */
    }
  }
  if (free_idx < 0) {
    return; /* table full: drop silently */
  }
  g_hello_replies[free_idx].used = 1;
  g_hello_replies[free_idx].addr = *addr;
  g_hello_replies[free_idx].due_ms =
      now_ms() + HELLO_REPLY_JITTER_MIN_MS +
      (rng_next() % HELLO_REPLY_JITTER_SPAN_MS);
}

/* Send every hello reply whose jitter delay has elapsed. */
static void process_hello_replies(void) {
  uint32_t now = now_ms();
  int i;
  if (g_udp == INVALID_SOCKET) {
    return;
  }
  for (i = 0; i < HELLO_REPLY_SLOTS; i++) {
    char pkt[MAX_PKT];
    if (!g_hello_replies[i].used ||
        !time_due(g_hello_replies[i].due_ms, now)) {
      continue;
    }
    snprintf(pkt, sizeof(pkt), "OM0|%s", g_nick_wire);
    (void)sendto(g_udp, pkt, (int)strlen(pkt), 0,
                 (const struct sockaddr *)&g_hello_replies[i].addr,
                 (socklen_t)sizeof(g_hello_replies[i].addr));
    g_hello_replies[i].used = 0;
  }
}

/* ---------------- file offer protocol ----------------
   UDP Offer (text; nick and name are Shift_JIS):
     OM2O|<nick>|<id>|<tcp_port>|<name>|<size>
     tcp_port 0 marks a REVERSE-FETCH offer: the offering node
     cannot accept TCP connections (the X68000 build never
     listens - see the note at omni_core_send_offer), so a
     fetcher asks it to connect out instead:

   UDP Reverse-fetch request (text):
     OM2R|<id>|<ip>|<tcp_port>
     Sent to every broadcast destination, like the other UDP
     packets; only the node holding the offer as a LOCAL offer
     acts on it. The server connects to ip:tcp_port (an address
     the fetcher chooses, so relays that rewrite packet source
     addresses cannot break the data path) and pushes the same
     OM2D stream a pull download would have produced, without
     waiting for an OM2G request first. One successful reverse
     serve consumes the offer, matching the one-shot serving
     X68000 offers have always had.

   TCP Request (binary):
     "OM2G" + u32(id_be)

   TCP Response header (binary):
     "OM2D" + u32(id_be) + u64(size_be) + u16(name_len_be) + name + data
*/

static uint32_t gen_xfer_id(void) {
  uint32_t t = (uint32_t)time(NULL);
  uint32_t r = (uint32_t)rand();
  return (t ^ (r << 16) ^ (r >> 7)) | 1u;
}

/* Returns 0 on success and stores the size (which may legitimately
   be 0 for an empty file), -1 if the file cannot be opened/measured. */
static int get_file_size_bytes(const char *path, uint64_t *out_size) {
  FILE *fp = fopen(path, "rb");
  if (!fp) {
    return -1;
  }
  if (fseek(fp, 0, SEEK_END) != 0) {
    fclose(fp);
    return -1;
  }
  long sz = ftell(fp);
  fclose(fp);
  if (sz < 0) {
    return -1;
  }
  *out_size = (uint64_t)(unsigned long)sz;
  return 0;
}

static void make_safe_filename(const char *in, char *out, int out_size) {
  int j = 0;
  if (!out || out_size <= 0) {
    return;
  }
  out[0] = '\0';
  if (!in) {
    snprintf(out, (size_t)out_size, "recv_file");
    return;
  }
  /* Shift_JIS aware: 2-byte characters are copied verbatim. The
     separator bytes this function replaces ('\\' 0x5C, '|' 0x7C)
     can also appear as trail bytes, so sanitizing byte by byte
     would corrupt names. Only single-byte characters at
     character boundaries are tested. (On POSIX the input is
     UTF-8; its multi-byte sequences never contain these ASCII
     bytes, so the same walk is safe there too.) */
  for (int i = 0; in[i] && j < out_size - 1;) {
    int n = sjis_char_len(in + i);
    if (n == 2) {
      if (j + 2 > out_size - 1) {
        break;
      }
      out[j++] = in[i];
      out[j++] = in[i + 1];
      i += 2;
      continue;
    }
    {
      char c = in[i];
      if (c == '/' || c == '\\' || c == ':' || c == '*' || c == '?' || c == '"' || c == '<' || c == '>' || c == '|') {
        c = '_';
      }
      if ((unsigned char)c < 32) {
        c = '_';
      }
      out[j++] = c;
      i += 1;
    }
  }
  out[j] = '\0';
  if (out[0] == '\0') {
    snprintf(out, (size_t)out_size, "recv_file");
  }
}

/* Local offers are keyed by id alone. Remote offers are keyed by
   (sender host, id): different hosts may use the same id, and an id
   alone must never let a remote offer overwrite a local one. */
static offer_t *offer_find_local(uint32_t id) {
  for (int i = 0; i < MAX_OFFERS; i++) {
    if (g_offers[i].used && g_offers[i].is_local && g_offers[i].id == id) {
      return &g_offers[i];
    }
  }
  return NULL;
}

static offer_t *offer_find_remote(struct in_addr host, uint32_t id) {
  for (int i = 0; i < MAX_OFFERS; i++) {
    if (g_offers[i].used && !g_offers[i].is_local &&
        g_offers[i].id == id &&
        g_offers[i].host.s_addr == host.s_addr) {
      return &g_offers[i];
    }
  }
  return NULL;
}

static offer_t *offer_alloc(void) {
  for (int i = 0; i < MAX_OFFERS; i++) {
    if (!g_offers[i].used) {
      memset(&g_offers[i], 0, sizeof(g_offers[i]));
      g_offers[i].used = 1;
      return &g_offers[i];
    }
  }
  return NULL;
}

static int offer_add_local(const char *nick, const char *path, uint32_t id, uint16_t tcp_port) {
  uint64_t size = 0;
  offer_t *o;
  if (get_file_size_bytes(path, &size) != 0) {
    return -1;
  }
  o = offer_find_local(id);
  if (!o) {
    o = offer_alloc();
  }
  if (!o) {
    noticef("[warn] offer table full");
    return -1;
  }
  if (!path || strlen(path) >= sizeof(o->path)) {
    return -1; /* path too long for the X68000-friendly limit */
  }
  o->is_local = 1;
  o->id = id;
  o->tcp_port = tcp_port;
  o->host.s_addr = htonl(INADDR_ANY);
  snprintf(o->nick, sizeof(o->nick), "%s", nick ? nick : "anon");
  memcpy(o->path, path, strlen(path) + 1);
  snprintf(o->name, sizeof(o->name), "%s", file_basename(path));
  o->size = size;
  return 0;
}

/* Returns 1 when a new remote offer was registered, 0 when
   this packet was a duplicate delivery of a known offer (or
   our own offer looping back). The caller fires on_offer only
   for new offers, so a dual-homed LAN does not print the same
   offer twice. Duplicates are matched by (nick, id), not by
   source address: the second copy may arrive from the
   sender's other interface address. The stored host is
   refreshed to the latest copy's address either way. */
static int offer_add_remote(const char *nick, struct in_addr host, uint32_t id, uint16_t tcp_port,
                            const char *name, uint64_t size) {
  offer_t *o;
  int is_new = 0;
  /* Our own broadcast offer loops back to us: it is already in the
     table as a local offer and must not be duplicated/overwritten. */
  if (offer_find_local(id)) {
    return 0;
  }
  o = NULL;
  {
    int i;
    for (i = 0; i < MAX_OFFERS; i++) {
      if (g_offers[i].used && !g_offers[i].is_local &&
          g_offers[i].id == id &&
          strncmp(g_offers[i].nick, nick ? nick : "anon",
                  sizeof(g_offers[i].nick) - 1) == 0) {
        o = &g_offers[i];
        break;
      }
    }
  }
  if (!o) {
    o = offer_find_remote(host, id);
  }
  if (!o) {
    o = offer_alloc();
    is_new = 1;
  }
  if (!o) {
    noticef("[warn] offer table full");
    return 0;
  }
  o->is_local = 0;
  o->id = id;
  o->tcp_port = tcp_port;
  o->host = host;
  /* nick and name arrive in local encoding (converted by the
     caller). If they have to be shortened, the cut must land on
     a character boundary, never inside one. */
  copy_bounded(o->nick, (int)sizeof(o->nick), nick ? nick : "anon");
  text_truncate_local(o->nick, (int)sizeof(o->nick) - 1);
  copy_bounded(o->name, (int)sizeof(o->name), name ? name : "file");
  text_truncate_local(o->name, (int)sizeof(o->name) - 1);
  o->size = size;
  return is_new;
}

static int udp_send_offer(sock_t udp_sock,
                          const char *nick, uint32_t id, uint16_t tcp_port,
                          const char *name, uint64_t size) {
  char msg[MAX_PKT];
  char name_wire[MAX_TEXT];
  /* nick arrives in wire format; the file name arrives in local
     encoding and is converted to Shift_JIS for the packet. */
  text_local_to_wire(name ? name : "file", name_wire, (int)sizeof(name_wire));
  snprintf(msg, sizeof(msg), "OM2O|%s|%u|%u|%s|%llu",
           nick ? nick : "anon",
           (unsigned)id,
           (unsigned)tcp_port,
           name_wire,
           (unsigned long long)size);
  return sendto_all_dests(udp_sock, msg);
}

static int parse_offer_msg(const char *pkt,
                           char *nick_out, int nick_out_size,
                           uint32_t *id_out,
                           uint16_t *tcp_port_out,
                           char *name_out, int name_out_size,
                           uint64_t *size_out) {
  if (!pkt || strncmp(pkt, "OM2O|", 5) != 0) {
    return -1;
  }

  /* Fields are separated by '|' at Shift_JIS character
     boundaries. The nick and the file name may contain 2-byte
     characters whose trail byte is 0x7C, so field boundaries are
     measured with sjis_field_len(), never with a byte-wise scan.
     Numeric fields must be non-empty, digits only, and in range;
     anything else means a malformed (or hostile) packet. */
  {
    const char *f = pkt + 5;
    const char *end = NULL;
    int flen = 0;
    char tmp[64];

    /* nick */
    flen = sjis_field_len(f, &end);
    if (*end != '|' || flen <= 0) return -1;
    if (flen >= nick_out_size) flen = nick_out_size - 1;
    memcpy(nick_out, f, (size_t)flen);
    nick_out[flen] = '\0';
    sjis_truncate(nick_out, (size_t)(nick_out_size - 1));

    /* id */
    f = end + 1;
    flen = sjis_field_len(f, &end);
    if (*end != '|' || flen <= 0 || flen >= (int)sizeof(tmp)) return -1;
    memcpy(tmp, f, (size_t)flen);
    tmp[flen] = '\0';
    for (int i = 0; i < flen; i++) { if (tmp[i] < '0' || tmp[i] > '9') return -1; }
    {
      unsigned long v = strtoul(tmp, NULL, 10);
      if (v == 0 || v > 0xFFFFFFFFUL) return -1;
      *id_out = (uint32_t)v;
    }

    /* tcp port */
    f = end + 1;
    flen = sjis_field_len(f, &end);
    if (*end != '|' || flen <= 0 || flen >= (int)sizeof(tmp)) return -1;
    memcpy(tmp, f, (size_t)flen);
    tmp[flen] = '\0';
    for (int i = 0; i < flen; i++) { if (tmp[i] < '0' || tmp[i] > '9') return -1; }
    {
      unsigned long v = strtoul(tmp, NULL, 10);
      if (v > 65535) return -1;
      /* 0 is valid: a reverse-fetch offer (the server cannot
         accept connections; it connects out on OM2R). */
      *tcp_port_out = (uint16_t)v;
    }

    /* name (control bytes are rejected; a byte < 32 can never be
       a trail byte, so this byte-wise test is safe) */
    f = end + 1;
    flen = sjis_field_len(f, &end);
    if (*end != '|' || flen <= 0) return -1;
    for (int i = 0; i < flen; i++) { if ((unsigned char)f[i] < 32) return -1; }
    if (flen >= name_out_size) flen = name_out_size - 1;
    memcpy(name_out, f, (size_t)flen);
    name_out[flen] = '\0';
    sjis_truncate(name_out, (size_t)(name_out_size - 1));

    /* size (last field; a further '|' ends it, as before) */
    f = end + 1;
    flen = sjis_field_len(f, &end);
    if (flen <= 0 || flen >= (int)sizeof(tmp)) return -1;
    memcpy(tmp, f, (size_t)flen);
    tmp[flen] = '\0';
    for (int i = 0; i < flen; i++) { if (tmp[i] < '0' || tmp[i] > '9') return -1; }
    *size_out = (uint64_t)strtoull(tmp, NULL, 10);
  }

  return 0;
}

/* ---------------- TCP file serving / downloading ----------------

   Design (2026-12-29): IP Messenger runs each file download on
   a worker thread started from its receive dialog, so its UI
   never waits for a transfer. omnimsg is single-threaded by
   design (AGENTS.md: one event loop, X68000 included), so the
   same responsiveness is achieved with a transfer state
   machine instead: on desktop platforms one download and one
   upload may be in progress, each advanced by a bounded step
   from omni_core_poll() over non-blocking sockets. Chat and
   presence therefore keep flowing during a large transfer
   (the 1 GB WSL-to-Windows download that froze the receiver
   GUI in "(not responding)" state is the motivating case).

   X68000 exception: transfers there still run to completion
   inside the call that starts them. The Keisoku Giken INETD
   stack reports every error as EIO, so a non-blocking state
   machine cannot distinguish "no data yet" from a dead
   connection, and its recv() discards bytes beyond the
   requested length (see the staging reader below). Keeping
   the proven blocking path there is the safe choice; the
   wire protocol and file naming are identical either way.

   A transfer that makes no progress for XFER_STALL_MS is
   aborted (partial download removed, offer kept on the
   serving side). */

#define XFER_STALL_MS 30000
#define REVSERVE_EOF_WAIT_MS 5000

/* Refuse a download that cannot fit on the receiving volume,
   before connecting (so a one-shot reverse-fetch offer is not
   consumed by a download that was never going to fit). When
   the free space cannot be determined, proceed as before.
   Returns 0 when the download may start. */
static int check_disk_space(uint64_t need) {
  uint64_t avail;
  if (omni_disk_free_bytes(&avail) != 0) {
    return 0;
  }
  if (need > avail) {
    noticef("[error] not enough free disk space: need %llu bytes, %llu available",
            (unsigned long long)need, (unsigned long long)avail);
    return -1;
  }
  return 0;
}
#define XFER_PROGRESS_STEP 65536

/* Progress callbacks are throttled to roughly every 64 KiB
   (plus the final report), whatever the chunking underneath. */
static void report_progress(int upload, uint64_t done, uint64_t total,
                            uint64_t *last_reported) {
  if (done != total && done - *last_reported < XFER_PROGRESS_STEP) {
    return;
  }
  *last_reported = done;
  if (upload) {
    if (g_cb.on_upload_progress) {
      g_cb.on_upload_progress(g_cb.ud, done, total);
    }
  } else if (g_cb.on_download_progress) {
    g_cb.on_download_progress(g_cb.ud, done, total);
  }
}

/* Build the OM2D response header + name for a local offer into
   out (18 + up to 512 bytes); returns the total length. The
   name travels in Shift_JIS; o->name is in local encoding. */
static int build_om2d_header(const offer_t *o, uint8_t *out) {
  char name_wire[MAX_TEXT];
  text_local_to_wire(o->name, name_wire, (int)sizeof(name_wire));
  uint16_t name_len = (uint16_t)strlen(name_wire);
  memcpy(out + 0, "OM2D", 4);
  write_be32(out + 4, o->id);
  write_be64(out + 8, o->size);
  write_be16(out + 16, name_len);
  memcpy(out + 18, name_wire, name_len);
  return 18 + (int)name_len;
}

/* Choose the local names for a received file. Never overwrite
   an existing file. The transfer goes to a temporary file
   first and is renamed only when it completes, so a failed
   transfer never leaves a complete-looking file behind.
   Desktop scheme: the first choice is recv_<name>, then
   recv_<base>_1<ext>, recv_<base>_2<ext>, ... The counter
   goes before the extension and the temporary name is
   recv_<base>.prt: appending the counter or the temporary
   suffix after the extension (recv_<name>.1 /
   recv_<name>.part) produces names with a second dot and an
   over-long extension, which Human68k rejects - verified on
   XEiJ + hfsnet 2026-11-27, where creating
   "recv_winfile.bin.part" failed outright.
   X68000 scheme (recv_name.h): the candidates are generated
   in strict 8.3 form, R<stem><NN><ext> with the counter
   inside the 8 base characters. The long scheme collapses
   on a volume that truncates names to 8.3: all of its
   candidates share the same first 8 characters, so one
   existing file blocks every candidate (seen live on the
   ix68k + hfsnet rig, 2026-11-30).
   Returns 0 on success; on failure a notice has been sent. */
static int choose_recv_names(const char *name_local,
                             char *outname, int outname_size,
                             char *partname, int partname_size) {
  char safe[520];
  make_safe_filename(name_local, safe, (int)sizeof(safe));

  char base[520];
  char ext[64];
  {
    const char *dot = recv_name_last_dot(safe);
    if (dot && dot != safe && (size_t)(dot - safe) < sizeof(base) &&
        strlen(dot) < sizeof(ext)) {
      memcpy(base, safe, (size_t)(dot - safe));
      base[dot - safe] = '\0';
      strcpy(ext, dot);
    } else {
      snprintf(base, sizeof(base), "%s", safe);
      ext[0] = '\0';
    }
  }

  {
    int n_try;
    int found = 0;
    for (n_try = 0; n_try < 100 && !found; n_try++) {
      FILE *probe;
#if defined(__human68k__)
      recv_name_83(base, ext, n_try, outname, outname_size);
#else
      if (n_try == 0) {
        snprintf(outname, (size_t)outname_size, "recv_%s%s", base, ext);
      } else {
        snprintf(outname, (size_t)outname_size, "recv_%s_%d%s",
                 base, n_try, ext);
      }
#endif
      probe = fopen(outname, "rb");
      if (!probe) {
        found = 1;
      } else {
        fclose(probe);
      }
    }
    if (!found) {
      noticef("[error] too many existing files for %s", safe);
      return -1;
    }
  }

#if defined(__human68k__)
  recv_part_name_83(base, partname, partname_size);
#else
  snprintf(partname, (size_t)partname_size, "recv_%s.prt", base);
#endif
  return 0;
}

#if defined(__human68k__)
/* ---- X68000: blocking transfers (see the design note) ---- */

/* Set while a blocking transfer runs, so a progress callback
   can ask for cancellation via omni_core_cancel_download(). */
static int g_blocking_xfer_active = 0;
static int g_blocking_xfer_cancel = 0;

/* Send the OM2D response stream for a local offer over an
   already-connected socket: header + name + file bytes. Used
   by the reverse path (process_revserve_reqs), where the
   server initiated the connection and no request exists. */
static int serve_send_stream(sock_t client, offer_t *o) {
  FILE *fp = fopen(o->path, "rb");
  if (!fp) {
    return -1;
  }

  uint8_t hdr[18 + MAX_TEXT];
  int hdr_len = build_om2d_header(o, hdr);
  if (sock_send_all(client, hdr, hdr_len) < 0) {
    fclose(fp);
    return -1;
  }

  uint8_t buf[1024];
  uint64_t remain = o->size;
  uint64_t done = 0;
  uint64_t last_reported = 0;
  while (remain > 0) {
    size_t chunk = (remain > sizeof(buf)) ? sizeof(buf) : (size_t)remain;
    size_t n = fread(buf, 1, chunk, fp);
    if (n == 0 || g_blocking_xfer_cancel) {
      fclose(fp);
      return -1;
    }
    if (sock_send_all(client, buf, (int)n) < 0) {
      fclose(fp);
      return -1;
    }
    remain -= (uint64_t)n;
    done += (uint64_t)n;
    report_progress(1, done, o->size, &last_reported);
  }

  if (fclose(fp) != 0) {
    return -1;
  }
  return 0;
}

/* Staging reader for the download below. On the Keisoku Giken stack
   a recv() call returns at most the input batch that is currently
   buffered and discards any bytes beyond the requested length, so
   reading a response with small exact-size recvs loses everything
   past the first batch (raw-probe verified on pix68k + INETD,
   2026-11-30: one 512-byte recv returned a complete 86-byte
   response, while an 18/7/61 read pattern lost the tail). Read big
   chunks into the stage and serve every smaller read from it. */
typedef struct {
  sock_t s;
  uint8_t buf[2048];
  int pos;
  int len;
} get_stage_t;

/* Like recv(): returns up to `want` bytes (at least 1 on success),
   0 or -1 on EOF/error. Leftover staged bytes are kept. */
static int get_stage_recv(get_stage_t *st, void *out, int want) {
  if (st->pos >= st->len) {
    int n = (int)recv(st->s, (char *)st->buf, (int)sizeof(st->buf), 0);
    if (n <= 0) {
      return n;
    }
    st->pos = 0;
    st->len = n;
  }
  {
    int avail = st->len - st->pos;
    int take = (avail < want) ? avail : want;
    memcpy(out, st->buf + st->pos, (size_t)take);
    st->pos += take;
    return take;
  }
}

/* Exact-size read through the stage; 0 on success, -1 on failure. */
static int get_stage_read(get_stage_t *st, void *out, int len) {
  uint8_t *p = (uint8_t *)out;
  while (len > 0) {
    int n = get_stage_recv(st, p, len);
    if (n <= 0) {
      return -1;
    }
    p += n;
    len -= n;
  }
  return 0;
}

/* Receive one OM2D stream (header + name + data) from an
   already-connected socket and store it (temporary .prt name,
   rename on success, never overwrite). The caller owns the
   socket and closes it. */
static int receive_stream(sock_t s, const offer_t *o) {
  get_stage_t stage;
  stage.s = s;
  stage.pos = 0;
  stage.len = 0;

  uint8_t resp[18];
  if (get_stage_read(&stage, resp, (int)sizeof(resp)) < 0) {
    noticef("[error] response header recv failed");
    return -1;
  }
  if (memcmp(resp, "OM2D", 4) != 0) {
    noticef("[error] bad response");
    return -1;
  }

  uint32_t rid = read_be32(resp + 4);
  uint64_t fsize = read_be64(resp + 8);
  uint16_t nlen = read_be16(resp + 16);

  if (rid != o->id || nlen == 0 || nlen > 512) {
    noticef("[error] mismatched response");
    return -1;
  }
  if (fsize != o->size) {
    noticef("[error] size mismatch: offer=%llu response=%llu",
            (unsigned long long)o->size, (unsigned long long)fsize);
    return -1;
  }

  char name_wire[513];
  memset(name_wire, 0, sizeof(name_wire));
  if (get_stage_read(&stage, name_wire, (int)nlen) < 0) {
    noticef("[error] name recv failed");
    return -1;
  }
  name_wire[nlen] = '\0';

  char name[MAX_TEXT * 2];
  text_wire_to_local(name_wire, name, (int)sizeof(name));

  char outname[600];
  char partname[640];
  if (choose_recv_names(name, outname, (int)sizeof(outname),
                        partname, (int)sizeof(partname)) != 0) {
    return -1;
  }

  FILE *fp = fopen(partname, "wb");
  if (!fp) {
    noticef("[error] cannot open output file: %s", partname);
    return -1;
  }

  noticef("[info] receiving %s (%llu bytes) -> %s",
          name, (unsigned long long)fsize, outname);

  uint8_t buf[1024];
  uint64_t remain = fsize;
  uint64_t done = 0;
  uint64_t last_reported = 0;
  int io_failed = 0;
  while (remain > 0) {
    int want = (remain > sizeof(buf)) ? (int)sizeof(buf) : (int)remain;
    int n = get_stage_recv(&stage, buf, want);
    if (n <= 0 || g_blocking_xfer_cancel) {
      io_failed = 1;
      break;
    }
    if (fwrite(buf, 1, (size_t)n, fp) != (size_t)n) {
      io_failed = 1;
      break;
    }
    remain -= (uint64_t)n;
    done += (uint64_t)n;
    report_progress(0, done, fsize, &last_reported);
  }
  if (fclose(fp) != 0) {
    io_failed = 1;
  }

  if (io_failed) {
    remove(partname);
    if (g_blocking_xfer_cancel) {
      noticef("[info] download cancelled; partial file removed");
    } else {
      noticef("[error] transfer failed; partial file removed");
    }
    return -1;
  }

  if (rename(partname, outname) != 0) {
    remove(partname);
    noticef("[error] cannot rename %s to %s", partname, outname);
    return -1;
  }
  noticef("[info] download complete: %s", outname);
  return 0;
}

static int download_file_pull(const offer_t *o) {
  if (!o) return -1;

  sock_t s = socket(AF_INET, SOCK_STREAM, 0);
  if (s == INVALID_SOCKET) {
    return -1;
  }

  struct sockaddr_in addr;
  memset(&addr, 0, sizeof(addr));
  addr.sin_family = AF_INET;
  addr.sin_port = htons(o->tcp_port);
  addr.sin_addr = o->host;

  noticef("[info] connecting to %s:%u ...", inet_ntoa(o->host), (unsigned)o->tcp_port);
  if (connect(s, (struct sockaddr *)&addr, (socklen_t)sizeof(addr)) == SOCKET_ERROR) {
    noticef("[error] connect failed");
    sock_close(s);
    return -1;
  }

  uint8_t req[8];
  memcpy(req, "OM2G", 4);
  write_be32(req + 4, o->id);

  if (sock_send_all(s, req, (int)sizeof(req)) < 0) {
    noticef("[error] request send failed");
    sock_close(s);
    return -1;
  }

  {
    int rc = receive_stream(s, o);
    sock_close(s);
    return rc;
  }
}

static int download_file(const offer_t *o) {
  int rc;
  if (!o) return -1;
  if (check_disk_space(o->size) != 0) {
    return -1;
  }
  if (o->tcp_port == 0) {
    /* Receiving a push means accepting a connection, which is
       exactly what this build must never do (see the note at
       omni_core_send_offer). Port-0 offers are only ever made
       by X68000 nodes, so this case is X68000-to-X68000, which
       cannot be served either way on the TI-driver stacks:
       fetch the file from a desktop node instead. */
    noticef("[error] offer id=%u is a reverse-fetch offer; an X68000 cannot receive it",
            (unsigned)o->id);
    return -1;
  }
  g_blocking_xfer_active = 1;
  g_blocking_xfer_cancel = 0;
  rc = download_file_pull(o);
  g_blocking_xfer_active = 0;
  return rc;
}

static void tcp_server_stop(void) {
  if (g_tcp_listen != INVALID_SOCKET) {
    sock_close(g_tcp_listen);
    g_tcp_listen = INVALID_SOCKET;
  }
}

static void tcp_server_poll_and_serve(void) {
  /* The X68000 build never listens: its offers are reverse-
     fetch (port 0) and serving happens in process_revserve_reqs.
     Nothing to do here. */
}

#else /* !__human68k__ */
/* ---- desktop: non-blocking transfer state machine ---- */

/* Per-poll step budgets: enough bytes that a fast LAN is not
   throttled by the frontend's poll rate (the FLTK GUI pumps
   every 50 ms, faster while a transfer is active), bounded
   so one step stays a few milliseconds of copying. */
#define XFER_STEP_BUDGET (4u * 1024u * 1024u)
#define XFER_CHUNK 65536

/* Fetch a reverse-fetch offer (tcp_port 0): the server cannot
   accept connections, so WE accept one. Open a temporary
   listener on an ephemeral port, broadcast OM2R naming the
   offer id and the address/port the server should connect to,
   and receive the pushed OM2D stream on the accepted socket.
   The OM2R is re-sent every few seconds while waiting (UDP
   can lose the first one); the wait is bounded. */
#define REVERSE_FETCH_TIMEOUT_MS 30000
#define REVERSE_FETCH_RESEND_MS 5000

typedef enum {
  DL_IDLE = 0,
  DL_CONNECTING,
  DL_SEND_REQ,
  DL_REV_WAIT,
  DL_RECV_HDR,
  DL_RECV_NAME,
  DL_RECV_DATA
} dl_state_t;

typedef struct {
  dl_state_t state;
  offer_t offer; /* copy: the table entry may change under us */
  sock_t sock;
  sock_t listen_sock; /* reverse fetch only */
  uint8_t req[8];
  int req_sent;
  uint8_t hdr[18];
  int hdr_have;
  char name_wire[513];
  int name_have;
  uint16_t name_len;
  uint64_t fsize;
  uint64_t done;
  uint64_t last_reported;
  FILE *fp;
  char outname[600];
  char partname[640];
  uint32_t last_progress_ms;
  uint32_t rev_deadline_ms;
  uint32_t rev_last_send_ms;
  char rev_ip[16];
  uint16_t rev_port;
} download_t;

static download_t g_dl;
static int g_dl_last_result = -1;

typedef enum {
  UL_IDLE = 0,
  UL_CONNECTING, /* reverse serve: connecting out */
  UL_RECV_REQ,   /* pull serve: reading OM2G */
  UL_SEND_HDR,
  UL_SEND_DATA,
  UL_DRAIN       /* reverse serve: wait for fetcher EOF */
} ul_state_t;

typedef struct {
  ul_state_t state;
  int is_reverse;
  offer_t offer; /* copy */
  sock_t sock;
  uint8_t req[8];
  int req_have;
  uint8_t hdr[18 + MAX_TEXT];
  int hdr_len;
  int hdr_sent;
  FILE *fp;
  uint8_t buf[XFER_CHUNK];
  int buf_len;
  int buf_sent;
  uint64_t done;
  uint64_t last_reported;
  uint32_t last_progress_ms;
  uint32_t drain_deadline_ms;
} upload_t;

static upload_t g_ul;
static int g_ul_last_result = -1;

static int download_active(void) { return g_dl.state != DL_IDLE; }
static int upload_active(void) { return g_ul.state != UL_IDLE; }

/* Writable check for a non-blocking connect, without waiting. */
static int sock_writable_now(sock_t s) {
  fd_set wf;
  struct timeval tv;
  FD_ZERO(&wf);
  FD_SET(s, &wf);
  tv.tv_sec = 0;
  tv.tv_usec = 0;
  return select((int)s + 1, NULL, &wf, NULL, &tv) > 0 &&
         FD_ISSET(s, &wf);
}

static int sock_connect_error(sock_t s) {
  int err = 0;
  socklen_t len = (socklen_t)sizeof(err);
  if (getsockopt(s, SOL_SOCKET, SO_ERROR, (char *)&err, &len) != 0) {
    return -1;
  }
  return err;
}

/* ---- download state machine ---- */

/* End the download: clean up, then fire the completion
   callback with the state already idle, so the callback may
   immediately start another download. */
static void dl_finish(int result) {
  uint32_t id = g_dl.offer.id;
  if (g_dl.fp) {
    fclose(g_dl.fp);
    g_dl.fp = NULL;
  }
  if (result != 0 && g_dl.partname[0]) {
    remove(g_dl.partname);
  }
  if (g_dl.sock != INVALID_SOCKET) {
    sock_close(g_dl.sock);
    g_dl.sock = INVALID_SOCKET;
  }
  if (g_dl.listen_sock != INVALID_SOCKET) {
    sock_close(g_dl.listen_sock);
    g_dl.listen_sock = INVALID_SOCKET;
  }
  g_dl.state = DL_IDLE;
  g_dl.partname[0] = '\0';
  g_dl_last_result = result;
  if (g_cb.on_download_complete) {
    g_cb.on_download_complete(g_cb.ud, id, result);
  }
}

static void dl_fail(const char *msg) {
  noticef("[error] %s", msg);
  dl_finish(-1);
}

/* Header and name are in: validate and open the output file. */
static int dl_open_output(void) {
  char name[MAX_TEXT * 2];
  g_dl.name_wire[g_dl.name_len] = '\0';
  text_wire_to_local(g_dl.name_wire, name, (int)sizeof(name));
  if (choose_recv_names(name, g_dl.outname, (int)sizeof(g_dl.outname),
                        g_dl.partname, (int)sizeof(g_dl.partname)) != 0) {
    return -1;
  }
  g_dl.fp = fopen(g_dl.partname, "wb");
  if (!g_dl.fp) {
    noticef("[error] cannot open output file: %s", g_dl.partname);
    g_dl.partname[0] = '\0';
    return -1;
  }
  noticef("[info] receiving %s (%llu bytes) -> %s",
          name, (unsigned long long)g_dl.fsize, g_dl.outname);
  return 0;
}

static void dl_step(void) {
  uint32_t now = now_ms();
  uint32_t budget = XFER_STEP_BUDGET;

  if (!download_active()) {
    return;
  }
  if ((uint32_t)(now - g_dl.last_progress_ms) > XFER_STALL_MS &&
      g_dl.state != DL_REV_WAIT) {
    /* REV_WAIT has its own (equal-length) deadline below. */
    dl_fail("transfer stalled; partial file removed");
    return;
  }

  switch (g_dl.state) {
  case DL_CONNECTING:
    if (!sock_writable_now(g_dl.sock)) {
      return;
    }
    if (sock_connect_error(g_dl.sock) != 0) {
      dl_fail("connect failed");
      return;
    }
    g_dl.state = DL_SEND_REQ;
    g_dl.last_progress_ms = now;
    /* fall through */
  case DL_SEND_REQ:
    while (g_dl.req_sent < (int)sizeof(g_dl.req)) {
      int n = (int)send(g_dl.sock, (const char *)g_dl.req + g_dl.req_sent,
                        (size_t)(sizeof(g_dl.req) - (size_t)g_dl.req_sent), 0);
      if (n < 0 && sock_would_block()) {
        return;
      }
      if (n <= 0) {
        dl_fail("request send failed");
        return;
      }
      g_dl.req_sent += n;
      g_dl.last_progress_ms = now_ms();
    }
    g_dl.state = DL_RECV_HDR;
    return;

  case DL_REV_WAIT: {
    struct sockaddr_in cli;
    socklen_t cl = (socklen_t)sizeof(cli);
    sock_t c;
    if (g_dl.rev_last_send_ms == 0 ||
        (uint32_t)(now - g_dl.rev_last_send_ms) >= REVERSE_FETCH_RESEND_MS) {
      char msg[MAX_PKT];
      snprintf(msg, sizeof(msg), "OM2R|%u|%s|%u",
               (unsigned)g_dl.offer.id, g_dl.rev_ip,
               (unsigned)g_dl.rev_port);
      (void)sendto_all_dests(g_udp, msg);
      g_dl.rev_last_send_ms = now;
    }
    c = accept(g_dl.listen_sock, (struct sockaddr *)&cli, &cl);
    if (c != INVALID_SOCKET) {
      noticef("[info] reverse connection from %s", inet_ntoa(cli.sin_addr));
      (void)sock_set_nonblock(c);
      g_dl.sock = c;
      sock_close(g_dl.listen_sock);
      g_dl.listen_sock = INVALID_SOCKET;
      g_dl.state = DL_RECV_HDR;
      g_dl.last_progress_ms = now;
      return;
    }
    if (time_due(g_dl.rev_deadline_ms, now)) {
      dl_fail("reverse fetch timed out");
    }
    return;
  }

  case DL_RECV_HDR:
    while (g_dl.hdr_have < (int)sizeof(g_dl.hdr)) {
      int n = (int)recv(g_dl.sock, (char *)g_dl.hdr + g_dl.hdr_have,
                        sizeof(g_dl.hdr) - (size_t)g_dl.hdr_have, 0);
      if (n < 0 && sock_would_block()) {
        return;
      }
      if (n <= 0) {
        dl_fail("response header recv failed");
        return;
      }
      g_dl.hdr_have += n;
      g_dl.last_progress_ms = now_ms();
    }
    if (memcmp(g_dl.hdr, "OM2D", 4) != 0) {
      dl_fail("bad response");
      return;
    }
    {
      uint32_t rid = read_be32(g_dl.hdr + 4);
      g_dl.fsize = read_be64(g_dl.hdr + 8);
      g_dl.name_len = read_be16(g_dl.hdr + 16);
      if (rid != g_dl.offer.id || g_dl.name_len == 0 ||
          g_dl.name_len > 512) {
        dl_fail("mismatched response");
        return;
      }
      if (g_dl.fsize != g_dl.offer.size) {
        noticef("[error] size mismatch: offer=%llu response=%llu",
                (unsigned long long)g_dl.offer.size,
                (unsigned long long)g_dl.fsize);
        dl_finish(-1);
        return;
      }
    }
    g_dl.state = DL_RECV_NAME;
    return;

  case DL_RECV_NAME:
    while (g_dl.name_have < (int)g_dl.name_len) {
      int n = (int)recv(g_dl.sock, g_dl.name_wire + g_dl.name_have,
                        (size_t)(g_dl.name_len - g_dl.name_have), 0);
      if (n < 0 && sock_would_block()) {
        return;
      }
      if (n <= 0) {
        dl_fail("name recv failed");
        return;
      }
      g_dl.name_have += n;
      g_dl.last_progress_ms = now_ms();
    }
    if (dl_open_output() != 0) {
      dl_finish(-1);
      return;
    }
    g_dl.state = DL_RECV_DATA;
    if (g_dl.fsize == 0) {
      /* Empty file: complete at once. */
      fclose(g_dl.fp);
      g_dl.fp = NULL;
      if (rename(g_dl.partname, g_dl.outname) != 0) {
        noticef("[error] cannot rename %s to %s",
                g_dl.partname, g_dl.outname);
        dl_finish(-1);
        return;
      }
      g_dl.partname[0] = '\0';
      noticef("[info] download complete: %s", g_dl.outname);
      dl_finish(0);
    }
    return;

  case DL_RECV_DATA: {
    static uint8_t buf[XFER_CHUNK];
    while (budget > 0 && g_dl.done < g_dl.fsize) {
      uint64_t remain = g_dl.fsize - g_dl.done;
      int want = (remain > XFER_CHUNK) ? XFER_CHUNK : (int)remain;
      int n;
      if ((uint32_t)want > budget) {
        want = (int)budget;
      }
      n = (int)recv(g_dl.sock, (char *)buf, (size_t)want, 0);
      if (n < 0 && sock_would_block()) {
        return;
      }
      if (n <= 0) {
        dl_fail("transfer failed; partial file removed");
        return;
      }
      if (fwrite(buf, 1, (size_t)n, g_dl.fp) != (size_t)n) {
        dl_fail("transfer failed; partial file removed");
        return;
      }
      g_dl.done += (uint64_t)n;
      budget -= (uint32_t)n;
      g_dl.last_progress_ms = now_ms();
      report_progress(0, g_dl.done, g_dl.fsize, &g_dl.last_reported);
    }
    if (g_dl.done >= g_dl.fsize) {
      int close_failed = fclose(g_dl.fp) != 0;
      g_dl.fp = NULL;
      if (close_failed) {
        dl_fail("transfer failed; partial file removed");
        return;
      }
      if (rename(g_dl.partname, g_dl.outname) != 0) {
        noticef("[error] cannot rename %s to %s",
                g_dl.partname, g_dl.outname);
        dl_finish(-1);
        return;
      }
      g_dl.partname[0] = '\0';
      noticef("[info] download complete: %s", g_dl.outname);
      dl_finish(0);
    }
    return;
  }

  default:
    return;
  }
}

/* Start a download. Returns 0 when started, -1 on a setup
   failure (a notice has been sent; no completion callback
   fires in that case, the caller reports the failure). */
static int start_download(const offer_t *o) {
  if (check_disk_space(o->size) != 0) {
    return -1;
  }
  memset(&g_dl, 0, sizeof(g_dl));
  g_dl.offer = *o;
  g_dl.sock = INVALID_SOCKET;
  g_dl.listen_sock = INVALID_SOCKET;
  g_dl.last_progress_ms = now_ms();
  memcpy(g_dl.req, "OM2G", 4);
  write_be32(g_dl.req + 4, o->id);

  if (o->tcp_port != 0) {
    struct sockaddr_in addr;
    g_dl.sock = socket(AF_INET, SOCK_STREAM, 0);
    if (g_dl.sock == INVALID_SOCKET) {
      return -1;
    }
    (void)sock_set_nonblock(g_dl.sock);
    memset(&addr, 0, sizeof(addr));
    addr.sin_family = AF_INET;
    addr.sin_port = htons(o->tcp_port);
    addr.sin_addr = o->host;
    noticef("[info] connecting to %s:%u ...",
            inet_ntoa(o->host), (unsigned)o->tcp_port);
    if (connect(g_dl.sock, (struct sockaddr *)&addr,
                (socklen_t)sizeof(addr)) == 0) {
      g_dl.state = DL_SEND_REQ;
    } else if (sock_connect_pending()) {
      g_dl.state = DL_CONNECTING;
    } else {
      noticef("[error] connect failed");
      sock_close(g_dl.sock);
      g_dl.sock = INVALID_SOCKET;
      return -1;
    }
    return 0;
  }

  /* Reverse fetch: listen on an ephemeral port and ask the
     server to connect out to us (see the OM2R note above).
     The address travels inside OM2R explicitly - the packet's
     source address is NOT used, because a relay (hfsnet) can
     present a different source address than the fetcher's
     real one. */
  {
    struct sockaddr_in local;
    struct sockaddr_in bound;
    socklen_t bl = (socklen_t)sizeof(bound);
    uint32_t my_ip_be;
    char host_str[16];

    g_dl.listen_sock = socket(AF_INET, SOCK_STREAM, 0);
    if (g_dl.listen_sock == INVALID_SOCKET) {
      return -1;
    }
    memset(&local, 0, sizeof(local));
    local.sin_family = AF_INET;
    local.sin_addr.s_addr = htonl(INADDR_ANY);
    local.sin_port = htons(0); /* ephemeral */
    if (bind(g_dl.listen_sock, (struct sockaddr *)&local,
             (socklen_t)sizeof(local)) == SOCKET_ERROR ||
        listen(g_dl.listen_sock, 1) == SOCKET_ERROR ||
        getsockname(g_dl.listen_sock, (struct sockaddr *)&bound,
                    &bl) != 0) {
      sock_close(g_dl.listen_sock);
      g_dl.listen_sock = INVALID_SOCKET;
      return -1;
    }
    g_dl.rev_port = ntohs(bound.sin_port);
    snprintf(host_str, sizeof(host_str), "%s", inet_ntoa(o->host));
    my_ip_be = sock_local_ip_toward(host_str);
    if (my_ip_be == 0) {
      noticef("[error] cannot determine local address for reverse fetch");
      sock_close(g_dl.listen_sock);
      g_dl.listen_sock = INVALID_SOCKET;
      return -1;
    }
    {
      struct in_addr a;
      a.s_addr = my_ip_be;
      snprintf(g_dl.rev_ip, sizeof(g_dl.rev_ip), "%s", inet_ntoa(a));
    }
    (void)sock_set_nonblock(g_dl.listen_sock);
    noticef("[info] reverse fetch: asking %s to connect to %s:%u ...",
            host_str, g_dl.rev_ip, (unsigned)g_dl.rev_port);
    g_dl.rev_deadline_ms = now_ms() + REVERSE_FETCH_TIMEOUT_MS;
    g_dl.state = DL_REV_WAIT;
    return 0;
  }
}

/* Blocking drive of the state machine, for the host tests
   which have no event loop to pump. */
#ifdef OMNI_CORE_TEST_HOOKS
static int download_file(const offer_t *o) {
  if (!o || download_active()) {
    return -1;
  }
  if (start_download(o) != 0) {
    return -1;
  }
  while (download_active()) {
    dl_step();
    if (download_active()) {
#if defined(_WIN32)
      Sleep(1);
#else
      struct pollfd pfd;
      pfd.fd = (int)(g_dl.sock != INVALID_SOCKET ? g_dl.sock
                                                  : g_dl.listen_sock);
      pfd.events = POLLIN;
      pfd.revents = 0;
      (void)poll(&pfd, 1, 10);
#endif
    }
  }
  return g_dl_last_result;
}
#endif /* OMNI_CORE_TEST_HOOKS */

/* ---- upload state machine ---- */

static void ul_finish(int result) {
  if (g_ul.fp) {
    fclose(g_ul.fp);
    g_ul.fp = NULL;
  }
  if (g_ul.sock != INVALID_SOCKET) {
    sock_close(g_ul.sock);
    g_ul.sock = INVALID_SOCKET;
  }
  if (g_ul.is_reverse) {
    if (result == 0) {
      offer_t *o = offer_find_local(g_ul.offer.id);
      noticef("[info] reverse serve complete: %s", g_ul.offer.name);
      if (o) {
        o->used = 0; /* one successful serve consumes the offer */
      }
    } else {
      noticef("[error] reverse serve failed: %s", g_ul.offer.name);
    }
  }
  g_ul.state = UL_IDLE;
  g_ul_last_result = result;
}

/* Open the file and build the response header; enter SEND_HDR. */
static int ul_begin_send(void) {
  g_ul.fp = fopen(g_ul.offer.path, "rb");
  if (!g_ul.fp) {
    return -1;
  }
  g_ul.hdr_len = build_om2d_header(&g_ul.offer, g_ul.hdr);
  g_ul.hdr_sent = 0;
  g_ul.buf_len = 0;
  g_ul.buf_sent = 0;
  g_ul.done = 0;
  g_ul.state = UL_SEND_HDR;
  g_ul.last_progress_ms = now_ms();
  return 0;
}

static void ul_step(void) {
  uint32_t now = now_ms();
  uint32_t budget = XFER_STEP_BUDGET;

  if (!upload_active()) {
    return;
  }
  if (g_ul.state == UL_DRAIN) {
    /* Reverse serve: let the fetcher's FIN land on the
       still-open socket before closing (the INETD reason is
       documented at revserve_drain_to_eof in the X68000
       section; on desktop the same ordering is harmless). */
    uint8_t buf[256];
    int n = (int)recv(g_ul.sock, (char *)buf, (int)sizeof(buf), 0);
    if (n == 0 || time_due(g_ul.drain_deadline_ms, now)) {
      ul_finish(0);
    }
    return;
  }
  if ((uint32_t)(now - g_ul.last_progress_ms) > XFER_STALL_MS) {
    ul_finish(-1);
    return;
  }

  switch (g_ul.state) {
  case UL_CONNECTING:
    if (!sock_writable_now(g_ul.sock)) {
      return;
    }
    if (sock_connect_error(g_ul.sock) != 0) {
      noticef("[error] reverse serve: connect failed");
      /* Offer kept: a later OM2R may retry. Suppress the
         generic failure notice in ul_finish. */
      g_ul.is_reverse = 0;
      ul_finish(-1);
      return;
    }
    if (ul_begin_send() != 0) {
      ul_finish(-1);
    }
    return;

  case UL_RECV_REQ:
    while (g_ul.req_have < (int)sizeof(g_ul.req)) {
      int n = (int)recv(g_ul.sock, (char *)g_ul.req + g_ul.req_have,
                        sizeof(g_ul.req) - (size_t)g_ul.req_have, 0);
      if (n < 0 && sock_would_block()) {
        return;
      }
      if (n <= 0) {
        ul_finish(-1);
        return;
      }
      g_ul.req_have += n;
      g_ul.last_progress_ms = now_ms();
    }
    if (memcmp(g_ul.req, "OM2G", 4) != 0) {
      ul_finish(-1);
      return;
    }
    {
      offer_t *o = offer_find_local(read_be32(g_ul.req + 4));
      if (!o) {
        ul_finish(-1);
        return;
      }
      g_ul.offer = *o;
    }
    if (ul_begin_send() != 0) {
      ul_finish(-1);
    }
    return;

  case UL_SEND_HDR:
    while (g_ul.hdr_sent < g_ul.hdr_len) {
      int n = (int)send(g_ul.sock, (const char *)g_ul.hdr + g_ul.hdr_sent,
                        (size_t)(g_ul.hdr_len - g_ul.hdr_sent), 0);
      if (n < 0 && sock_would_block()) {
        return;
      }
      if (n <= 0) {
        ul_finish(-1);
        return;
      }
      g_ul.hdr_sent += n;
      g_ul.last_progress_ms = now_ms();
    }
    g_ul.state = UL_SEND_DATA;
    return;

  case UL_SEND_DATA:
    while (budget > 0) {
      if (g_ul.buf_sent >= g_ul.buf_len) {
        uint64_t remain = g_ul.offer.size - g_ul.done;
        size_t want;
        if (remain == 0) {
          if (g_ul.is_reverse) {
            g_ul.state = UL_DRAIN;
            g_ul.drain_deadline_ms = now_ms() + REVSERVE_EOF_WAIT_MS;
          } else {
            ul_finish(0);
          }
          return;
        }
        want = (remain > XFER_CHUNK) ? XFER_CHUNK : (size_t)remain;
        g_ul.buf_len = (int)fread(g_ul.buf, 1, want, g_ul.fp);
        g_ul.buf_sent = 0;
        if (g_ul.buf_len == 0) {
          ul_finish(-1); /* file shrank under us */
          return;
        }
      }
      {
        int avail = g_ul.buf_len - g_ul.buf_sent;
        int n;
        if ((uint32_t)avail > budget) {
          avail = (int)budget;
        }
        n = (int)send(g_ul.sock, (const char *)g_ul.buf + g_ul.buf_sent,
                      (size_t)avail, 0);
        if (n < 0 && sock_would_block()) {
          return;
        }
        if (n <= 0) {
          ul_finish(-1);
          return;
        }
        g_ul.buf_sent += n;
        g_ul.done += (uint64_t)n;
        budget -= (uint32_t)n;
        g_ul.last_progress_ms = now_ms();
        report_progress(1, g_ul.done, g_ul.offer.size,
                        &g_ul.last_reported);
      }
    }
    return;

  default:
    return;
  }
}

/* Accept-side entry: a peer connected to our file server.
   Takes ownership of the socket. */
static void start_upload_pull(sock_t client) {
  memset(&g_ul, 0, sizeof(g_ul));
  g_ul.sock = client;
  g_ul.is_reverse = 0;
  g_ul.state = UL_RECV_REQ;
  g_ul.last_progress_ms = now_ms();
}

/* Blocking drive for the host tests. */
#ifdef OMNI_CORE_TEST_HOOKS
static int serve_file_once(sock_t client) {
  if (upload_active()) {
    return -1;
  }
  (void)sock_set_nonblock(client);
  start_upload_pull(client);
  while (upload_active()) {
    ul_step();
    if (upload_active()) {
#if defined(_WIN32)
      Sleep(1);
#else
      struct pollfd pfd;
      pfd.fd = (int)g_ul.sock;
      pfd.events = POLLIN | POLLOUT;
      pfd.revents = 0;
      (void)poll(&pfd, 1, 10);
#endif
    }
  }
  return g_ul_last_result;
}
#endif /* OMNI_CORE_TEST_HOOKS */

static int tcp_server_start(uint16_t tcp_port) {
  sock_t s = socket(AF_INET, SOCK_STREAM, 0);
  if (s == INVALID_SOCKET) {
    return -1;
  }

  #ifdef SO_REUSEADDR
  {
    int yes = 1;
    (void)setsockopt(s, SOL_SOCKET, SO_REUSEADDR, (const char *)&yes, (socklen_t)sizeof(yes));
  }
  #endif

  struct sockaddr_in local;
  memset(&local, 0, sizeof(local));
  local.sin_family = AF_INET;
  local.sin_addr.s_addr = htonl(INADDR_ANY);
  local.sin_port = htons(tcp_port);

  if (bind(s, (struct sockaddr *)&local, (socklen_t)sizeof(local)) == SOCKET_ERROR) {
    sock_close(s);
    return -1;
  }
  if (listen(s, 4) == SOCKET_ERROR) {
    sock_close(s);
    return -1;
  }

  (void)sock_set_nonblock(s);
  g_tcp_listen = s;
  return 0;
}

static void tcp_server_stop(void) {
  if (g_tcp_listen != INVALID_SOCKET) {
    sock_close(g_tcp_listen);
    g_tcp_listen = INVALID_SOCKET;
  }
}

static void tcp_server_poll_and_serve(void) {
  struct sockaddr_in cli;
  socklen_t cl = (socklen_t)sizeof(cli);
  sock_t c;
  if (g_tcp_listen == INVALID_SOCKET || upload_active()) {
    /* One upload at a time: further connections wait in the
       listen backlog until the current serve finishes. */
    return;
  }
  c = accept(g_tcp_listen, (struct sockaddr *)&cli, &cl);
  if (c == INVALID_SOCKET) {
    return;
  }
  noticef("[info] file connection from %s", inet_ntoa(cli.sin_addr));
  /* Winsock accept() inherits the listener's non-blocking
     state; POSIX accept() does not. The state machine wants
     non-blocking either way. */
  (void)sock_set_nonblock(c);
  start_upload_pull(c);
}
#endif /* __human68k__ */

/* ---------------- reverse-fetch serving (OM2R) ----------------
   A fetcher of a port-0 offer broadcasts OM2R|<id>|<ip>|<port>
   (see the offer protocol comment above). Requests are queued
   during the receive drain and executed after it - the same
   display-order discipline as deferred downloads: the connect
   and push must not starve the drain or overtake chat that
   arrived earlier. Executing a request connects OUT to the
   fetcher and pushes the offer's OM2D stream; one successful
   serve consumes the offer (X68000 offers have always been
   one-shot). Requests for offers we do not hold locally are
   ignored: every node hears the broadcast, only the owner
   acts. A failed connect keeps the offer, so a later OM2R
   can retry. */
#define MAX_REVSERVE_REQS 4

typedef struct {
  int used;
  uint32_t id;
  struct in_addr dst;
  uint16_t port;
} revserve_req_t;

static revserve_req_t g_revserve_reqs[MAX_REVSERVE_REQS];

/* OM2R|<id>|<ip>|<port>: decimal and dotted-quad fields only,
   never Shift_JIS text, so plain byte scanning is safe. */
static int parse_revserve_msg(const char *pkt, uint32_t *id_out,
                              uint32_t *ip_be_out,
                              uint16_t *port_out) {
  const char *p;
  char tmp[64];
  int n;

  if (!pkt || strncmp(pkt, "OM2R|", 5) != 0) {
    return -1;
  }
  p = pkt + 5;

  /* id */
  n = 0;
  while (p[n] && p[n] != '|') {
    if (p[n] < '0' || p[n] > '9') return -1;
    n++;
  }
  if (p[n] != '|' || n == 0 || n >= (int)sizeof(tmp)) return -1;
  memcpy(tmp, p, (size_t)n);
  tmp[n] = '\0';
  {
    unsigned long v = strtoul(tmp, NULL, 10);
    if (v == 0 || v > 0xFFFFFFFFUL) return -1;
    *id_out = (uint32_t)v;
  }
  p += n + 1;

  /* ip (dotted quad) */
  n = 0;
  while (p[n] && p[n] != '|') {
    if (!((p[n] >= '0' && p[n] <= '9') || p[n] == '.')) return -1;
    n++;
  }
  if (p[n] != '|' || n == 0 || n >= (int)sizeof(tmp)) return -1;
  memcpy(tmp, p, (size_t)n);
  tmp[n] = '\0';
  if (parse_ipv4(tmp, ip_be_out) != 0) return -1;
  p += n + 1;

  /* port (last field) */
  n = 0;
  while (p[n]) {
    if (p[n] < '0' || p[n] > '9') return -1;
    n++;
  }
  if (n == 0 || n >= (int)sizeof(tmp)) return -1;
  memcpy(tmp, p, (size_t)n);
  tmp[n] = '\0';
  {
    unsigned long v = strtoul(tmp, NULL, 10);
    if (v < 1 || v > 65535) return -1;
    *port_out = (uint16_t)v;
  }
  return 0;
}

static void revserve_enqueue(uint32_t id, struct in_addr dst,
                             uint16_t port) {
  int i;
  int free_idx = -1;
  for (i = 0; i < MAX_REVSERVE_REQS; i++) {
    if (!g_revserve_reqs[i].used) {
      if (free_idx < 0) free_idx = i;
      continue;
    }
    if (g_revserve_reqs[i].id == id &&
        g_revserve_reqs[i].dst.s_addr == dst.s_addr &&
        g_revserve_reqs[i].port == port) {
      return; /* duplicate (the fetcher re-sends while waiting) */
    }
  }
  if (free_idx < 0) {
    return; /* queue full: drop silently */
  }
  g_revserve_reqs[free_idx].used = 1;
  g_revserve_reqs[free_idx].id = id;
  g_revserve_reqs[free_idx].dst = dst;
  g_revserve_reqs[free_idx].port = port;
}

static void revserve_reqs_clear(void) {
  memset(g_revserve_reqs, 0, sizeof(g_revserve_reqs));
}

#if defined(__human68k__)
/* After a reverse serve, wait (bounded) for the fetcher to
   close its side before closing ours, discarding anything
   further it sends. Reason: the fetcher's FIN must reach a
   socket the application still owns. On the INETD stack under
   pix68k an inbound FIN that arrives for a connection the
   application has ALREADY closed stops the driver's whole
   protocol processing, exactly like an inbound SYN does
   (measured 2026-11-30: the pushed transfer completed and
   was ACKed, the fetcher's FIN got no answer, and ARP/ICMP/
   UDP were dead from that moment). Receiving the FIN as an
   EOF on the still-open socket - the same ordering the
   download path has always had, where the sender's FIN is
   consumed while the receiver still holds the socket - keeps
   the close handshake on the safe side of the driver. The
   final ACK of our own FIN still arrives after close(), but
   plain ACKs are proven harmless by every download. */
static void revserve_drain_to_eof(sock_t s) {
  uint8_t buf[256];
  uint32_t deadline = now_ms() + REVSERVE_EOF_WAIT_MS;
  (void)sock_set_nonblock(s);
  while (!time_due(deadline, now_ms())) {
    int n = (int)recv(s, (char *)buf, (int)sizeof(buf), 0);
    if (n == 0) {
      return; /* fetcher closed: EOF consumed on a live socket */
    }
    if (n > 0) {
      continue; /* protocol violation (push is one-way): discard */
    }
    /* No data right now: brief busy pause, then retry. A hard
       error (e.g. a reset) also lands here; the deadline bounds
       the wait either way, and errno cannot be trusted to
       distinguish the cases on the X68000 stack. */
    {
      uint32_t until = now_ms() + 5;
      while (!time_due(until, now_ms())) {
        /* spin */
      }
    }
  }
}

/* Execute every queued reverse serve, in slot order. Called
   from omni_core_poll() after the receive drain. The transfer
   blocks while it runs (X68000 exception, see the design
   note at the transfer section). */
static void process_revserve_reqs(void) {
  int i;
  for (i = 0; i < MAX_REVSERVE_REQS; i++) {
    revserve_req_t req;
    offer_t *o;
    sock_t s;
    struct sockaddr_in addr;
    if (!g_revserve_reqs[i].used) {
      continue;
    }
    req = g_revserve_reqs[i];
    g_revserve_reqs[i].used = 0;
    o = offer_find_local(req.id);
    if (!o) {
      continue; /* not ours, or already served */
    }
    s = socket(AF_INET, SOCK_STREAM, 0);
    if (s == INVALID_SOCKET) {
      continue;
    }
    memset(&addr, 0, sizeof(addr));
    addr.sin_family = AF_INET;
    addr.sin_port = htons(req.port);
    addr.sin_addr = req.dst;
    noticef("[info] reverse-serving offer id=%u to %s:%u ...",
            (unsigned)req.id, inet_ntoa(req.dst), (unsigned)req.port);
    if (connect(s, (struct sockaddr *)&addr,
                (socklen_t)sizeof(addr)) == SOCKET_ERROR) {
      noticef("[error] reverse serve: connect failed");
      sock_close(s);
      continue; /* offer kept: a later OM2R may retry */
    }
    g_blocking_xfer_active = 1;
    g_blocking_xfer_cancel = 0;
    if (serve_send_stream(s, o) == 0) {
      noticef("[info] reverse serve complete: %s", o->name);
      o->used = 0; /* one successful serve consumes the offer */
      /* Let the fetcher's FIN land on the still-open socket
         before we close (see revserve_drain_to_eof). */
      revserve_drain_to_eof(s);
    } else {
      noticef("[error] reverse serve failed: %s", o->name);
    }
    g_blocking_xfer_active = 0;
    sock_close(s);
  }
}
#else
/* Start at most one queued reverse serve (the upload slot is
   shared with pull serves). Called from omni_core_poll()
   after the receive drain; the transfer then advances in
   ul_step(). A failed connect keeps the offer, so a later
   OM2R can retry. */
static void process_revserve_reqs(void) {
  int i;
  if (upload_active()) {
    return;
  }
  for (i = 0; i < MAX_REVSERVE_REQS; i++) {
    revserve_req_t req;
    offer_t *o;
    struct sockaddr_in addr;
    if (!g_revserve_reqs[i].used) {
      continue;
    }
    req = g_revserve_reqs[i];
    g_revserve_reqs[i].used = 0;
    o = offer_find_local(req.id);
    if (!o) {
      continue; /* not ours, or already served */
    }
    memset(&g_ul, 0, sizeof(g_ul));
    g_ul.offer = *o;
    g_ul.is_reverse = 1;
    g_ul.sock = socket(AF_INET, SOCK_STREAM, 0);
    if (g_ul.sock == INVALID_SOCKET) {
      return;
    }
    (void)sock_set_nonblock(g_ul.sock);
    memset(&addr, 0, sizeof(addr));
    addr.sin_family = AF_INET;
    addr.sin_port = htons(req.port);
    addr.sin_addr = req.dst;
    noticef("[info] reverse-serving offer id=%u to %s:%u ...",
            (unsigned)req.id, inet_ntoa(req.dst), (unsigned)req.port);
    g_ul.last_progress_ms = now_ms();
    if (connect(g_ul.sock, (struct sockaddr *)&addr,
                (socklen_t)sizeof(addr)) == 0) {
      if (ul_begin_send() != 0) {
        ul_finish(-1);
      }
    } else if (sock_connect_pending()) {
      g_ul.state = UL_CONNECTING;
    } else {
      noticef("[error] reverse serve: connect failed");
      sock_close(g_ul.sock);
      g_ul.sock = INVALID_SOCKET;
      g_ul.state = UL_IDLE;
    }
    return; /* one serve at a time */
  }
}
#endif

/* ---------------- deferred downloads ----------------
   omni_core_get_deferred() queues a download instead of running
   it inline. The queue exists to protect DISPLAY ORDER around
   an offer: a frontend that reacts to on_offer by downloading
   at once (the demo driver does) runs inside the receive drain
   of omni_core_poll(), and a blocking download there starves
   the drain - a chat packet sent before the offer but sitting
   behind it in the socket queue (or reordered in flight) is
   only delivered after the download, so the frontend's
   "received the file" report can be displayed before the
   earlier "I will send a file" line (observed in the demo dry
   run, 2026-11-30).

   A queued request becomes due only when BOTH hold:
   - it was queued in an earlier poll cycle than the current
     one (never in the cycle that queued it), and
   - it is at least DEFERRED_GET_GRACE_MS old.
   Due requests run at the end of a poll's drain phase, so every
   packet that has arrived by then has already been delivered.
   The cycle condition alone would not bound the reordering
   window: frontends pump poll() at very different rates (the
   FLTK GUI every 50 ms, the console in a tight loop), so one
   cycle can be a millisecond. The grace period makes the
   covered window explicit and pump-rate independent.

   The entry is popped BEFORE its download starts, so callbacks
   fired during the download (progress, notices, and the
   completion callback itself) see a consistent queue and may
   safely queue further requests; those carry the current cycle
   number and cannot run until a later cycle - the deferred
   phase never recurses into itself or into omni_core_poll().

   The transfer itself then runs through the non-blocking
   state machine (desktop) like an immediate omni_core_get();
   if a download is already in progress, a due request stays
   queued until the slot frees. */
#define MAX_DEFERRED_GETS 4
#define DEFERRED_GET_GRACE_MS 200

typedef struct {
  struct in_addr host; /* remote offers are keyed by (host, id) */
  uint32_t id;
  unsigned long queued_poll; /* g_poll_seq when queued */
  uint32_t queued_ms;        /* now_ms() when queued */
} deferred_get_t;

static deferred_get_t g_deferred_gets[MAX_DEFERRED_GETS];
static int g_deferred_head = 0;  /* index of the oldest entry */
static int g_deferred_count = 0;
/* Poll cycle counter, incremented once per omni_core_poll(). */
static unsigned long g_poll_seq = 0;

/* Append a request. Returns 0 on success, -1 when full. */
static int deferred_get_enqueue(struct in_addr host, uint32_t id,
                                unsigned long seq, uint32_t now) {
  int idx;
  deferred_get_t *e;
  if (g_deferred_count >= MAX_DEFERRED_GETS) {
    return -1;
  }
  idx = (g_deferred_head + g_deferred_count) % MAX_DEFERRED_GETS;
  e = &g_deferred_gets[idx];
  e->host = host;
  e->id = id;
  e->queued_poll = seq;
  e->queued_ms = now;
  g_deferred_count++;
  return 0;
}

/* Pop the oldest request when it is due in cycle `seq` at time
   `now` (queued in an earlier cycle AND past the grace period).
   Returns 1 and fills *out when a request was popped. Only the
   head is tested: requests run strictly in queue order, and
   every entry behind the head was queued no earlier, so if the
   head is not due, none of them is. */
static int deferred_get_pop_due(unsigned long seq, uint32_t now,
                                deferred_get_t *out) {
  deferred_get_t *e;
  if (g_deferred_count == 0) {
    return 0;
  }
  e = &g_deferred_gets[g_deferred_head];
  if (e->queued_poll >= seq) {
    return 0; /* queued this cycle: a full cycle must pass */
  }
  if (!time_due(e->queued_ms + DEFERRED_GET_GRACE_MS, now)) {
    return 0; /* still inside the reordering grace period */
  }
  *out = *e;
  g_deferred_head = (g_deferred_head + 1) % MAX_DEFERRED_GETS;
  g_deferred_count--;
  return 1;
}

static void deferred_gets_clear(void) {
  g_deferred_head = 0;
  g_deferred_count = 0;
}

/* Start due deferred downloads, in queue order. Called from
   omni_core_poll() after the receive drain. The offer is looked
   up again at execution time (the table may have changed since
   queueing); a vanished offer completes with result -1. On
   desktop only one download runs at a time: a due request
   behind an active download stays queued (the pop is undone
   by re-queueing at the head via the count/head bookkeeping
   below - simpler: peek first, pop only when starting). */
static void process_deferred_gets(void) {
  deferred_get_t e;
#if !defined(__human68k__)
  if (download_active()) {
    return;
  }
#endif
  while (deferred_get_pop_due(g_poll_seq, now_ms(), &e)) {
    offer_t *o = offer_find_remote(e.host, e.id);
    if (!o) {
      noticef("[error] deferred download: offer id=%u no longer exists",
              (unsigned)e.id);
      if (g_cb.on_download_complete) {
        g_cb.on_download_complete(g_cb.ud, e.id, -1);
      }
      continue;
    }
#if defined(__human68k__)
    {
      int rc = download_file(o);
      if (g_cb.on_download_complete) {
        g_cb.on_download_complete(g_cb.ud, e.id, rc);
      }
    }
#else
    if (start_download(o) != 0) {
      if (g_cb.on_download_complete) {
        g_cb.on_download_complete(g_cb.ud, e.id, -1);
      }
      continue;
    }
    return; /* one download at a time; the rest stay queued */
#endif
  }
}

/* ---------------- public API ---------------- */

/* Default nickname when the frontend does not supply one: the
   machine's host name (first label only), so a peer is identified
   by its machine rather than by a user account name. Falls back
   to "anon" when no host name is available (always, on X68000). */
static const char *default_nick(void) {
#if !defined(__human68k__)
  static char host[128];
#endif
#if defined(__human68k__)
  /* The build supplies the OS name (OMNI_NICK_OS: "Human68k"
     for the console build, "SX-Window" for the SX build); the
     local IP is appended in omni_core_init() so several X68000
     machines on one LAN stay distinguishable. */
  #if defined(OMNI_NICK_OS)
    return OMNI_NICK_OS;
  #else
    return "anon";
  #endif
#elif defined(_WIN32)
  {
    DWORD n = (DWORD)sizeof(host);
    if (!GetComputerNameA(host, &n) || !host[0]) {
      return "anon";
    }
  }
#else
  if (gethostname(host, (int)sizeof(host)) != 0 || !host[0]) {
    return "anon";
  }
  host[sizeof(host) - 1] = '\0';
#endif
#if !defined(__human68k__)
  {
    char *dot = strchr(host, '.');
    if (dot) {
      *dot = '\0';
    }
    if (!host[0]) {
      return "anon";
    }
    /* Keep the default short enough for the wire limit. */
    text_truncate_local(host, 24);
  }
  return host;
#endif
}

int omni_core_init(const omni_config *cfg, const omni_callbacks *cb) {
  const char *nick = (cfg && cfg->nick) ? cfg->nick : NULL;
  int nick_is_default = 0;
  if (!nick) {
    nick = default_nick();
    nick_is_default = 1;
  }
  int port = (cfg && cfg->port) ? cfg->port : DEFAULT_PORT;

  memset(&g_cb, 0, sizeof(g_cb));
  if (cb) {
    g_cb = *cb;
  }
  memset(g_offers, 0, sizeof(g_offers));
  memset(g_peers, 0, sizeof(g_peers));
  memset(&g_self_peer, 0, sizeof(g_self_peer));
  g_self_valid = 0;
  memset(g_hello_replies, 0, sizeof(g_hello_replies));
  memset(g_msg_seen, 0, sizeof(g_msg_seen));
  g_msg_seen_next = 0;
  g_msg_seq = 0;
  deferred_gets_clear();
  revserve_reqs_clear();
#if !defined(__human68k__)
  memset(&g_dl, 0, sizeof(g_dl));
  g_dl.sock = INVALID_SOCKET;
  g_dl.listen_sock = INVALID_SOCKET;
  memset(&g_ul, 0, sizeof(g_ul));
  g_ul.sock = INVALID_SOCKET;
#endif
  g_poll_seq = 0;
  g_startup_resend_due_ms = 0;
  g_tcp_listen = INVALID_SOCKET;
  g_udp = INVALID_SOCKET;
  g_ready = 0;

  if (port < 1 || port > 65534) {
    noticef("Invalid port number: %d (must be 1-65534)", port);
    return -1;
  }

  /* Nickname: converted to the wire format (Shift_JIS) once,
     here. The limit is 1..MAX_NICK-1 bytes on the wire, with no
     '|' at a character boundary (packet separator), no control
     characters, and no broken 2-byte characters. A '|' that is
     the trail byte of a 2-byte character is fine. */
  {
    char nick_conv[MAX_NICK * 2];
    text_local_to_wire(nick, nick_conv, (int)sizeof(nick_conv));
    if ((nick_conv[0] == '\0' || strlen(nick_conv) >= MAX_NICK ||
         sjis_check_text(nick_conv, 1) != 0) && nick_is_default) {
      /* A default (host name) must never make init fail. */
      nick = "anon";
      text_local_to_wire(nick, nick_conv, (int)sizeof(nick_conv));
    }
    if (nick_conv[0] == '\0' || strlen(nick_conv) >= MAX_NICK ||
        sjis_check_text(nick_conv, 1) != 0) {
      return -2;
    }
    strcpy(g_nick_wire, nick_conv);
    copy_bounded(g_nick_local, (int)sizeof(g_nick_local), nick);
    text_truncate_local(g_nick_local, (int)sizeof(g_nick_local) - 1);
  }

  srand((unsigned)time(NULL));
  g_rng_state = (uint32_t)time(NULL) ^ ((uint32_t)(unsigned)port << 16) ^
                (uint32_t)(uintptr_t)&g_rng_state;
  if (g_rng_state == 0) {
    g_rng_state = 0x9E3779B9u;
  }
  (void)rng_next();
  /* Per-process boot value for chat message IDs: two rng draws
     plus the clock, so a restarted sender does not reuse the
     (boot, seq) pairs receivers still hold in their dedupe
     caches. */
  g_msg_boot = (rng_next() << 16) ^ rng_next() ^ (uint32_t)time(NULL);

#if !defined(_WIN32) && !defined(__human68k__)
  /* A disconnected TCP peer must not kill the process with SIGPIPE;
     send() should return an error instead. */
  signal(SIGPIPE, SIG_IGN);
#endif

  if (net_init() != 0) {
    noticef("net_init() failed");
    return -1;
  }

  g_udp = socket(AF_INET, SOCK_DGRAM, 0);
  if (g_udp == INVALID_SOCKET) {
    noticef("socket() failed: %s", net_last_error_str());
    net_cleanup();
    return -1;
  }

  /* Best-effort socket options (guarded for X68000/libsocket). */
  {
    int yes = 1;
    #ifdef SO_REUSEADDR
      (void)setsockopt(g_udp, SOL_SOCKET, SO_REUSEADDR, (const char *)&yes, (socklen_t)sizeof(yes));
    #endif
    #ifdef SO_REUSEPORT
      (void)setsockopt(g_udp, SOL_SOCKET, SO_REUSEPORT, (const char *)&yes, (socklen_t)sizeof(yes));
    #endif
    #ifdef SO_BROADCAST
      (void)setsockopt(g_udp, SOL_SOCKET, SO_BROADCAST, (const char *)&yes, (socklen_t)sizeof(yes));
    #endif
  }

  /* Bind local UDP port */
  {
    struct sockaddr_in local;
    memset(&local, 0, sizeof(local));
    local.sin_family = AF_INET;
    local.sin_addr.s_addr = htonl(INADDR_ANY);
    local.sin_port = htons((unsigned short)port);

    if (bind(g_udp, (struct sockaddr *)&local, (socklen_t)sizeof(local)) == SOCKET_ERROR) {
      noticef("bind() failed: %s", net_last_error_str());
      sock_close(g_udp);
      g_udp = INVALID_SOCKET;
      net_cleanup();
      return -1;
    }
  }

  /* Broadcast destinations: an explicit comma-separated list
     from the frontend, or automatic (the subnet-directed
     broadcast of each local interface, falling back to
     255.255.255.255). See docs/protocol.md. */
  if (cfg && cfg->broadcast) {
    if (parse_broadcast_list(cfg->broadcast, (uint16_t)port) != 0) {
      noticef("Invalid broadcast IP: %s", cfg->broadcast);
      sock_close(g_udp);
      g_udp = INVALID_SOCKET;
      net_cleanup();
      return -1;
    }
  } else {
    build_auto_dests((uint16_t)port);
  }
  build_dests_summary();

  (void)sock_set_nonblock(g_udp); /* also keeps a failed sendto() from
                                     spinning inside libsocket on X68000 */

  g_tcp_port = (uint16_t)(port + 1);

#if !defined(__human68k__)
  if (tcp_server_start(g_tcp_port) != 0) {
    noticef("Warning: could not start TCP file server on port %u", (unsigned)g_tcp_port);
  }
#endif

#if defined(__human68k__)
  if (nick_is_default) {
    /* Append "(local IP)" to the OS-name default, e.g.
       "Human68k(192.168.11.20)", from own_primary_addr() -
       the shared display-address source (TI interface list
       on this platform). A getsockname() probe must not be
       used here: under INETD.X it reports 0.0.0.0 for an
       unbound socket, which silently dropped this suffix
       there while hfsnet worked. If the address cannot be
       determined, the plain OS name is kept. */
    uint32_t addr = own_primary_addr();
    if (addr != 0) {
      char full[MAX_NICK * 2 + 24];
      const unsigned char *b = (const unsigned char *)&addr;
      snprintf(full, sizeof(full), "%s(%u.%u.%u.%u)", g_nick_local,
               (unsigned)b[0], (unsigned)b[1], (unsigned)b[2],
               (unsigned)b[3]);
      if (strlen(full) < MAX_NICK) {
        snprintf(g_nick_wire, sizeof(g_nick_wire), "%s", full);
        snprintf(g_nick_local, sizeof(g_nick_local), "%s", full);
      }
    }
  }
#endif

  /* After the nickname is final (the X68000 default-nick IP
     suffix above) and the destinations are known: register
     the self entry for the member list. */
  self_register();

  g_ready = 1;
  send_hello();
  /* One startup re-send, 5 s later, in case the first hello (or
     some replies to it) were lost; poll-driven, exactly once.
     send_hello() refreshes g_last_hello, so the regular 45 s
     cadence simply continues from the re-send. */
  g_startup_resend_due_ms = now_ms() + HELLO_STARTUP_RESEND_MS;
  return 0;
}

void omni_core_shutdown(void) {
  g_self_valid = 0;
  memset(g_hello_replies, 0, sizeof(g_hello_replies));
  /* Queued deferred downloads are dropped silently: the process
     is going away, and their completion callbacks never fire. */
  deferred_gets_clear();
  revserve_reqs_clear();
#if !defined(__human68k__)
  /* Abort in-progress transfers silently (no callbacks: the
     frontend is going away), removing any partial download. */
  if (g_dl.fp) {
    fclose(g_dl.fp);
    g_dl.fp = NULL;
  }
  if (g_dl.partname[0]) {
    remove(g_dl.partname);
    g_dl.partname[0] = '\0';
  }
  if (g_dl.sock != INVALID_SOCKET) {
    sock_close(g_dl.sock);
    g_dl.sock = INVALID_SOCKET;
  }
  if (g_dl.listen_sock != INVALID_SOCKET) {
    sock_close(g_dl.listen_sock);
    g_dl.listen_sock = INVALID_SOCKET;
  }
  g_dl.state = DL_IDLE;
  if (g_ul.fp) {
    fclose(g_ul.fp);
    g_ul.fp = NULL;
  }
  if (g_ul.sock != INVALID_SOCKET) {
    sock_close(g_ul.sock);
    g_ul.sock = INVALID_SOCKET;
  }
  g_ul.state = UL_IDLE;
#endif
  g_startup_resend_due_ms = 0;
  if (g_udp != INVALID_SOCKET) {
    sock_close(g_udp);
    g_udp = INVALID_SOCKET;
  }
  tcp_server_stop();
  net_cleanup();
  g_ready = 0;
}

void omni_core_poll(void) {
  if (!g_ready) {
    return;
  }
  g_poll_seq++;

  /* Presence upkeep: startup re-send (once), periodic hello,
     due hello replies, peer expiry. */
  if (g_startup_resend_due_ms != 0 &&
      time_due(g_startup_resend_due_ms, now_ms())) {
    g_startup_resend_due_ms = 0;
    send_hello();
  }
  if (time(NULL) - g_last_hello >= HELLO_INTERVAL_SEC) {
    send_hello();
  }
  process_hello_replies();
  peers_expire();

  /* Drain pending UDP packets */
  for (;;) {
    char buf[MAX_PKT];
    struct sockaddr_in from;
    int from_len = (int)sizeof(from);

    int n = udp_recvfrom_nb(g_udp, buf, (int)sizeof(buf) - 1, &from, &from_len);
    if (n < 0) {
      noticef("recvfrom() failed: %s", net_last_error_str());
      break;
    }
    if (n == 0) {
      break;
    }
    buf[n] = '\0';

    /* Presence hello? */
    {
      char hnick[MAX_NICK];
      if (parse_hello_packet(buf, hnick, (int)sizeof(hnick)) == 0) {
        char nick_local[MAX_NICK * 2];
        if (is_self_packet(&from, hnick)) {
          continue; /* own hello coming back: not a peer */
        }
        text_wire_to_local(hnick, nick_local, (int)sizeof(nick_local));
        if (peer_touch(inet_ntoa(from.sin_addr), nick_local)) {
          /* Newly learned from its OM0: answer with one unicast
             OM0 (jittered) so the peer learns us at once instead
             of at our next periodic hello. Learning from OM1 or
             OM2O never triggers a reply. */
          schedule_hello_reply(&from);
        }
        continue;
      }
    }

    /* Chat? */
    {
      char from_nick[MAX_NICK];
      char from_text[MAX_TEXT];
      uint32_t msg_boot = 0, msg_seq = 0;
      int msg_has_id = 0;
      if (parse_chat_packet_id(buf, from_nick, (int)sizeof(from_nick),
                               from_text, (int)sizeof(from_text),
                               &msg_boot, &msg_seq, &msg_has_id) == 0) {
        char nick_local[MAX_NICK * 2];
        if (is_self_packet(&from, from_nick)) {
          continue; /* own line coming back: the send echo is
                       the one display of it */
        }
        if (msg_has_id &&
            msg_seen_before(from_nick, msg_boot, msg_seq)) {
          continue; /* same message delivered again via another
                       interface pair (dual-homed LAN) */
        }
        char text_local[MAX_TEXT * 2];
        text_wire_to_local(from_nick, nick_local, (int)sizeof(nick_local));
        text_wire_to_local(from_text, text_local, (int)sizeof(text_local));
        peer_touch(inet_ntoa(from.sin_addr), nick_local);
        if (g_cb.on_chat) {
          g_cb.on_chat(g_cb.ud, inet_ntoa(from.sin_addr), nick_local, text_local);
        }
        continue;
      }
    }

    /* File offer? */
    {
      char onick[MAX_NICK];
      char oname[MAX_TEXT];
      uint32_t oid = 0;
      uint16_t otcp = 0;
      uint64_t osz = 0;
      if (parse_offer_msg(buf, onick, (int)sizeof(onick), &oid, &otcp, oname, (int)sizeof(oname), &osz) == 0) {
        char onick_local[MAX_NICK * 2];
        if (is_self_packet(&from, onick)) {
          continue; /* own offer coming back: not a remote file */
        }
        char oname_local[MAX_TEXT * 2];
        text_wire_to_local(onick, onick_local, (int)sizeof(onick_local));
        text_wire_to_local(oname, oname_local, (int)sizeof(oname_local));
        peer_touch(inet_ntoa(from.sin_addr), onick_local);
        if (offer_add_remote(onick_local, from.sin_addr, oid, otcp,
                             oname_local, osz) &&
            g_cb.on_offer) {
          offer_t *o = offer_find_remote(from.sin_addr, oid);
          if (o) {
            omni_offer_info v;
            memset(&v, 0, sizeof(v));
            v.id = o->id;
            v.tcp_port = o->tcp_port;
            copy_bounded(v.host_ip, (int)sizeof(v.host_ip), inet_ntoa(o->host));
            copy_bounded(v.nick, (int)sizeof(v.nick), o->nick);
            copy_bounded(v.name, (int)sizeof(v.name), o->name);
            v.size = o->size;
            g_cb.on_offer(g_cb.ud, &v);
          }
        }
        continue;
      }
    }

    /* Reverse-fetch request? Queue it; the serve itself runs
       after the drain (process_revserve_reqs). Only a node
       holding the id as a LOCAL offer queues it - every node
       hears the broadcast, and a fetcher never holds the offer
       locally, so our own requests coming back are ignored
       here without needing a self filter (OM2R has no nick). */
    {
      uint32_t rid = 0;
      uint32_t rip_be = 0;
      uint16_t rport = 0;
      if (parse_revserve_msg(buf, &rid, &rip_be, &rport) == 0) {
        if (offer_find_local(rid)) {
          struct in_addr dst;
          dst.s_addr = rip_be;
          revserve_enqueue(rid, dst, rport);
        }
        continue;
      }
    }

    /* Unknown packet: hand the raw text to on_chat with no nick,
       matching the console's historical behaviour. */
    if (g_cb.on_chat) {
      g_cb.on_chat(g_cb.ud, inet_ntoa(from.sin_addr), NULL, buf);
    }
  }

  /* Deferred downloads run only now, with the receive queue
     drained: everything that arrived before this point has been
     delivered, so no completion report can overtake an earlier
     chat line that was queued behind its offer. */
  process_deferred_gets();

  /* Queued reverse serves run after the drain too, for the
     same reason (and after deferred downloads, so a node that
     is both fetching and serving does the fetch first). */
  process_revserve_reqs();

  /* Accept one TCP file request if present (non-X68000). */
  tcp_server_poll_and_serve();

#if !defined(__human68k__)
  /* Advance in-progress transfers by one bounded step each.
     This runs after the UDP drain, so chat that arrived while
     the previous step ran is delivered before more file bytes
     move; neither step can starve the drain. */
  dl_step();
  ul_step();
#endif
}

int omni_core_send_chat(const char *text) {
  char pkt[MAX_PKT];
  char line_wire[MAX_TEXT];
  int rc;
  if (!g_ready || !text) {
    return -1;
  }
  text_local_to_wire(text, line_wire, (int)sizeof(line_wire));
  /* Fresh message ID per send (demo lines and --send one-shots
     come through here too). The local echo below is not put in
     the dedupe cache: our own packets are dropped by
     is_self_packet() before the cache is consulted. */
  g_msg_seq++;
  format_chat_packet(pkt, (int)sizeof(pkt), g_nick_wire, line_wire,
                     g_msg_boot, g_msg_seq);
  rc = sendto_all_dests(g_udp, pkt);
  if (rc == 0 && g_cb.on_chat) {
    /* The one local echo of an own line, owned by the core so
       every frontend (and the demo driver) shows it exactly
       once, in the same "[ip] nick: text" shape as a received
       line. The network can never produce a second copy:
       is_self_packet() drops our own packets when they come
       back. The address shown is our primary local address
       toward the first broadcast destination (127.0.0.1 when
       it cannot be determined). */
    char ip_str[16];
    struct in_addr a;
    a.s_addr = own_primary_addr();
    if (a.s_addr == 0) {
      a.s_addr = htonl(0x7f000001u); /* 127.0.0.1 */
    }
    snprintf(ip_str, sizeof(ip_str), "%s", inet_ntoa(a));
    g_cb.on_chat(g_cb.ud, ip_str, g_nick_local, text);
  }
  return rc;
}

int omni_core_send_offer(const char *path, uint32_t *out_id) {
  uint32_t id;
  if (!g_ready || !path || !path[0]) {
    return -1;
  }
  id = gen_xfer_id();

#if defined(__human68k__)
  /* X68000 offers are REVERSE-FETCH (tcp_port 0): this build
     never creates a TCP listener, and send_offer returns at
     once. Serving happens later, when a fetcher's OM2R makes
     process_revserve_reqs() connect OUT to the fetcher and
     push the file.

     Why: on the Keisoku Giken INETD stack under pix68k, the
     first inbound TCP SYN - to the listened port, and equally
     to a CLOSED port with no listener at all - permanently
     stops the driver's whole protocol processing (ARP, ICMP,
     UDP and TCP, in and out), while applications are told
     nothing (their sendto calls keep "succeeding" into the
     dead stack). Proven 2026-11-30 with raw probes in GUI
     mode: the application state is irrelevant (UDP pump loop,
     blocking accept, blocking recvfrom and the old poll()
     serve wait all wedge identically on the SYN), so no
     accept-side pattern can ever let a handshake begin; the
     only serving direction left is outbound. Evidence and
     pcaps: docs/development.md (2026-11-30 entry). Real
     X68000 hardware is untested; hfsnet guests take this same
     path for uniformity (their outbound connections work
     through the relay exactly like downloads do). */
  if (offer_add_local(g_nick_wire, path, id, 0) != 0) {
    noticef("[error] cannot open file: %s", path);
    return -1;
  }
  {
    offer_t *o = offer_find_local(id);
    (void)udp_send_offer(g_udp, g_nick_wire, id, 0, o->name, o->size);
    noticef("[info] offered file id=%u name=%s size=%llu bytes (reverse fetch)",
            (unsigned)id, o->name, (unsigned long long)o->size);
  }
  if (out_id) {
    *out_id = id;
  }
  return 0;
#else
  /* The standing TCP server was started at program startup. If it
     is not running, do not send an offer nobody can download. */
  if (g_tcp_listen == INVALID_SOCKET) {
    noticef("[error] file server is not running; offer not sent");
    return -1;
  }
  if (offer_add_local(g_nick_wire, path, id, g_tcp_port) != 0) {
    noticef("[error] cannot open file: %s", path);
    return -1;
  }
  {
    offer_t *o = offer_find_local(id);
    (void)udp_send_offer(g_udp, g_nick_wire, id, g_tcp_port, o->name, o->size);
    noticef("[info] offered file id=%u name=%s size=%llu bytes (tcp %u)",
            (unsigned)id, o->name, (unsigned long long)o->size, (unsigned)g_tcp_port);
  }
  if (out_id) {
    *out_id = id;
  }
  return 0;
#endif
}

int omni_core_get(uint32_t id) {
  int i;
  if (!g_ready) {
    return -1;
  }
  for (i = 0; i < MAX_OFFERS; i++) {
    if (g_offers[i].used && !g_offers[i].is_local && g_offers[i].id == id) {
#if defined(__human68k__)
      /* Blocking path: run to completion, then report. */
      int rc = download_file(&g_offers[i]);
      if (g_cb.on_download_complete) {
        g_cb.on_download_complete(g_cb.ud, id, rc);
      }
      return rc;
#else
      if (download_active()) {
        noticef("[error] a download is already in progress");
        return -1;
      }
      return start_download(&g_offers[i]);
#endif
    }
  }
  noticef("[error] unknown offer id=%u", (unsigned)id);
  return -1;
}

int omni_core_cancel_download(void) {
#if defined(__human68k__)
  if (g_blocking_xfer_active) {
    g_blocking_xfer_cancel = 1;
    return 0;
  }
  return -1;
#else
  if (!download_active()) {
    return -1;
  }
  noticef("[info] download cancelled; partial file removed");
  dl_finish(-1);
  return 0;
#endif
}

int omni_core_transfer_active(void) {
#if defined(__human68k__)
  return g_blocking_xfer_active;
#else
  return download_active() || upload_active();
#endif
}

int omni_core_get_deferred(uint32_t id) {
  int i;
  if (!g_ready) {
    return -1;
  }
  for (i = 0; i < MAX_OFFERS; i++) {
    if (g_offers[i].used && !g_offers[i].is_local && g_offers[i].id == id) {
      /* Remember the offer by its (host, id) key; the entry
         itself is looked up again when the download runs. */
      if (deferred_get_enqueue(g_offers[i].host, id,
                               g_poll_seq, now_ms()) != 0) {
        noticef("[error] deferred download queue full (id=%u)",
                (unsigned)id);
        return -1;
      }
      return 0;
    }
  }
  noticef("[error] unknown offer id=%u", (unsigned)id);
  return -1;
}

int omni_core_peer_count(void) {
  int n = g_self_valid ? 1 : 0;
  int i;
  for (i = 0; i < MAX_PEERS; i++) {
    if (g_peers[i].ip[0]) n++;
  }
  return n;
}

const omni_peer_info *omni_core_peer_at(int idx) {
  int i;
  if (idx < 0) {
    return NULL;
  }
  if (g_self_valid) {
    if (idx == 0) {
      return &g_self_peer;
    }
    idx--;
  }
  for (i = 0; i < MAX_PEERS; i++) {
    if (g_peers[i].ip[0]) {
      if (idx == 0) {
        return &g_peers[i];
      }
      idx--;
    }
  }
  return NULL;
}

int omni_core_offer_count(void) {
  int n = 0;
  int i;
  for (i = 0; i < MAX_OFFERS; i++) {
    if (g_offers[i].used && !g_offers[i].is_local) n++;
  }
  return n;
}

const omni_offer_info *omni_core_offer_at(int idx) {
  int i;
  int n = 0;
  if (idx < 0) {
    return NULL;
  }
  for (i = 0; i < MAX_OFFERS; i++) {
    if (g_offers[i].used && !g_offers[i].is_local) {
      if (n == idx) {
        omni_offer_info *v = &g_offer_view[i];
        memset(v, 0, sizeof(*v));
        v->id = g_offers[i].id;
        v->tcp_port = g_offers[i].tcp_port;
        copy_bounded(v->host_ip, (int)sizeof(v->host_ip), inet_ntoa(g_offers[i].host));
        copy_bounded(v->nick, (int)sizeof(v->nick), g_offers[i].nick);
        copy_bounded(v->name, (int)sizeof(v->name), g_offers[i].name);
        v->size = g_offers[i].size;
        return v;
      }
      n++;
    }
  }
  return NULL;
}

const char *omni_core_my_nick(void) {
  return g_nick_local;
}

const char *omni_core_broadcast_summary(void) {
  return g_dests_summary;
}
