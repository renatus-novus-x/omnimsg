/*
  gui_sx.c
  Omni Messenger (omnimsg) - SX-Window frontend.

  A native SX-Window task that drives the UI-independent core
  (omni_core.c). Based on the SX-Window kit skeleton (standard
  window) from the elf2x68k-sx environment; the chat log, member
  line, offer/status line and input line are drawn with the
  Graphics Manager and edited through key events.

  Layout (480x336 window; the draw point behaves like the top
  of the glyph box, the glyphs ink about 2..11 px below it):
    members frame  (6,14)-(474,69): 3 nick lines y=18/36/54,
                   one member per line, scrollable
    log frame      (6,74)-(474,271): 11 lines y=76 + i*18,
                   scrollable over the last 100 lines
    status line    y=WIN_V-56 (bottom-anchored; its glyph box
                   clears the input frame's top edge, and its
                   erase band WIN_V-64..WIN_V-40 stops above it)
    input frame    (6,WIN_V-38)-(474,WIN_V-12)
    input text     y=WIN_V-32 (inside the frame; WIN_V-19 put
                   it on the frame's bottom edge)
  The members and log boxes carry small up/down arrow marks
  just inside the right edge of their frames, shown only when
  the list can scroll that way; clicking one scrolls by one
  line. The box frames are window chrome: only the full draw
  paints them, and region redraws erase only the frame
  interiors, so the borders are never erased.

  Input conventions match the console: plain text + Enter sends
  a chat message; lines starting with '/' are commands
  (/send <path>, /get <id>, /files, /attach). OPT.1+Q quits.

  The "Attach..." button on the status line (or /attach) opens
  a file picker panel over the members/log area: drive row,
  10 entries per page (directories first, then files with
  sizes), single click enters a directory or selects a file,
  Send/Enter confirms, Cancel/ESC aborts. The design follows
  SFGetFile from the C MAGAZINE serial on SX-Window
  programming (original by Koichi Yamamoto, generalized
  by Tomooki Yoshino); the implementation here is original, no
  appendix code is used. The main loop keeps polling the core
  while the panel is open, so chat and presence do not stall.

  All text is Shift_JIS (the SX native encoding, which is also
  the omnimsg wire/local encoding on X68000), so no conversion
  layer is needed between the core and this frontend. Japanese
  literals are written as Shift_JIS hex escapes so this file
  stays plain ASCII.

  Build: see sx/build_sx.sh (uses the elf2x68k-sx sample build).
*/

#include <ctype.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <event.h>
#include <doslib.h>	/* struct FILBUF for TSFiles/TSNFiles */
#include <sxgraph.h>
#include <window.h>
#include <dialog.h>
#include <task.h>

#include "omni_core.h"
#include "omni_demo.h"

/* ---- window constants (from the kit skeleton, retargeted) ---- */
#define WINTITLE	((_LASCII) "\x0aomnimsg SX")
#define WIN_H		480
#define WIN_V		336
#define EVENTMASK	(EM_IDLE | EM_MSLDOWN | EM_UPDATE | EM_ACTIVATE | EM_SYSTEM1 | EM_SYSTEM2 | EM_KEYDOWN)

typedef struct ComVal {
	Window *windowPtr;
	BOOLEAN activeFlag;
	TsEvent event;
	int eventMask;
	int errorCode;
	BOOLEAN endFlag;
} ComVal;

BOOLEAN init(ComVal *);
BOOLEAN createWindow(ComVal *);
void msLDownEvent(ComVal *);
void keyDownEvent(ComVal *);
void updateEvent(ComVal *);
void drawGraph(ComVal *, int);
void activateEvent(ComVal *);
void systemEvent(ComVal *);
void showErrDialog(ComVal *);
void endProc(int, ComVal *);

char _sxkernelcomm[] __attribute__((section(".data.sxkernel"))) = SXKERNEL;

/* ---- chat state ---- */
#define LOG_VIEW 11	/* visible log lines */
#define LOG_HIST 100	/* retained log lines (scrollback) */
#define MEMBERS_VIEW 3	/* visible member lines */
#define LINE_MAX 128
static char log_hist[LOG_HIST][LINE_MAX];
static int log_total = 0;
static int log_offset = 0;	/* log lines hidden below the
				   view; 0 = follow the newest */
static int members_scroll = 0;	/* first visible peer index */
static char status_line[LINE_MAX];
static char inbuf[LINE_MAX];
static int inlen = 0;
static int net_online = 0;
static omni_demo demo_drv;
static int demo_on = 0;

/* Redraw regions. The direct-draw path (see main) repaints only
 * the regions whose content changed: a keystroke dirties only
 * the input region, a new log line only the log band, and so
 * on. Repainting the whole window on every change made the log
 * area flicker visibly while typing. */
#define DR_MEMBERS	1
#define DR_LOG		2
#define DR_STATUS	4
#define DR_INPUT	8
/* Picker subregions: the panel is repainted part by part so a
 * selection move touches only the two rows whose frame
 * changes, never the whole band (the full-band erase/redraw
 * flickered visibly, seen in the 2026-12-24 video). */
#define DR_PICK_HEAD	16	/* title + current path */
#define DR_PICK_DRIVE	32	/* drive row */
#define DR_PICK_LIST	64	/* whole entry list interior */
#define DR_PICK_ROWS	128	/* rows in pick_dirty_rows only */
#define DR_PICK_BTN	256	/* selected name + Send/Cancel */
#define DR_PICKER	(DR_PICK_HEAD | DR_PICK_DRIVE | DR_PICK_LIST | \
			 DR_PICK_ROWS | DR_PICK_BTN)
#define DR_ALL		(DR_MEMBERS | DR_LOG | DR_STATUS | DR_INPUT | DR_PICKER)
static int ui_dirty = 0;
static int ui_deferred = 0;	/* members/log bits held while the
				   picker owns their band */

static int pick_open;		/* defined with the picker state below */
static int pick_dirty_rows;	/* bitmask of visible rows to repaint */

static void invalidate_all(void)
{
	Rect rc;
	rc.d.left = 0; rc.d.top = 0; rc.d.right = WIN_H; rc.d.bottom = WIN_V;
	WMAddRect(&rc);
	ui_dirty = DR_ALL;
}

