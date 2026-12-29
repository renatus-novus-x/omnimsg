/*
  omni_demo.c
  Automatic demo mode driver; see omni_demo.h.

  The script lines are stored as Shift_JIS byte arrays (the wire
  encoding) so this file stays plain ASCII - the SX build
  compiles sources as CP932 - and are converted to the local
  encoding once at init via text_wire_to_local().
*/

#include "omni_demo.h"

#include <stdio.h>
#include <string.h>
#include <time.h>

#include "net_compat.h"

/* ---- script lines (Shift_JIS, NUL-terminated) ---- */

/* Line 1: "Hello. I connected in demo mode." */
static const unsigned char SJ_LINE1[] = { 0x82, 0xB1, 0x82, 0xF1, 0x82, 0xC9, 0x82, 0xBF, 0x82, 0xCD, 0x81, 0x42, 0x83, 0x66, 0x83, 0x82, 0x83, 0x82, 0x81, 0x5B, 0x83, 0x68, 0x82, 0xC5, 0x90, 0xDA, 0x91, 0xB1, 0x82, 0xB5, 0x82, 0xDC, 0x82, 0xB5, 0x82, 0xBD, 0x00 };
/* Greeting prefix of line 2: "Hello." */
static const unsigned char SJ_GREET[] = { 0x82, 0xB1, 0x82, 0xF1, 0x82, 0xC9, 0x82, 0xBF, 0x82, 0xCD, 0x81, 0x42, 0x00 };
/* Trailing part of line 2 after the label: "desu." */
static const unsigned char SJ_DESU[] = { 0x82, 0xC5, 0x82, 0xB7, 0x00 };
/* Line 3: "I am testing whether Japanese chat gets through." */
static const unsigned char SJ_LINE3[] = { 0x93, 0xFA, 0x96, 0x7B, 0x8C, 0xEA, 0x82, 0xCC, 0x83, 0x60, 0x83, 0x83, 0x83, 0x62, 0x83, 0x67, 0x82, 0xAA, 0x93, 0xCD, 0x82, 0xAD, 0x82, 0xA9, 0x8E, 0x8E, 0x82, 0xB5, 0x82, 0xC4, 0x82, 0xA2, 0x82, 0xDC, 0x82, 0xB7, 0x00 };
/* Line 4: "I can read it fine. How about your side?" */
static const unsigned char SJ_LINE4[] = { 0x82, 0xAB, 0x82, 0xBF, 0x82, 0xF1, 0x82, 0xC6, 0x93, 0xC7, 0x82, 0xDF, 0x82, 0xC4, 0x82, 0xA2, 0x82, 0xDC, 0x82, 0xB7, 0x81, 0x42, 0x82, 0xBB, 0x82, 0xBF, 0x82, 0xE7, 0x82, 0xCD, 0x82, 0xC7, 0x82, 0xA4, 0x82, 0xC5, 0x82, 0xB7, 0x82, 0xA9, 0x00 };
/* Line 5: "I will send a file." */
static const unsigned char SJ_LINE5[] = { 0x83, 0x74, 0x83, 0x40, 0x83, 0x43, 0x83, 0x8B, 0x82, 0xF0, 0x91, 0x97, 0x82, 0xE8, 0x82, 0xDC, 0x82, 0xB7, 0x00 };
/* Line 6: "I received the file." */
static const unsigned char SJ_LINE6[] = { 0x83, 0x74, 0x83, 0x40, 0x83, 0x43, 0x83, 0x8B, 0x82, 0xF0, 0x8E, 0xF3, 0x82, 0xAF, 0x8E, 0xE6, 0x82, 0xE8, 0x82, 0xDC, 0x82, 0xB5, 0x82, 0xBD, 0x00 };
/* Line 7: "The demo is complete. Thank you." */
static const unsigned char SJ_LINE7[] = { 0x83, 0x66, 0x83, 0x82, 0x82, 0xCD, 0x8A, 0xAE, 0x97, 0xB9, 0x82, 0xC5, 0x82, 0xB7, 0x81, 0x42, 0x82, 0xA0, 0x82, 0xE8, 0x82, 0xAA, 0x82, 0xC6, 0x82, 0xA4, 0x82, 0xB2, 0x82, 0xB4, 0x82, 0xA2, 0x82, 0xDC, 0x82, 0xB5, 0x82, 0xBD, 0x00 };

