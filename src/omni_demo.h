/*
  omni_demo.h
  Automatic demo mode for the GUI frontends.

  The driver wraps the frontend's core callbacks: the frontend
  registers the wrapper set with omni_core_init() instead of its
  own, and every event is forwarded to the frontend's real
  callbacks before the driver reacts to it. The frontend also
  calls omni_demo_tick() from its event pump (after
  omni_core_poll()); all script timing lives in the driver.

  Script (fixed, Japanese): when a peer appears, the side with
  the smaller (IP, then nick) becomes the INITIATOR and greets;
  the RESPONDER introduces itself, they exchange two more chat
  lines, the initiator offers a small text file, the responder
  downloads it automatically and confirms, and the initiator
  closes. Every waiting state times out after about 20 seconds
  and ends the demo quietly with a status-line note (delivered
  through the frontend's on_notice). After completion or a
  timeout the driver goes silent and the app behaves normally.

  Activation is the frontend's choice: the FLTK GUI passes
  --demo, the SX GUI checks for a file named DEMO. The console
  frontend does not use this driver.

  Encodings: like the core API, everything here is in the LOCAL
  encoding. self_label is the frontend's own name as it should
  appear in the self-introduction line (e.g. the FLTK GUI passes
  the label for "Windows edition", the SX GUI for "SX-Window
  edition"), already in local encoding.
*/

#ifndef OMNI_DEMO_H
#define OMNI_DEMO_H

#include "omni_core.h"

#ifdef __cplusplus
extern "C" {
#endif

#define OMNI_DEMO_LINE_MAX 256

typedef struct {
  omni_callbacks real; /* the frontend's own callbacks */
  omni_callbacks wrap; /* the wrapper set to register */
  int state;
  int announced; /* the "demo mode on" notice was emitted */
  long deadline; /* time_t seconds; meaning depends on state */
  char peer_ip[16];
  char peer_nick[OMNI_MAX_NICK * 2];
  int is_initiator;
  uint32_t pending_get_id; /* offer id of the deferred download
                              the responder is waiting on */
  char label[64]; /* local encoding */
  /* Script lines, converted to the local encoding at init. */
  char line1[OMNI_DEMO_LINE_MAX];
  char greet[64]; /* greeting prefix of line 2 */
  char line2[OMNI_DEMO_LINE_MAX];
  char line3[OMNI_DEMO_LINE_MAX];
  char line4[OMNI_DEMO_LINE_MAX];
  char line5[OMNI_DEMO_LINE_MAX];
  char line6[OMNI_DEMO_LINE_MAX];
  char line7[OMNI_DEMO_LINE_MAX];
} omni_demo;

/* Set up the driver around the frontend's real callbacks.
   Call before omni_core_init() and register the set returned by
   omni_demo_callbacks() instead of the real one. */
void omni_demo_init(omni_demo *d, const omni_callbacks *real,
                    const char *self_label);
const omni_callbacks *omni_demo_callbacks(const omni_demo *d);

/* Drive the script; call from the event pump right after
   omni_core_poll(). Cheap when idle or finished. */
void omni_demo_tick(omni_demo *d);

#ifdef __cplusplus
}
#endif

#endif /* OMNI_DEMO_H */