static void dirty_region(int region)
{
	Rect rc;
	/* While the picker is open it owns the members/log band:
	 * remember those changes instead of repainting anything;
	 * closing the panel repaints the band in full. */
	if (pick_open && (region & (DR_MEMBERS | DR_LOG))) {
		ui_deferred |= region & (DR_MEMBERS | DR_LOG);
		region &= ~(DR_MEMBERS | DR_LOG);
		if (!region)
			return;
	}
	rc.d.left = 0; rc.d.right = WIN_H;
	switch (region) {
	case DR_MEMBERS:    rc.d.top = 14;  rc.d.bottom = 69;  break;
	case DR_PICK_HEAD:  rc.d.top = 14;  rc.d.bottom = 48;  break;
	case DR_PICK_DRIVE: rc.d.top = 48;  rc.d.bottom = 70;  break;
	case DR_PICK_LIST:
	case DR_PICK_ROWS:  rc.d.top = 70;  rc.d.bottom = 234; break;
	case DR_PICK_BTN:   rc.d.top = 234; rc.d.bottom = 271; break;
	case DR_LOG:        rc.d.top = 74;  rc.d.bottom = 271; break;
	case DR_STATUS:     rc.d.top = WIN_V - 64; rc.d.bottom = WIN_V - 40; break;
	default:            rc.d.top = WIN_V - 40; rc.d.bottom = WIN_V;      break;
	}
	WMAddRect(&rc);
	ui_dirty |= region;
}

static void append_log(const char *line)
{
	if (log_total >= LOG_HIST) {
		/* drop the oldest line; drawGraph clamps the view
		 * back into range */
		memmove(&log_hist[0][0], &log_hist[1][0],
			(size_t)(LOG_HIST - 1) * LINE_MAX);
		log_total = LOG_HIST - 1;
	}
	strncpy(log_hist[log_total], line, LINE_MAX - 1);
	log_hist[log_total][LINE_MAX - 1] = '\0';
	log_total++;
	if (log_offset > 0) {
		/* scrolled back: keep the same lines in view, the
		 * new line lands below it */
		int maxoff = log_total > LOG_VIEW ? log_total - LOG_VIEW : 0;
		if (log_offset < maxoff)
			log_offset++;
	}
	dirty_region(DR_LOG);
}

static void set_status(const char *s)
{
	strncpy(status_line, s, LINE_MAX - 1);
	status_line[LINE_MAX - 1] = '\0';
	dirty_region(DR_STATUS);
}

/* ---- file picker panel ----
 * In-window panel over the members/log area (see the header
 * comment for the design reference). Enumeration uses the SX
 * TSFiles/TSNFiles calls in two passes (directories, then
 * files), filtering on the returned attribute byte so the
 * result does not depend on the search-attribute semantics.
 * The drive row comes from a DOS GETDPB scan. Paths are kept
 * with a trailing backslash, e.g. "C:\\OMNI\\"; component
 * stripping is Shift_JIS aware (0x5C can be a trail byte). */
#define PICK_VIEW	10	/* rows per page */
#define PICK_MAX	1024	/* entries per directory, as SFGetFile */
#define PICK_PATH_MAX	80
/* panel geometry (window-local pixels; the panel covers the
 * members/log area, frame (6,14)-(474,271)) */
#define PICK_DRIVE_Y	48	/* drive row frame top, height 18 */
#define PICK_LIST_TOP	70	/* list frame top */
#define PICK_ROW_H	16	/* list row pitch */
#define PICK_BTN_Y	238	/* Send/Cancel frame top, height 24 */
#define ATTACH_X	394	/* "Attach..." button on the status line */
struct pick_entry {
	char name[24];		/* FILBUF.name is 23 bytes */
	unsigned int size;
	unsigned char is_dir;
};
static struct pick_entry pick_entries[PICK_MAX];
static int pick_count = 0;
static int pick_sel = -1;	/* selected entry index, -1 = none */
static int pick_scroll = 0;	/* first visible entry index */
static char pick_path[PICK_PATH_MAX]; /* current dir, trailing '\\' */
static int pick_path_init = 0;	/* pick_path holds a remembered dir */
static char pick_drives[27];	/* drive letters, NUL-terminated */
static int pick_full = 0;	/* next draw paints chrome + all parts */

static void picker_scan(void)
{
	char pattern[PICK_PATH_MAX + 4];
	struct FILBUF fb;
	int pass;

	pick_count = 0;
	pick_sel = -1;
	pick_scroll = 0;
	if (strlen(pick_path) > 3 && pick_count < PICK_MAX) {
		/* not at a drive root: parent entry first */
		strcpy(pick_entries[pick_count].name, "..");
		pick_entries[pick_count].size = 0;
		pick_entries[pick_count].is_dir = 1;
		pick_count++;
	}
	snprintf(pattern, sizeof(pattern), "%s*.*", pick_path);
	for (pass = 0; pass < 2; pass++) {
		int attr = pass == 0 ? 0x10 : 0x20;
		int rc = TSFiles(&fb, pattern, attr);
		while (rc >= 0 && pick_count < PICK_MAX) {
			int is_dir = (fb.atr & 0x10) != 0;
			if (strcmp(fb.name, ".") != 0 &&
			    strcmp(fb.name, "..") != 0 &&
			    !(fb.atr & 0x08) &&	/* volume label */
			    is_dir == (pass == 0)) {
				struct pick_entry *e =
					&pick_entries[pick_count++];
				strncpy(e->name, fb.name, sizeof(e->name) - 1);
				e->name[sizeof(e->name) - 1] = '\0';
				e->size = fb.filelen;
				e->is_dir = (unsigned char) is_dir;
			}
			rc = TSNFiles(&fb, pattern, attr);
		}
	}
	if (pick_count > 0)
		pick_sel = 0;
	dirty_region(DR_PICK_HEAD);
	dirty_region(DR_PICK_LIST);
	dirty_region(DR_PICK_BTN);
}

/* Set pick_path to a drive's current directory (drive 1 = A:).
 * DOS keeps a current directory per drive, which gives the
 * drive row its memory without extra state. */
static void picker_set_drive(int drive)
{
	char buf[68];
	char *p = pick_path;

	*p++ = (char) ('A' + drive - 1);
	*p++ = ':';
	*p = '\0';
	if (_dos_curdir(drive, buf) >= 0 && buf[0]) {
		if (buf[0] != '\\')
			strcat(pick_path, "\\");
		strncat(pick_path, buf,
			sizeof(pick_path) - strlen(pick_path) - 2);
	}
	if (pick_path[strlen(pick_path) - 1] != '\\')
		strcat(pick_path, "\\");
}