/* Body of demo-hello.txt (Shift_JIS, CRLF), 165 bytes. */
static const unsigned char DEMO_FILE_BODY[] = { 0x82, 0xB1, 0x82, 0xEA, 0x82, 0xCD, 0x20, 0x6F, 0x6D, 0x6E, 0x69, 0x6D, 0x73, 0x67, 0x20, 0x82, 0xCC, 0x83, 0x66, 0x83, 0x82, 0x83, 0x74, 0x83, 0x40, 0x83, 0x43, 0x83, 0x8B, 0x82, 0xC5, 0x82, 0xB7, 0x81, 0x42, 0x0D, 0x0A, 0x93, 0xFA, 0x96, 0x7B, 0x8C, 0xEA, 0x82, 0xCC, 0x83, 0x60, 0x83, 0x83, 0x83, 0x62, 0x83, 0x67, 0x82, 0xC6, 0x83, 0x74, 0x83, 0x40, 0x83, 0x43, 0x83, 0x8B, 0x93, 0x5D, 0x91, 0x97, 0x82, 0xCC, 0x83, 0x66, 0x83, 0x82, 0x82, 0xC5, 0x91, 0x97, 0x82, 0xE7, 0x82, 0xEA, 0x82, 0xDC, 0x82, 0xB5, 0x82, 0xBD, 0x81, 0x42, 0x0D, 0x0A, 0x57, 0x69, 0x6E, 0x64, 0x6F, 0x77, 0x73, 0x20, 0x82, 0xCC, 0x20, 0x46, 0x4C, 0x54, 0x4B, 0x20, 0x94, 0xC5, 0x82, 0xC6, 0x20, 0x58, 0x36, 0x38, 0x30, 0x30, 0x30, 0x20, 0x82, 0xCC, 0x20, 0x53, 0x58, 0x2D, 0x57, 0x69, 0x6E, 0x64, 0x6F, 0x77, 0x20, 0x94, 0xC5, 0x82, 0xAA, 0x81, 0x41, 0x93, 0xAF, 0x82, 0xB6, 0x20, 0x4C, 0x41, 0x4E, 0x20, 0x82, 0xC5, 0x98, 0x62, 0x82, 0xB5, 0x82, 0xC4, 0x82, 0xA2, 0x82, 0xDC, 0x82, 0xB7, 0x81, 0x42, 0x0D, 0x0A };

#define DEMO_FILE_NAME "demo-hello.txt"
#define DEMO_WAIT_SEC 20
#define DEMO_GREET_DELAY_SEC 2

enum {
  DEMO_WAIT_PEER = 0,
  DEMO_INIT_SEND1,   /* initiator: greet when the deadline hits */
  DEMO_INIT_WAIT2,   /* initiator: waiting for the introduction */
  DEMO_INIT_WAIT4,   /* initiator: waiting for line 4 */
  DEMO_INIT_WAIT6,   /* initiator: waiting for the receipt line */
  DEMO_RESP_WAIT1,   /* responder: waiting for the greeting */
  DEMO_RESP_WAIT3,   /* responder: waiting for line 3 */
  DEMO_RESP_WAIT_OFFER, /* responder: waiting for the file offer */
  DEMO_RESP_WAIT_GET, /* responder: deferred download queued,
                         waiting for on_download_complete */
  DEMO_RESP_WAIT7,   /* responder: waiting for the closing line */
  DEMO_DONE
};

static long now_sec(void) {
  return (long)time(NULL);
}

static void demo_notice(omni_demo *d, const char *msg) {
  if (d->real.on_notice) {
    d->real.on_notice(d->real.ud, msg);
  }
}

static void demo_fail(omni_demo *d, const char *what) {
  char buf[160];
  snprintf(buf, sizeof(buf), "[demo] %s; demo stopped", what);
  demo_notice(d, buf);
  d->state = DEMO_DONE;
}

/* Send one script line. Returns 0 on success. The line appears
   in the sending side's log through the core's send echo:
   omni_core_send_chat() fires the registered on_chat - the
   wrapper dw_chat - once on success. dw_chat forwards it to
   the frontend for display and then ignores it for the state
   machine, because every reaction is gated on the sender
   address being the demo peer's, and the echo carries our own
   address. (An earlier version of the driver synthesized this
   echo itself; that moved into the core with the self-
   reception rework, see docs/development.md.) */
static int demo_say(omni_demo *d, const char *text) {
  if (omni_core_send_chat(text) != 0) {
    demo_fail(d, "chat send failed");
    return -1;
  }
  return 0;
}

