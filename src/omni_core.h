/*
  omni_core.h
  Omni Messenger (omnimsg) - UI-independent core.

  The core owns the sockets, the wire protocol (chat OM1, file
  offer OM2O, presence OM0), the offer table, the peer table and
  the TCP file transfer. A frontend (console, FLTK GUI, SX-Window)
  supplies callbacks and calls omni_core_poll() from its event
  loop; the core never prints and never reads input.

  Encodings: all strings crossing this API are in the LOCAL
  encoding (UTF-8 on POSIX terminals and in the FLTK GUI,
  Shift_JIS on the X68000 and in a Japanese Windows console).
  The wire format is always Shift_JIS; conversion happens inside
  the core via src/net_compat.h.

  Single-threaded, like the rest of omnimsg: every core function
  must be called from the frontend's event loop thread.
*/

#ifndef OMNI_CORE_H
#define OMNI_CORE_H

#include <stdint.h>

#ifdef __cplusplus
extern "C" {
#endif

#define OMNI_MAX_NICK 32
#define OMNI_MAX_TEXT 512
#define OMNI_MAX_PEERS 32
#define OMNI_MAX_OFFERS 32

typedef struct {
  char nick[OMNI_MAX_NICK * 2]; /* local encoding */
  char ip[16];                  /* dotted IPv4 */
  long last_seen;               /* time_t seconds */
} omni_peer_info;

typedef struct {
  uint32_t id;
  uint16_t tcp_port;
  char host_ip[16];
  char nick[OMNI_MAX_NICK * 2]; /* local encoding */
  char name[OMNI_MAX_TEXT * 2]; /* local encoding */
  uint64_t size;
} omni_offer_info;

typedef struct {
  /* A chat message arrived. nick/text are local encoding. */
  void (*on_chat)(void *ud, const char *from_ip,
                  const char *nick, const char *text);
  /* A remote file offer arrived or was refreshed. */
  void (*on_offer)(void *ud, const omni_offer_info *offer);
  /* A status/info/warning/error line (no trailing newline). */
  void (*on_notice)(void *ud, const char *msg);
  /* Download progress; called repeatedly while receiving. */
  void (*on_download_progress)(void *ud, uint64_t done, uint64_t total);
  /* The peer table changed (join, leave, rename). */
  void (*on_peers_changed)(void *ud);
  void *ud;
} omni_callbacks;

typedef struct {
  const char *nick;      /* local encoding; NULL = default:
                            host name on desktop systems,
                            "Human68k(<IP>)" / "SX-Window(<IP>)"
                            on X68000, "anon" as a fallback */
  int port;              /* UDP port; 0 = default 24250 */
  const char *broadcast; /* comma-separated dotted IPv4 list;
                            NULL = automatic: the subnet-directed
                            broadcast address of each local
                            interface, falling back to
                            255.255.255.255 when none can be
                            determined (see docs/protocol.md) */
} omni_config;

/* Returns 0 on success, -1 on a fatal setup error (message via
   on_notice when a callback is already registered), -2 for an
   invalid nickname. Starts the TCP file server and broadcasts
   the first presence hello. */
int omni_core_init(const omni_config *cfg, const omni_callbacks *cb);
void omni_core_shutdown(void);

/* Drive the core once: run presence upkeep, drain pending UDP
   packets, serve one TCP connection if pending. */
void omni_core_poll(void);

/* Broadcast a chat message (local encoding). Returns 0 on
   success. */
int omni_core_send_chat(const char *text);

/* Offer a local file. Returns the new offer's transfer id
   (> 0), or -1 on failure. */
int omni_core_send_offer(const char *path);

/* Download a remote offer by id (blocking, like /get always was).
   Returns 0 on success. */
int omni_core_get(uint32_t id);

/* Peer table (for member lists). Count may change between
   calls; re-read after on_peers_changed. */
int omni_core_peer_count(void);
const omni_peer_info *omni_core_peer_at(int idx);

/* Remote offer table (for offer lists / get buttons). */
int omni_core_offer_count(void);
const omni_offer_info *omni_core_offer_at(int idx);

/* Own nickname in local encoding. */
const char *omni_core_my_nick(void);

/* Effective broadcast destinations as one printable string
   ("192.168.11.255, 10.0.0.255"). Valid after a successful
   omni_core_init(); empty before that. */
const char *omni_core_broadcast_summary(void);

#ifdef __cplusplus
}
#endif

#endif /* OMNI_CORE_H */