static void picker_open_panel(void)
{
	int d, n = 0;
	struct dos_dpbptr dpb;

	if (!net_online) {
		set_status("[error] offline");
		return;
	}
	for (d = 1; d <= 26; d++) {
		if (_dos_getdpb(d, &dpb) >= 0)
			pick_drives[n++] = (char) ('A' + d - 1);
	}
	pick_drives[n] = '\0';
	if (!pick_path_init) {
		picker_set_drive(_dos_curdrv() + 1);
		pick_path_init = 1;
	}
	pick_open = 1;
	pick_full = 1;
	dirty_region(DR_PICK_DRIVE);
	picker_scan();
}

static void picker_close(void)
{
	pick_open = 0;
	pick_full = 0;
	pick_dirty_rows = 0;
	ui_deferred = 0;
	invalidate_all();	/* repaint members/log over the panel */
}

/* Move to the parent directory; no-op at a drive root. */
static void picker_parent(void)
{
	size_t len = strlen(pick_path);
	size_t i, last = 0;

	if (len <= 3)
		return;
	/* scan without the trailing separator, Shift_JIS aware */
	for (i = 2; i + 1 < len; i++) {
		unsigned char c = (unsigned char) pick_path[i];
		if ((c >= 0x81 && c <= 0x9f) || c >= 0xe0) {
			i++;	/* skip the trail byte */
			continue;
		}
		if (c == '\\')
			last = i;
	}
	pick_path[last + 1] = '\0';
	picker_scan();
}

static void picker_enter(const char *name)
{
	if (strcmp(name, "..") == 0) {
		picker_parent();
		return;
	}
	if (strlen(pick_path) + strlen(name) + 2 >= sizeof(pick_path))
		return;
	strcat(pick_path, name);
	strcat(pick_path, "\\");
	picker_scan();
}

static void picker_confirm(void)
{
	char full[PICK_PATH_MAX + 24];
	char line[LINE_MAX];
	struct pick_entry *e;

	if (pick_sel < 0 || pick_sel >= pick_count)
		return;
	e = &pick_entries[pick_sel];
	if (e->is_dir) {
		picker_enter(e->name);
		return;
	}
	snprintf(full, sizeof(full), "%s%s", pick_path, e->name);
	snprintf(line, sizeof(line), "offered: %s", e->name);
	picker_close();
	if (omni_core_send_offer(full, NULL) < 0) {
		set_status("[error] offer failed");
	} else {
		set_status(line);
		append_log(line);
	}
}

static void picker_move(int delta)
{
	int maxscroll;
	int old_sel = pick_sel;
	int old_scroll = pick_scroll;

	if (pick_count == 0)
		return;
	pick_sel += delta;
	if (pick_sel < 0)
		pick_sel = 0;
	if (pick_sel >= pick_count)
		pick_sel = pick_count - 1;
	if (pick_sel < pick_scroll)
		pick_scroll = pick_sel;
	if (pick_sel >= pick_scroll + PICK_VIEW)
		pick_scroll = pick_sel - PICK_VIEW + 1;
	maxscroll = pick_count > PICK_VIEW ? pick_count - PICK_VIEW : 0;
	if (pick_scroll > maxscroll)
		pick_scroll = maxscroll;
	if (pick_sel == old_sel && pick_scroll == old_scroll)
		return;		/* clamped at an end: nothing to repaint */
	if (pick_scroll != old_scroll) {
		dirty_region(DR_PICK_LIST);
	} else {
		/* only the rows whose selection frame changes */
		pick_dirty_rows |= 1 << (old_sel - pick_scroll);
		pick_dirty_rows |= 1 << (pick_sel - pick_scroll);
		dirty_region(DR_PICK_ROWS);
	}
	dirty_region(DR_PICK_BTN);	/* selected name line */
}

/* ---- core callbacks ---- */

static void cb_chat(void *ud, const char *from_ip, const char *nick, const char *text)
{
	char line[LINE_MAX];
	(void)ud; (void)from_ip;
	if (nick) {
		strncpy(line, nick, 24);
		line[24] = '\0';
		strcat(line, ": ");
		strncat(line, text, LINE_MAX - strlen(line) - 1);
	} else {
		strncpy(line, text, LINE_MAX - 1);
		line[LINE_MAX - 1] = '\0';
	}
	append_log(line);
}

static void cb_offer(void *ud, const omni_offer_info *o)
{
	char line[LINE_MAX];
	(void)ud;
	/* "file offer: <name> (<size> bytes) id=<id> - /get <id>" */
	snprintf(line, sizeof(line), "file offer: %s (%llu bytes) id=%u",
	         o->name, (unsigned long long)o->size, (unsigned)o->id);
	append_log(line);
	snprintf(line, sizeof(line), "offer: %s id=%u", o->name, (unsigned)o->id);
	set_status(line);
}

static void cb_notice(void *ud, const char *msg)
{
	(void)ud;
	set_status(msg);
	if (strncmp(msg, "[error]", 7) == 0 || strncmp(msg, "[warn]", 6) == 0)
		append_log(msg);
}

/* Transfer progress on the status line. On X68000 the
   transfer runs inside the core call, so this only marks
   the status region dirty; the percentage becomes visible
   at the next repaint (the transfer itself is the wait).
   Kept anyway so the final state and any future
   non-blocking path show progress in the same place. */
static void cb_progress(void *ud, uint64_t done, uint64_t total)
{
	char line[LINE_MAX];
	(void)ud;
	snprintf(line, sizeof(line), "receiving: %u%%",
	         total ? (unsigned)(done * 100 / total) : 100u);
	set_status(line);
}

static void cb_upload_progress(void *ud, uint64_t done, uint64_t total)
{
	char line[LINE_MAX];
	(void)ud;
	snprintf(line, sizeof(line), "sending: %u%%",
	         total ? (unsigned)(done * 100 / total) : 100u);
	set_status(line);
}

static void cb_peers(void *ud)
{
	int n, maxscroll;
	(void)ud;
	/* the members box reads the peer table directly when it
	 * draws; here only the scroll offset is clamped to the
	 * (possibly shrunk) peer count */
	n = omni_core_peer_count();
	maxscroll = n > MEMBERS_VIEW ? n - MEMBERS_VIEW : 0;
	if (members_scroll > maxscroll)
		members_scroll = maxscroll;
	dirty_region(DR_MEMBERS);
}

/* ---- user commands (console-compatible) ---- */

