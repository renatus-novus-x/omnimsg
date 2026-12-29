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
  int is_self;                  /* 1 for this node's own entry
                                   (index 0 of the peer table) */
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
  /* Download progress; called repeatedly while receiving
     (throttled by the core to roughly every 64 KiB). */
  void (*on_download_progress)(void *ud, uint64_t done, uint64_t total);
  /* Upload progress; called repeatedly while serving a file
     to a peer. May be NULL. */
  void (*on_upload_progress)(void *ud, uint64_t done, uint64_t total);
  /* The peer table changed (join, leave, rename). */
  void (*on_peers_changed)(void *ud);
  /* A download finished; result is 0 on success, -1 on
     failure (including cancellation). Fires for deferred
     downloads and for omni_core_get() alike, from inside
     omni_core_poll() (on X68000, where downloads still run
     to completion inside the call that started them, it
     fires before that call returns). May be NULL. */
  void (*on_download_complete)(void *ud, uint32_t id, int result);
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
   invalid nickname. Starts the TCP file server (not on X68000,
   which never listens: its offers are reverse-fetch, see
   omni_core_send_offer) and broadcasts the first presence
   hello. */
int omni_core_init(const omni_config *cfg, const omni_callbacks *cb);
void omni_core_shutdown(void);

/* Drive the core once: run presence upkeep, drain pending UDP
   packets, start due deferred downloads and queued reverse
   serves, accept one TCP file connection if pending, and
   advance any in-progress file transfer by a bounded step.
   Never blocks for a whole transfer on desktop platforms:
   chat and presence keep flowing while a large file moves.
   On X68000 transfers still run to completion inside the
   call that starts them (see omni_core_get). */
void omni_core_poll(void);

/* Broadcast a chat message (local encoding). Returns 0 on success.
   On success the core fires on_chat exactly once with our own
   nick and address, so every frontend displays the sent line
   exactly once; frontends must NOT echo sends themselves.
   Packets that originate from this node (own local address +
   own nick) are ignored on receive, so the echo is the only
   display of an own line. */
int omni_core_send_chat(const char *text);

/* Offer a local file. Returns 0 on success, -1 on failure; on
   success the new offer's id (a full uint32_t, exactly as it
   travels on the wire) is stored in *out_id when out_id is
   non-NULL. The id is deliberately NOT the return value: an id
   with the top bit set would read as a negative int and be
   mistaken for the -1 error.
   Note: on X68000 the offer is REVERSE-FETCH (wire tcp_port
   0) and this call returns at once, like everywhere else.
   The X68000 build never accepts TCP connections (on the
   Keisoku Giken INETD stack an inbound SYN permanently stops
   the driver's networking - see docs/development.md,
   2026-11-30); when a peer fetches the offer it asks with an
   OM2R packet and the core connects out to the peer and
   pushes the file from inside omni_core_poll(). One
   successful reverse serve consumes the offer. */
int omni_core_send_offer(const char *path, uint32_t *out_id);

/* Start downloading a remote offer by id. Returns 0 when the
   download has started, -1 when the id is unknown or another
   download is already in progress. The transfer itself runs
   in bounded steps from omni_core_poll(); progress arrives
   through on_download_progress and the outcome through
   on_download_complete. Exception: on X68000 the download
   still runs to completion inside this call (the INETD stack
   cannot report would-block, so a non-blocking state machine
   cannot tell "no data yet" from a dead connection there),
   and 0/-1 is then the transfer result. */
int omni_core_get(uint32_t id);

/* Cancel the in-progress download, if any: the connection is
   closed, the partial file removed, and on_download_complete
   fires with -1. Returns 0 when a download was cancelled,
   -1 when none was in progress. */
int omni_core_cancel_download(void);

/* 1 while a download or upload is in progress. Frontends can
   pump omni_core_poll() faster while this holds. */
int omni_core_transfer_active(void);

/* Queue a download of a remote offer by id instead of running
   it now. Returns 0 when queued, -1 when the id is unknown or
   the queue is full.

   The download runs inside a LATER omni_core_poll(): never in
   the poll that queued it, and only once the request is at
   least ~200 ms old, at the end of that poll's receive drain.
   A callback (typically on_offer) that starts a download this
   way therefore cannot starve the drain: a chat packet that
   was sent before the offer but arrives just after it - queued
   behind it in the socket, or reordered in flight - is drained
   and delivered through on_chat before the download begins, so
   it is displayed before any completion report the frontend
   sends from on_download_complete. Completion is reported
   through the on_download_complete callback (the requester has
   no call frame to return to). Queueing another deferred get
   from inside on_download_complete is safe; it runs in a later
   cycle like any other request.

   If another download is already in progress when a deferred
   request comes due, it stays queued and starts once the
   current download finishes. */
int omni_core_get_deferred(uint32_t id);

/* Peer table (for member lists). Index 0 is this node's own
   entry (is_self set): the core registers it locally during
   omni_core_init(), so Members shows the local user on every
   platform whether or not the stack loops our own broadcasts
   back; the self entry never expires. Remote peers follow.
   The core does NOT fire on_peers_changed for the self
   registration - it happens inside omni_core_init(), before
   the frontend's UI exists; every frontend renders the member
   list once after init, which picks the entry up. Count may
   change between calls; re-read after on_peers_changed. */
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