static int starts_with(const char *s, const char *prefix) {
  return strncmp(s, prefix, strlen(prefix)) == 0;
}

/* Parse a dotted IPv4 string into a host-order uint32 (0 on
   failure). Hand-rolled: sscanf() would drag the whole scanf
   machinery into the SX binary just for this. */
static uint32_t parse_ipv4(const char *s) {
  uint32_t parts[4];
  int i;
  if (!s) {
    return 0;
  }
  for (i = 0; i < 4; i++) {
    unsigned int v = 0;
    int digits = 0;
    while (*s >= '0' && *s <= '9') {
      v = v * 10u + (unsigned int)(*s - '0');
      s++;
      digits++;
    }
    if (digits == 0 || v > 255u) {
      return 0;
    }
    parts[i] = (uint32_t)v;
    if (i < 3) {
      if (*s != '.') {
        return 0;
      }
      s++;
    }
  }
  return (parts[0] << 24) | (parts[1] << 16) | (parts[2] << 8) |
         parts[3];
}

/* Pick the demo peer (the first peer-table entry that is not
   this machine itself: the core's own member-list entry is
   skipped via its is_self marker, and a multi-homed machine
   hears its own broadcasts on its other interfaces and
   registers itself, observed on the Windows PC with its
   Tailscale address) and decide the role: the smaller (IP,
   then nick) initiates. Returns 1 when a peer was chosen. */
static int demo_choose_peer(omni_demo *d) {
  const omni_peer_info *p = NULL;
  uint32_t my_ip, peer_ip;
  char buf[192];
  {
    int i, n = omni_core_peer_count();
    for (i = 0; i < n; i++) {
      const omni_peer_info *cand = omni_core_peer_at(i);
      uint32_t cand_ip;
      if (!cand) {
        continue;
      }
      if (cand->is_self) {
        continue; /* the core's own member-list entry: never
                     the demo peer (its address can be 0.0.0.0,
                     which the local-address test below cannot
                     recognise as ours) */
      }
      cand_ip = parse_ipv4(cand->ip);
      if (cand_ip != 0 && sock_is_local_ip(htonl(cand_ip))) {
        continue; /* myself on another interface */
      }
      p = cand;
      break;
    }
  }
  if (!p) {
    return 0;
  }
  snprintf(d->peer_ip, sizeof(d->peer_ip), "%s", p->ip);
  snprintf(d->peer_nick, sizeof(d->peer_nick), "%s", p->nick);

  peer_ip = parse_ipv4(d->peer_ip);
  my_ip = ntohl(sock_local_ip_toward(d->peer_ip));
  if (my_ip != 0 && peer_ip != 0 && my_ip != peer_ip) {
    d->is_initiator = (my_ip < peer_ip);
  } else {
    /* Address unknown or identical: fall back to the nick. */
    const char *mine = omni_core_my_nick();
    d->is_initiator = (strcmp(mine ? mine : "", d->peer_nick) < 0);
  }

  snprintf(buf, sizeof(buf), "[demo] demo mode: peer %s (%s); I am the %s",
           d->peer_nick, d->peer_ip,
           d->is_initiator ? "initiator" : "responder");
  demo_notice(d, buf);
  if (d->is_initiator) {
    d->state = DEMO_INIT_SEND1;
    d->deadline = now_sec() + DEMO_GREET_DELAY_SEC;
  } else {
    d->state = DEMO_RESP_WAIT1;
    d->deadline = now_sec() + DEMO_WAIT_SEC;
  }
  return 1;
}

/* Create demo-hello.txt in the working directory if absent. */
static int demo_ensure_file(void) {
  FILE *fp = fopen(DEMO_FILE_NAME, "rb");
  if (fp) {
    fclose(fp);
    return 0;
  }
  fp = fopen(DEMO_FILE_NAME, "wb");
  if (!fp) {
    return -1;
  }
  if (fwrite(DEMO_FILE_BODY, 1, sizeof(DEMO_FILE_BODY), fp) !=
      sizeof(DEMO_FILE_BODY)) {
    fclose(fp);
    return -1;
  }
  if (fclose(fp) != 0) {
    return -1;
  }
  return 0;
}

/* ---- wrapper callbacks: forward first, then react ---- */