static void handle_line(char *line)
{
	if (strcmp(line, "/attach") == 0) {
		picker_open_panel();
		return;
	}
	if (!net_online) {
		if (line[0])
			append_log(line);
		return;
	}
	if (strncmp(line, "/send ", 6) == 0) {
		const char *path = line + 6;
		while (*path == ' ') path++;
		if (*path && omni_core_send_offer(path, NULL) < 0)
			set_status("[error] offer failed");
		return;
	}
	if (strncmp(line, "/get ", 5) == 0) {
		uint32_t id = (uint32_t)strtoul(line + 5, NULL, 10);
		(void)omni_core_get(id);
		return;
	}
	if (strcmp(line, "/files") == 0) {
		int i, n = omni_core_offer_count();
		if (n == 0) {
			append_log("(no offers)");
		}
		for (i = 0; i < n; i++) {
			const omni_offer_info *o = omni_core_offer_at(i);
			char l[LINE_MAX];
			if (!o) continue;
			snprintf(l, sizeof(l), "id=%u %s %s (%llu bytes)",
			         (unsigned)o->id, o->nick, o->name,
			         (unsigned long long)o->size);
			append_log(l);
		}
		return;
	}
	if (line[0]) {
		/* No local echo here: the core fires on_chat once for
		   a successful send, which is what lands the line in
		   the log. */
		if (omni_core_send_chat(line) != 0) {
			set_status("[error] send failed");
		}
	}
}

/* ---- main ---- */

int main(void)
{
	ComVal cv;

	if (!init(&cv)) {
		showErrDialog(&cv);
		cv.endFlag = TRUE;
	}
	{
		int key_burst = 0;	/* consecutive key events handled
					   without an idle gap */
	while (!cv.endFlag) {
		cv.errorCode = 0;
		if (net_online) {
			omni_core_poll();
			if (demo_on)
				omni_demo_tick(&demo_drv);
		}
		/* E_UPDATE can be starved when idle events keep the queue
		 * busy, and WMUpdate() needs a genuine update event, so
		 * repaint directly when a callback changed the UI (the
		 * kit's alarm sample draws from its idle handler the
		 * same way). drawGraph() sets the graph itself. */
		if (ui_dirty) {
			int regions = ui_dirty;
			/* Coalesce a burst of picker keys (scripted
			 * or held cursor keys): while key events
			 * keep arriving without an idle gap, hold
			 * the picker repaint so the burst draws
			 * once, at the final selection. The cap
			 * keeps feedback flowing on a long hold.
			 * Other regions always draw at once. */
			if (pick_open && key_burst > 0 && key_burst < 16)
				regions &= ~DR_PICKER;
			ui_dirty &= ~regions;
			if (regions && cv.windowPtr)
				drawGraph(&cv, regions);
		}
		TSEventAvail(cv.eventMask, &cv.event);
		if (cv.event.ts.what == E_KEYDOWN)
			key_burst++;
		else
			key_burst = 0;
		switch (cv.event.ts.what) {
		case E_MSLDOWN:
			msLDownEvent(&cv);
			break;
		case E_KEYDOWN:
			keyDownEvent(&cv);
			break;
		case E_UPDATE:
			updateEvent(&cv);
			break;
		case E_ACTIVATE:
			activateEvent(&cv);
			break;
		case E_SYSTEM1:
		case E_SYSTEM2:
			systemEvent(&cv);
			break;
		}
		if (cv.errorCode != 0)
			showErrDialog(&cv);
	}
	}
	if (net_online)
		omni_core_shutdown();
	endProc(((cv.errorCode == 0) ? EXIT_SUCCESS : EXIT_FAILURE), &cv);

	return 0;
}

BOOLEAN init(ComVal *pcv)
{
	omni_config cfg;
	omni_callbacks cb;

	pcv->windowPtr = NULL;
	pcv->activeFlag = FALSE;
	pcv->eventMask = EVENTMASK;
	pcv->errorCode = 0;
	pcv->endFlag = FALSE;

	TSSetAbort(endProc, (long) pcv);

	if (LOWWORD(SXVer()) < SXVER2) {
		pcv->errorCode = 1;
		return FALSE;
	}

	/* Start the network core first; the UI still opens when the
	   network driver is absent, in offline mode. */
	memset(&cfg, 0, sizeof(cfg));
	cfg.nick = NULL; /* core default: "SX-Window(<local IP>)" */
	memset(&cb, 0, sizeof(cb));
	cb.on_chat = cb_chat;
	cb.on_offer = cb_offer;
	cb.on_notice = cb_notice;
	cb.on_download_progress = cb_progress;
	cb.on_upload_progress = cb_upload_progress;
	cb.on_peers_changed = cb_peers;
	cb.ud = NULL;

	/* Demo mode is on when a file named DEMO exists in the
	   current directory (SX apps launched from the desktop get
	   no arguments). The label is "SX-Window" plus the Shift_JIS
	   character for "edition". */
	{
		FILE *df = fopen("DEMO", "rb");
		if (df) {
			static const char label[] = {
				'S', 'X', '-', 'W', 'i', 'n', 'd', 'o', 'w',
				(char)0x94, (char)0xC5, '\0'
			};
			fclose(df);
			omni_demo_init(&demo_drv, &cb, label);
			demo_on = 1;
		}
	}

	net_online = (omni_core_init(&cfg,
	                             demo_on ? omni_demo_callbacks(&demo_drv)
	                                     : &cb) == 0);
	if (net_online) {
		set_status("online - type a message, Enter to send");
	} else {
		set_status("OFFLINE - network core failed to start");
		append_log("omnimsg SX (offline mode)");
	}

	if (!createWindow(pcv)) {
		pcv->errorCode = 2;
		return FALSE;
	}

	GMSetGraph(&pcv->windowPtr->graph);
	GMForeColor(G_BLACK);
	GMBackColor(G_LGRAY);

	WMShow(pcv->windowPtr);
	invalidate_all(); /* first paint covers every region */
	return TRUE;
}

BOOLEAN createWindow(ComVal *pcv)
{
	int paramFlags;
	Rect rc;
	Task task;

	static Rect winSize = { 0, 0, WIN_H, WIN_V };

	TSGetTdb(&task, TS_OWN);
	paramFlags = TSTakeParam(
		task.command,
		&rc,
		NULL,
		0,
		NULL,
		NULL);
	if (!(paramFlags & 1)) {
		rc = winSize;
		GMSlideRect(&rc, TSGetWindowPos());
	}

	pcv->windowPtr = WMOpen(
		NULL,
		&rc,
		WINTITLE,
		FALSE,
		WI_STD2 << 4,
		W_FRONT,
		TRUE,
		TSGetID());
	if (pcv->windowPtr == NULL)
		return FALSE;

	return TRUE;
}

