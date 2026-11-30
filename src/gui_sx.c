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
  (/send <path>, /get <id>, /files). OPT.1+Q quits.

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
#define DR_ALL		(DR_MEMBERS | DR_LOG | DR_STATUS | DR_INPUT)
static int ui_dirty = 0;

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
	rc.d.left = 0; rc.d.right = WIN_H;
	switch (region) {
	case DR_MEMBERS: rc.d.top = 14;         rc.d.bottom = 69;         break;
	case DR_LOG:     rc.d.top = 74;         rc.d.bottom = 271;        break;
	case DR_STATUS:  rc.d.top = WIN_V - 64; rc.d.bottom = WIN_V - 40; break;
	default:         rc.d.top = WIN_V - 40; rc.d.bottom = WIN_V;      break;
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
			ui_dirty = 0;
			if (cv.windowPtr)
				drawGraph(&cv, regions);
		}
		TSEventAvail(cv.eventMask, &cv.event);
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
	int w = 0, o = 0;

	while (s[0] && o < LINE_MAX - 3) {
		unsigned char c = (unsigned char) s[0];
		int dbl = (c >= 0x81 && c <= 0x9f) || c >= 0xe0;
		int cw = dbl ? 2 : 1;
		if (w + cw > maxw)
			break;
		buf[o++] = s[0];
		if (dbl && s[1])
			buf[o++] = s[1];
		s += dbl ? 2 : 1;
		w += cw;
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
	if (regions == DR_ALL) {
		GMForeColor(G_BLACK);
		rc.d.left = 6; rc.d.right = WIN_H - 6;
		rc.d.top = 14; rc.d.bottom = 69;
		GMFrameRect(&rc);
		rc.d.top = 74; rc.d.bottom = 271;
		GMFrameRect(&rc);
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
		GMDrawStrZ(status_line);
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