static void dw_chat(void *ud, const char *from_ip, const char *nick,
                    const char *text) {
  omni_demo *d = (omni_demo *)ud;
  if (d->real.on_chat) {
    d->real.on_chat(d->real.ud, from_ip, nick, text);
  }
  if (d->state == DEMO_DONE) {
    return;
  }
  if (d->state == DEMO_WAIT_PEER) {
    /* A chat can arrive in the same poll batch as the first
       presence packet; choose the peer now so the line is not
       missed. */
    if (!demo_choose_peer(d)) {
      return;
    }
  }
  if (!from_ip || strcmp(from_ip, d->peer_ip) != 0) {
    return; /* not the demo peer */
  }
  switch (d->state) {
  case DEMO_INIT_WAIT2:
    /* Line 2 is the responder's introduction: it starts with
       the greeting but is not line 1 itself. */
    if (starts_with(text, d->greet) && strcmp(text, d->line1) != 0) {
      if (demo_say(d, d->line3) == 0) {
        d->state = DEMO_INIT_WAIT4;
        d->deadline = now_sec() + DEMO_WAIT_SEC;
      }
    }
    break;
  case DEMO_INIT_WAIT4:
    if (strcmp(text, d->line4) == 0) {
      if (demo_ensure_file() != 0) {
        demo_fail(d, "could not create " DEMO_FILE_NAME);
        break;
      }
      /* The announcement line is SENT before the offer packet:
         the pair only reads in order on the responder if the
         chat is already on the wire when the offer arrives
         (the responder's deferred download covers the rest -
         see dw_offer). send_offer itself returns at once on
         every platform now (on X68000 the offer is reverse-
         fetch and the serve happens later, from the poll
         loop, when the responder's OM2R arrives). */
      if (demo_say(d, d->line5) == 0) {
        if (omni_core_send_offer(DEMO_FILE_NAME, NULL) < 0) {
          demo_fail(d, "file offer failed");
          break;
        }
        d->state = DEMO_INIT_WAIT6;
        d->deadline = now_sec() + DEMO_WAIT_SEC;
      }
    }
    break;
  case DEMO_INIT_WAIT6:
    if (strcmp(text, d->line6) == 0) {
      if (demo_say(d, d->line7) == 0) {
        demo_notice(d, "[demo] demo complete");
        d->state = DEMO_DONE;
      }
    }
    break;
  case DEMO_RESP_WAIT1:
    if (strcmp(text, d->line1) == 0) {
      if (demo_say(d, d->line2) == 0) {
        d->state = DEMO_RESP_WAIT3;
        d->deadline = now_sec() + DEMO_WAIT_SEC;
      }
    }
    break;
  case DEMO_RESP_WAIT3:
    if (strcmp(text, d->line3) == 0) {
      if (demo_say(d, d->line4) == 0) {
        d->state = DEMO_RESP_WAIT_OFFER;
        d->deadline = now_sec() + DEMO_WAIT_SEC;
      }
    }
    break;
  case DEMO_RESP_WAIT7:
    if (strcmp(text, d->line7) == 0) {
      demo_notice(d, "[demo] demo complete");
      d->state = DEMO_DONE;
    }
    break;
  default:
    break;
  }
}

static void dw_offer(void *ud, const omni_offer_info *offer) {
  omni_demo *d = (omni_demo *)ud;
  if (d->real.on_offer) {
    d->real.on_offer(d->real.ud, offer);
  }
  if (d->state != DEMO_RESP_WAIT_OFFER || !offer) {
    return;
  }
  if (strcmp(offer->host_ip, d->peer_ip) != 0) {
    return; /* not the demo peer */
  }
  /* Queue the download with the core instead of running it
     inline. dw_offer runs inside omni_core_poll()'s receive
     drain; an inline (blocking) download here starves the
     drain, so the initiator's "I will send a file" line -
     sent just before the offer, but possibly still queued
     behind it in the socket - would only be displayed after
     the download, i.e. after the receipt line sent below.
     The deferred download starts only after the drain has
     delivered everything that arrived, and the receipt line
     is sent from dw_download_complete, so the display order
     holds by construction. Progress and result notices still
     reach the frontend through the other wrapper callbacks. */
  if (omni_core_get_deferred(offer->id) == 0) {
    d->pending_get_id = offer->id;
    d->state = DEMO_RESP_WAIT_GET;
    d->deadline = now_sec() + DEMO_WAIT_SEC;
  } else {
    demo_fail(d, "file download failed");
  }
}

/* Completion of the deferred download queued in dw_offer.
   Fired by the core from inside omni_core_poll(), after that
   poll's receive drain - the point of the deferral. Only now
   is the receipt line sent, so it can never be displayed
   before a chat line that preceded its offer. */