void msLDownEvent(ComVal *pcv)
{
	int partCode;
	Window *wTemp;

	if (pcv->event.ev.whom.win == pcv->windowPtr) {
		if (!pcv->activeFlag && !(pcv->event.ev.how & KS_OPT1)) {
			WMSelect(pcv->windowPtr);
			partCode = WMFind(pcv->event.ev.where.x_y, &wTemp);
			if (partCode != W_INDRAG || !EMLStill())
				return;
		}
		/* scroll arrows of the members / log boxes: the click
		 * point arrives in global coordinates, convert it to
		 * window-local and hit-test the arrow zones (the
		 * right strip inside each frame, split at its middle) */
		{
			Point lp;
			int n, maxscroll, maxoff;
			GMSetGraph(&pcv->windowPtr->graph);
			lp.x_y = GMGlobalToLocal(pcv->event.ev.where.x_y);
			/* "Attach..." button on the status line */
			if (!pick_open &&
			    lp.p.x >= ATTACH_X && lp.p.x < WIN_H - 6 &&
			    lp.p.y >= WIN_V - 62 && lp.p.y < WIN_V - 42) {
				picker_open_panel();
				return;
			}
			if (pick_open) {
				int i;
				/* drive row */
				if (lp.p.y >= PICK_DRIVE_Y &&
				    lp.p.y < PICK_DRIVE_Y + 18) {
					for (i = 0; pick_drives[i]; i++) {
						int x = 10 + i * 32;
						if (lp.p.x >= x &&
						    lp.p.x < x + 28) {
							picker_set_drive(
								pick_drives[i]
								- 'A' + 1);
							dirty_region(
							    DR_PICK_DRIVE);
							picker_scan();
							return;
						}
					}
					return;
				}
				/* list rows and scroll arrows */
				if (lp.p.y >= PICK_LIST_TOP &&
				    lp.p.y < PICK_LIST_TOP + 2 +
					      PICK_VIEW * PICK_ROW_H) {
					if (lp.p.x >= 442 &&
					    lp.p.x < WIN_H - 6) {
						int maxsc = pick_count >
							PICK_VIEW ?
							pick_count - PICK_VIEW
							: 0;
						{
							int old = pick_scroll;
							if (lp.p.y <
							    PICK_LIST_TOP + 81) {
								if (pick_scroll > 0)
									pick_scroll--;
							} else if (pick_scroll <
								   maxsc) {
								pick_scroll++;
							}
							if (pick_scroll != old)
								dirty_region(
								    DR_PICK_LIST);
						}
						return;
					}
					i = pick_scroll +
					    (lp.p.y - PICK_LIST_TOP - 2) /
					    PICK_ROW_H;
					if (i >= 0 && i < pick_count) {
						if (pick_entries[i].is_dir) {
							picker_enter(
								pick_entries[i]
								.name);
						} else if (i != pick_sel) {
							if (pick_sel >=
							    pick_scroll &&
							    pick_sel <
							    pick_scroll +
							    PICK_VIEW)
								pick_dirty_rows |=
								    1 << (pick_sel -
									  pick_scroll);
							pick_sel = i;
							pick_dirty_rows |=
							    1 << (i - pick_scroll);
							dirty_region(DR_PICK_ROWS);
							dirty_region(DR_PICK_BTN);
						}
					}
					return;
				}
				/* Send / Cancel buttons */
				if (lp.p.y >= PICK_BTN_Y &&
				    lp.p.y < PICK_BTN_Y + 24) {
					if (lp.p.x >= 356 && lp.p.x < 414) {
						picker_confirm();
						return;
					}
					if (lp.p.x >= 420 && lp.p.x < WIN_H - 6) {
						picker_close();
						return;
					}
					return;
				}
				if (lp.p.y >= 14 && lp.p.y < 271)
					return;	/* panel: swallow clicks */
			}
			if (lp.p.x >= 442 && lp.p.x < WIN_H - 6) {
				if (lp.p.y >= 14 && lp.p.y < 42) {
					if (members_scroll > 0) {
						members_scroll--;
						dirty_region(DR_MEMBERS);
					}
					return;
				}
				if (lp.p.y >= 42 && lp.p.y < 69) {
					n = omni_core_peer_count();
					maxscroll = n > MEMBERS_VIEW ?
						n - MEMBERS_VIEW : 0;
					if (members_scroll < maxscroll) {
						members_scroll++;
						dirty_region(DR_MEMBERS);
					}
					return;
				}
				if (lp.p.y >= 74 && lp.p.y < 172) {
					maxoff = log_total > LOG_VIEW ?
						log_total - LOG_VIEW : 0;
					if (log_offset < maxoff) {
						log_offset++;
						dirty_region(DR_LOG);
					}
					return;
				}
				if (lp.p.y >= 172 && lp.p.y < 271) {
					if (log_offset > 0) {
						log_offset--;
						dirty_region(DR_LOG);
					}
					return;
				}
			}
		}
		partCode = SXCallWindM(pcv->windowPtr, &pcv->event);
		if (partCode == W_INCLOSE)
			pcv->endFlag = TRUE;
	}
}

void keyDownEvent(ComVal *pcv)
{
	int code;

	if (pcv->event.ev.how & KS_OPT1) {
		if (toupper((int) pcv->event.ev.whom.key.ascii) == 'Q')
			pcv->endFlag = TRUE;
		return;
	}
	code = pcv->event.ev.whom.key.ascii & 0xffff;
	if (pick_open) {
		/* Panel keys; typing does not reach the input line
		 * while the panel is open. Cursor keys must be
		 * told apart by scan code: in SX events cursor-down
		 * carries ascii 0x1b, the same as ESC (seen live on
		 * pix68k 2026-12-24: down = code 0x3e/ascii 0x1b).
		 * Scan codes: ESC 0x01, up 0x3c, down 0x3e. */
		int scan = pcv->event.ev.whom.key.code & 0xff;
		if (scan == 0x01)		/* ESC: cancel */
			picker_close();
		else if (scan == 0x3c)
			picker_move(-1);
		else if (scan == 0x3e)
			picker_move(1);
		else if (code == 0x0d)		/* Return: confirm/enter */
			picker_confirm();
		else if (code == 0x08)		/* BS: parent directory */
			picker_parent();
		return;
	}
	if (code == 0x0d) { /* Return: send / run command */
		if (inlen > 0) {
			inbuf[inlen] = '\0';
			handle_line(inbuf);
			inlen = 0;
			inbuf[0] = '\0';
			dirty_region(DR_INPUT);
		}
	} else if (code == 0x08) { /* BS: delete one character */
		if (inlen > 0) {
			inlen--;
			if (inlen > 0 &&
			    (unsigned char)inbuf[inlen - 1] >= 0x81 &&
			    ((unsigned char)inbuf[inlen - 1] <= 0x9f ||
			     (unsigned char)inbuf[inlen - 1] >= 0xe0))
				inlen--; /* lead byte of a 2-byte character */
			inbuf[inlen] = '\0';
			dirty_region(DR_INPUT);
		}
	} else if (code >= 0x20 && code != 0x7f) {
		if (code > 0xff) { /* kanji (SJIS 2 bytes) */
			if (inlen < LINE_MAX - 3) {
				inbuf[inlen++] = (char) (code >> 8);
				inbuf[inlen++] = (char) (code & 0xff);
				inbuf[inlen] = '\0';
				dirty_region(DR_INPUT);
			}
		} else {
			if (inlen < LINE_MAX - 2) {
				inbuf[inlen++] = (char) code;
				inbuf[inlen] = '\0';
				dirty_region(DR_INPUT);
			}
		}
	}
}

void updateEvent(ComVal *pcv)
{
	if (pcv->event.ev.whom.win == pcv->windowPtr) {
		WMUpdate(pcv->windowPtr);
		drawGraph(pcv, DR_ALL);
		WMUpdtOver(pcv->windowPtr);
	}
}

/* Draw a string clipped to maxw display units (single-byte
 * character = 1, double-byte = 2), so a long line cannot
 * overdraw the box frames or the scroll arrows. */
static void draw_str_clipped(const char *s, int maxw)
{
	char buf[LINE_MAX];
	const char *p;
	int w = 0, o = 0, total = 0, limit;

	/* Measure first: when the string does not fit, reserve
	   three cells for an ellipsis so truncation is visible
	   instead of the text running into the next widget
	   (the status line's "Attach..." button). */
	for (p = s; p[0]; ) {
		unsigned char c = (unsigned char) p[0];
		int dbl = (c >= 0x81 && c <= 0x9f) || c >= 0xe0;
		total += dbl ? 2 : 1;
		p += dbl && p[1] ? 2 : 1;
	}
	limit = (total > maxw) ? maxw - 3 : maxw;

	while (s[0] && o < LINE_MAX - 4) {
		unsigned char c = (unsigned char) s[0];
		int dbl = (c >= 0x81 && c <= 0x9f) || c >= 0xe0;
		int cw = dbl ? 2 : 1;
		if (w + cw > limit)
			break;
		buf[o++] = s[0];
		if (dbl && s[1])
			buf[o++] = s[1];
		s += dbl ? 2 : 1;
		w += cw;
	}
	if (total > maxw) {
		buf[o++] = '.';
		buf[o++] = '.';
		buf[o++] = '.';
	}
	buf[o] = '\0';
	GMDrawStrZ(buf);
}

/* Draw a small filled triangle (11 px wide, 10 px tall) with
 * its bounding-box top-left at (x, y); down != 0 points down.
 * The marks are drawn with stacked fill rects, not printed:
 * the SX font's glyphs for the Shift_JIS triangle codes
 * turned out to be plain squares (seen live 2026-11-29). */
static void draw_arrow(int x, int y, int down)
{
	int i;
	Rect rc;

	GMForeColor(G_BLACK);
	for (i = 0; i < 5; i++) {
		int inset = down ? i : 4 - i;
		rc.d.left = (short) (x + inset);
		rc.d.right = (short) (x + 11 - inset);
		rc.d.top = (short) (y + i * 2);
		rc.d.bottom = (short) (rc.d.top + 2);
		GMFillRect(&rc);
	}
}

/* Draw the file picker panel over the members/log area.
 * The panel frames are chrome, painted once when the panel
 * opens (pick_full, or a full update event); each subregion
 * repaint erases only its own interior, like the members/log
 * boxes. A selection move repaints just the two affected
 * rows. Closing the panel repaints everything
 * (invalidate_all), so no panel pixels remain. */
static void draw_pick_head(void)
{
	Point pt;
	Rect rc;

	rc.d.left = 7; rc.d.right = WIN_H - 7;
	rc.d.top = 15; rc.d.bottom = PICK_DRIVE_Y - 1;
	GMForeColor(G_LGRAY);
	GMFillRect(&rc);
	GMForeColor(G_BLACK);
	pt.p.x = 10; pt.p.y = 18;
	GMMove(pt.x_y);
	GMDrawStrZ("Select file to send");
	pt.p.x = 10; pt.p.y = 36;
	GMMove(pt.x_y);
	draw_str_clipped(pick_path, 66);
}

static void draw_pick_drive(void)
{
	int i;
	Point pt;
	Rect rc;
	char buf[LINE_MAX];

	rc.d.left = 7; rc.d.right = WIN_H - 7;
	rc.d.top = PICK_DRIVE_Y;
	rc.d.bottom = PICK_LIST_TOP - 1;
	GMForeColor(G_LGRAY);
	GMFillRect(&rc);
	for (i = 0; pick_drives[i]; i++) {
		int x = 10 + i * 32;
		int cur = pick_path[0] == pick_drives[i];
		rc.d.left = (short) x; rc.d.right = (short) (x + 28);
		rc.d.top = PICK_DRIVE_Y;
		rc.d.bottom = PICK_DRIVE_Y + 18;
		GMForeColor(G_BLACK);
		GMFrameRect(&rc);
		snprintf(buf, sizeof(buf), "%c:", pick_drives[i]);
		pt.p.x = (short) (x + 7);
		pt.p.y = PICK_DRIVE_Y + 4;
		GMMove(pt.x_y);
		GMDrawStrZ(buf);
		if (cur) {
			/* current drive: double frame (inverted
			 * text does not render in this graph
			 * setup, seen live 2026-12-24) */
			rc.d.left += 2; rc.d.right -= 2;
			rc.d.top += 2; rc.d.bottom -= 2;
			GMFrameRect(&rc);
		}
	}
}

/* One visible list row (0..PICK_VIEW-1); erases the row band
 * inside the list frame, then draws name, size and the
 * selection frame when this row is selected. */