static void dw_download_complete(void *ud, uint32_t id, int result) {
  omni_demo *d = (omni_demo *)ud;
  if (d->real.on_download_complete) {
    d->real.on_download_complete(d->real.ud, id, result);
  }
  if (d->state != DEMO_RESP_WAIT_GET || id != d->pending_get_id) {
    return;
  }
  if (result == 0) {
    if (demo_say(d, d->line6) == 0) {
      d->state = DEMO_RESP_WAIT7;
      d->deadline = now_sec() + DEMO_WAIT_SEC;
    }
  } else {
    demo_fail(d, "file download failed");
  }
}

static void dw_notice(void *ud, const char *msg) {
  omni_demo *d = (omni_demo *)ud;
  if (d->real.on_notice) {
    d->real.on_notice(d->real.ud, msg);
  }
}

static void dw_progress(void *ud, uint64_t done, uint64_t total) {
  omni_demo *d = (omni_demo *)ud;
  if (d->real.on_download_progress) {
    d->real.on_download_progress(d->real.ud, done, total);
  }
}

static void dw_upload_progress(void *ud, uint64_t done, uint64_t total) {
  omni_demo *d = (omni_demo *)ud;
  if (d->real.on_upload_progress) {
    d->real.on_upload_progress(d->real.ud, done, total);
  }
}

static void dw_peers(void *ud) {
  omni_demo *d = (omni_demo *)ud;
  if (d->real.on_peers_changed) {
    d->real.on_peers_changed(d->real.ud);
  }
}

/* ---- public API ---- */

void omni_demo_init(omni_demo *d, const omni_callbacks *real,
                    const char *self_label) {
  char desu[32];
  memset(d, 0, sizeof(*d));
  d->real = *real;
  snprintf(d->label, sizeof(d->label), "%s",
           self_label ? self_label : "");

  text_wire_to_local((const char *)SJ_LINE1, d->line1, (int)sizeof(d->line1));
  text_wire_to_local((const char *)SJ_GREET, d->greet, (int)sizeof(d->greet));
  text_wire_to_local((const char *)SJ_LINE3, d->line3, (int)sizeof(d->line3));
  text_wire_to_local((const char *)SJ_LINE4, d->line4, (int)sizeof(d->line4));
  text_wire_to_local((const char *)SJ_LINE5, d->line5, (int)sizeof(d->line5));
  text_wire_to_local((const char *)SJ_LINE6, d->line6, (int)sizeof(d->line6));
  text_wire_to_local((const char *)SJ_LINE7, d->line7, (int)sizeof(d->line7));
  text_wire_to_local((const char *)SJ_DESU, desu, (int)sizeof(desu));
  /* Line 2: greeting + own label + "desu." */
  snprintf(d->line2, sizeof(d->line2), "%s%s%s", d->greet, d->label, desu);

  memset(&d->wrap, 0, sizeof(d->wrap));
  d->wrap.on_chat = dw_chat;
  d->wrap.on_offer = dw_offer;
  d->wrap.on_notice = dw_notice;
  d->wrap.on_download_progress = dw_progress;
  d->wrap.on_upload_progress = dw_upload_progress;
  d->wrap.on_peers_changed = dw_peers;
  d->wrap.on_download_complete = dw_download_complete;
  d->wrap.ud = d;

  d->state = DEMO_WAIT_PEER;
  /* No notice here: omni_demo_init() runs before the frontend
     has a window, and its notice callback may not be safe to
     call yet. The "demo mode on" note is emitted by the first
     omni_demo_tick() instead. */
}

const omni_callbacks *omni_demo_callbacks(const omni_demo *d) {
  return &d->wrap;
}

void omni_demo_tick(omni_demo *d) {
  long now;
  if (d->state == DEMO_DONE) {
    return;
  }
  if (!d->announced) {
    d->announced = 1;
    demo_notice(d, "[demo] demo mode on; waiting for a peer");
  }
  now = now_sec();
  if (d->state == DEMO_WAIT_PEER) {
    demo_choose_peer(d);
    return;
  }
  if (d->state == DEMO_INIT_SEND1) {
    if (now >= d->deadline) {
      if (demo_say(d, d->line1) == 0) {
        d->state = DEMO_INIT_WAIT2;
        d->deadline = now_sec() + DEMO_WAIT_SEC;
      }
    }
    return;
  }
  /* Every remaining state is a bounded wait. */
  if (now > d->deadline) {
    demo_fail(d, "timed out waiting for the peer");
  }
}