static void draw_pick_row(int row)
{
	Point pt;
	Rect rc;
	char buf[LINE_MAX];
	int idx = pick_scroll + row;
	int y = PICK_LIST_TOP + 2 + row * PICK_ROW_H;
	struct pick_entry *e;

	rc.d.left = 7; rc.d.right = 441;
	rc.d.top = (short) y;
	rc.d.bottom = (short) (y + PICK_ROW_H);
	GMForeColor(G_LGRAY);
	GMFillRect(&rc);
	if (row == PICK_VIEW - 1) {
		/* the row erase reached the list frame's bottom
		 * border; restore the frame (four lines, cheap) */
		rc.d.left = 6; rc.d.right = WIN_H - 6;
		rc.d.top = PICK_LIST_TOP;
		rc.d.bottom = PICK_LIST_TOP + 2 + PICK_VIEW * PICK_ROW_H;
		GMForeColor(G_BLACK);
		GMFrameRect(&rc);
	}
	if (idx < 0 || idx >= pick_count)
		return;
	e = &pick_entries[idx];
	GMForeColor(G_BLACK);
	if (e->is_dir)
		snprintf(buf, sizeof(buf), "[%s]", e->name);
	else
		snprintf(buf, sizeof(buf), "%s", e->name);
	pt.p.x = 10; pt.p.y = (short) (y + 2);
	GMMove(pt.x_y);
	draw_str_clipped(buf, 48);
	if (!e->is_dir) {
		snprintf(buf, sizeof(buf), "%u", e->size);
		pt.p.x = (short) (434 - 7 * (int) strlen(buf));
		pt.p.y = (short) (y + 2);
		GMMove(pt.x_y);
		GMDrawStrZ(buf);
	}
	if (idx == pick_sel) {
		/* selection frame (see the drive row note on
		 * inverted text) */
		rc.d.left = 7; rc.d.right = 441;
		rc.d.top = (short) y;
		rc.d.bottom = (short) (y + PICK_ROW_H);
		GMFrameRect(&rc);
	}
}

static void draw_pick_list(void)
{
	int i;
	Point pt;
	Rect rc;

	/* list interior, including the scroll-arrow strip */
	rc.d.left = 7; rc.d.right = WIN_H - 7;
	rc.d.top = PICK_LIST_TOP + 1;
	rc.d.bottom = PICK_LIST_TOP + 1 + PICK_VIEW * PICK_ROW_H;
	GMForeColor(G_LGRAY);
	GMFillRect(&rc);
	GMForeColor(G_BLACK);
	if (pick_count == 0) {
		pt.p.x = 10; pt.p.y = PICK_LIST_TOP + 4;
		GMMove(pt.x_y);
		GMDrawStrZ("(no files)");
	}
	for (i = 0; i < PICK_VIEW; i++)
		draw_pick_row(i);
	if (pick_scroll > 0)
		draw_arrow(457, PICK_LIST_TOP + 4, 0);
	if (pick_scroll + PICK_VIEW < pick_count)
		draw_arrow(457, PICK_LIST_TOP + 2 +
			   PICK_VIEW * PICK_ROW_H - 14, 1);
}

static void draw_pick_btn(void)
{
	Point pt;
	Rect rc;

	rc.d.left = 7; rc.d.right = WIN_H - 7;
	rc.d.top = PICK_BTN_Y - 4; rc.d.bottom = 270;
	GMForeColor(G_LGRAY);
	GMFillRect(&rc);
	GMForeColor(G_BLACK);
	/* selected name, Send / Cancel buttons */
	if (pick_sel >= 0 && pick_sel < pick_count &&
	    !pick_entries[pick_sel].is_dir) {
		pt.p.x = 10; pt.p.y = PICK_BTN_Y + 6;
		GMMove(pt.x_y);
		draw_str_clipped(pick_entries[pick_sel].name, 48);
	}
	rc.d.left = 356; rc.d.right = 414;
	rc.d.top = PICK_BTN_Y; rc.d.bottom = PICK_BTN_Y + 24;
	GMFrameRect(&rc);
	pt.p.x = 370; pt.p.y = PICK_BTN_Y + 6;
	GMMove(pt.x_y);
	GMDrawStrZ("Send");
	rc.d.left = 420; rc.d.right = WIN_H - 6;
	GMFrameRect(&rc);
	pt.p.x = 428; pt.p.y = PICK_BTN_Y + 6;
	GMMove(pt.x_y);
	GMDrawStrZ("Cancel");
}

static void draw_picker(int regions)
{
	Rect rc;

	if (pick_full || regions == DR_ALL) {
		/* chrome: erase the whole band once (members/log
		 * pixels must not show through), paint the panel
		 * and list frames, then every part */
		rc.d.left = 0; rc.d.right = WIN_H;
		rc.d.top = 14; rc.d.bottom = 271;
		GMForeColor(G_LGRAY);
		GMFillRect(&rc);
		GMForeColor(G_BLACK);
		rc.d.left = 6; rc.d.right = WIN_H - 6;
		rc.d.top = 14; rc.d.bottom = 271;
		GMFrameRect(&rc);
		rc.d.top = PICK_LIST_TOP;
		rc.d.bottom = PICK_LIST_TOP + 2 + PICK_VIEW * PICK_ROW_H;
		GMFrameRect(&rc);
		pick_full = 0;
		regions = DR_PICKER;
	}
	if (regions & DR_PICK_HEAD)
		draw_pick_head();
	if (regions & DR_PICK_DRIVE)
		draw_pick_drive();
	if (regions & DR_PICK_LIST) {
		draw_pick_list();
		pick_dirty_rows = 0;
	} else if (regions & DR_PICK_ROWS) {
		int i;
		for (i = 0; i < PICK_VIEW; i++)
			if (pick_dirty_rows & (1 << i))
				draw_pick_row(i);
		pick_dirty_rows = 0;
	}
	if (regions & DR_PICK_BTN)
		draw_pick_btn();
}

void drawGraph(ComVal *pcv, int regions)
{
	int i;
	Point pt;
	Rect rc;

	GMSetGraph(&pcv->windowPtr->graph);

	/* The members / log box frames are window chrome: only the
	 * full draw paints them. Region redraws below erase only
	 * the frame interiors (inset by a pixel), so the borders
	 * survive every redraw. */
	if (regions == DR_ALL && !pick_open) {
		/* erase the gap between the boxes too: the picker
		 * panel's list frame top sits there, and the region
		 * redraws below only erase the box interiors */
		rc.d.left = 0; rc.d.right = WIN_H;
		rc.d.top = 69; rc.d.bottom = 74;
		GMForeColor(G_LGRAY);
		GMFillRect(&rc);
		GMForeColor(G_BLACK);
		rc.d.left = 6; rc.d.right = WIN_H - 6;
		rc.d.top = 14; rc.d.bottom = 69;
		GMFrameRect(&rc);
		rc.d.top = 74; rc.d.bottom = 271;
		GMFrameRect(&rc);
	}

	/* While the picker is open it owns the members/log band;
	 * chat/peer updates dirty their regions, which are held
	 * in ui_deferred (see dirty_region) and repainted when
	 * the panel closes. Only the dirty picker subregions
	 * repaint here. */
	if (pick_open) {
		if (regions & DR_PICKER)
			draw_picker(regions);
		regions &= ~(DR_MEMBERS | DR_LOG | DR_PICKER);
	}

	/* Repaint only the dirty regions. Within a region, erase
	 * before drawing: GMDrawStrZ does not clear the background,
	 * so a shorter new string would leave glyphs of the previous
	 * one behind. The log band needs the same treatment: once
	 * the log is full, every new line shifts all rows up, so
	 * each row's previous text would stay visible underneath
	 * the new one (seen live 2026-11-28 as doubled, overlapping
	 * log lines after the first scroll) - so any log change
	 * still repaints the whole log band. */
	if (regions & DR_MEMBERS) {
		int n = omni_core_peer_count();
		int maxscroll = n > MEMBERS_VIEW ? n - MEMBERS_VIEW : 0;
		if (members_scroll > maxscroll)
			members_scroll = maxscroll;
		rc.d.left = 7; rc.d.right = WIN_H - 7;
		rc.d.top = 15; rc.d.bottom = 68;
		GMForeColor(G_LGRAY);
		GMFillRect(&rc);
		GMForeColor(G_BLACK);
		if (n == 0) {
			pt.p.x = 10; pt.p.y = 18;
			GMMove(pt.x_y);
			GMDrawStrZ("(no members)");
		}
		for (i = 0; i < MEMBERS_VIEW; i++) {
			const omni_peer_info *p;
			if (members_scroll + i >= n)
				break;
			p = omni_core_peer_at(members_scroll + i);
			if (!p)
				continue;
			pt.p.x = 10;
			pt.p.y = (short) (18 + i * 18);
			GMMove(pt.x_y);
			draw_str_clipped(p->nick, 66);
		}
		if (members_scroll > 0)
			draw_arrow(457, 19, 0);
		if (members_scroll < maxscroll)
			draw_arrow(457, 55, 1);
	}

	if (regions & DR_LOG) {
		int maxoff = log_total > LOG_VIEW ? log_total - LOG_VIEW : 0;
		int off = log_offset > maxoff ? maxoff : log_offset;
		int start = log_total - LOG_VIEW - off;
		if (start < 0)
			start = 0;
		rc.d.left = 7; rc.d.right = WIN_H - 7;
		rc.d.top = 75; rc.d.bottom = 270;
		GMForeColor(G_LGRAY);
		GMFillRect(&rc);
		GMForeColor(G_BLACK);
		for (i = 0; i < LOG_VIEW; i++) {
			if (start + i >= log_total)
				break;
			pt.p.x = 10;
			pt.p.y = (short) (76 + i * 18);
			GMMove(pt.x_y);
			draw_str_clipped(log_hist[start + i], 66);
		}
		if (off < maxoff)
			draw_arrow(457, 77, 0); /* older lines above */
		if (off > 0)
			draw_arrow(457, 257, 1); /* newer lines below */
	}

	if (regions & DR_STATUS) {
		/* the status band (WIN_V-64..WIN_V-40) stops above the
		 * input frame (top edge WIN_V-38) */
		rc.d.left = 0; rc.d.right = WIN_H;
		rc.d.top = WIN_V - 64; rc.d.bottom = WIN_V - 40;
		GMForeColor(G_LGRAY);
		GMFillRect(&rc);
		GMForeColor(G_BLACK);
		pt.p.x = 8;
		pt.p.y = (short) (WIN_V - 56);
		GMMove(pt.x_y);
		draw_str_clipped(status_line, 54);
		/* "Attach..." button, right end of the status line */
		rc.d.left = ATTACH_X; rc.d.right = WIN_H - 6;
		rc.d.top = WIN_V - 62; rc.d.bottom = WIN_V - 42;
		GMFrameRect(&rc);
		pt.p.x = ATTACH_X + 8;
		pt.p.y = (short) (WIN_V - 56);
		GMMove(pt.x_y);
		GMDrawStrZ("Attach...");
	}

	if (regions & DR_INPUT) {
		/* erase the frame interior first, like the bands
		 * above - the buffer is edited in place, so the
		 * previous text would otherwise stay painted under
		 * the new one and overdraw it (seen live 2026-11-29
		 * as a garbled input line after the first send).
		 * The frame itself is drawn after the fill so its
		 * border survives. */
		rc.d.left = 7; rc.d.top = WIN_V - 37;
		rc.d.right = WIN_H - 7; rc.d.bottom = WIN_V - 13;
		GMForeColor(G_LGRAY);
		GMFillRect(&rc);
		GMForeColor(G_BLACK);
		rc.d.left = 6; rc.d.top = WIN_V - 38;
		rc.d.right = WIN_H - 6; rc.d.bottom = WIN_V - 12;
		GMFrameRect(&rc);
		pt.p.x = 10;
		pt.p.y = (short) (WIN_V - 32);
		GMMove(pt.x_y);
		GMDrawStrZ(inbuf);
		GMDrawStrZ("_");
	}
}

void activateEvent(ComVal *pcv)
{
	if (pcv->event.ev.whom.win == pcv->windowPtr) {
		pcv->activeFlag = TRUE;
		pcv->eventMask = EVENTMASK | EM_KEYDOWN;
	} else if (pcv->activeFlag) {
		pcv->activeFlag = FALSE;
		pcv->eventMask = EVENTMASK;
	}
}

void systemEvent(ComVal *pcv)
{
	switch (pcv->event.ts.what2) {
	case CLOSEALL:
	case ENDTSK:
		pcv->endFlag = TRUE;
		break;
	case WINDOWSELECT:
		WMSelect(pcv->windowPtr);
		break;
	}
}

void showErrDialog(ComVal *pcv)
{
	int i;

	static struct {
		int code;
		int manager;
		int flag;
		char *message;
	} errInfo[] = {
		{ 1, 1, D_RED,    "SX SYSTEM version mismatch." },
		{ 2, 2, D_RED,    "Cannot create window." },
		{ 0, 1, D_YELLOW, "An error occurred." }
	};

	for (i = 0; errInfo[i].code != 0; i++)
		if (errInfo[i].code == pcv->errorCode)
			break;
	switch (errInfo[i].manager) {
	case 1:
		DMError(errInfo[i].flag | D_CONFIRM, errInfo[i].message);
		break;
	case 2:
		TSErrDialogN(errInfo[i].flag | D_CONFIRM, errInfo[i].message);
		break;
	}
}

void endProc(int code, ComVal *pcv)
{
	if (pcv->windowPtr != NULL)
		WMDispose(pcv->windowPtr);

	exit(code);
}
