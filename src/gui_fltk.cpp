/*
  gui_fltk.cpp
  Omni Messenger (omnimsg) - FLTK GUI frontend.

  One window, laid out like IP Messenger (members on top, log in
  the middle, input at the bottom) plus an offer bar under the
  log for omnimsg's pull-model file transfer:

    [ Members (browser)          ]
    [ Chat log (text display)    ]
    [ Offer bar        ] [ Get ] [ Offer file... ]
    [ Input            ] [ Send  ]
    [ Status line                ]

  The core (omni_core.c) is pumped from an FLTK timeout 20 times
  per second; everything stays single-threaded.

  Encodings: FLTK works in UTF-8. The core API uses the local
  encoding, which is UTF-8 on POSIX (identity here) and CP932 on
  Windows, so the Windows build converts at this boundary.
*/

#include "omni_core.h"
#include "omni_demo.h"

#include <FL/Fl.H>
#include <FL/Fl_Window.H>
#include <FL/Fl_Browser.H>
#include <FL/Fl_Text_Display.H>
#include <FL/Fl_Text_Buffer.H>
#include <FL/Fl_Input.H>
#include <FL/Fl_Button.H>
#include <FL/Fl_Box.H>
#if defined(__linux__)
  /* FLTK 1.3.11's native chooser probes GTK for the GDK2
     symbol gdk_x11_drawable_get_xid, which does not exist in
     GTK 3: every use prints "undefined symbol" to stderr and
     falls back to FLTK's own chooser anyway (fixed upstream
     after 1.3.11, the last 1.3.x release). Use FLTK's chooser
     directly on Linux. */
  #include <FL/Fl_File_Chooser.H>
#else
  #include <FL/Fl_Native_File_Chooser.H>
#endif
#include <FL/fl_draw.H>
#if defined(OMNI_HAVE_FONTCONFIG)
  #include <fontconfig/fontconfig.h>
#endif

#include <cstdio>
#include <cstdlib>
#include <cstring>
#include <string>

#if defined(_WIN32)
  #include <windows.h>
#endif

#if defined(__APPLE__)
  #include "workdir_fallback.h"
  #include <limits.h>
  #include <unistd.h>

/* A .app launched from Finder starts with "/" as its working
   directory, where received files and the demo file cannot be
   written. Move to ~/Downloads (or $HOME) in that case; a
   normal writable working directory is left alone. */
static void fix_working_directory(void) {
  char cwd[PATH_MAX];
  char target[PATH_MAX];
  const char *home = getenv("HOME");
  int downloads_writable = 0;
  if (home && home[0]) {
    char downloads[PATH_MAX];
    if (snprintf(downloads, sizeof(downloads), "%s/Downloads",
                 home) < (int)sizeof(downloads)) {
      downloads_writable = access(downloads, W_OK) == 0;
    }
  }
  if (omni_workdir_fallback(getcwd(cwd, sizeof(cwd)),
                            access(".", W_OK) == 0,
                            home, downloads_writable,
                            target, sizeof(target))) {
    if (chdir(target) != 0) {
      /* Nowhere better to go; downloads will report the error. */
    }
  }
}
#endif

/* ---------------- encoding boundary ---------------- */

#if defined(_WIN32)
/* CP932 (core local) <-> UTF-8 (FLTK) */
static std::string convert_cp(const std::string &in, UINT from_cp, UINT to_cp) {
  if (in.empty()) return in;
  int wlen = MultiByteToWideChar(from_cp, 0, in.c_str(), (int)in.size(), NULL, 0);
  if (wlen <= 0) return in;
  std::wstring w((size_t)wlen, L'\0');
  MultiByteToWideChar(from_cp, 0, in.c_str(), (int)in.size(), &w[0], wlen);
  int olen = WideCharToMultiByte(to_cp, 0, w.c_str(), wlen, NULL, 0, NULL, NULL);
  if (olen <= 0) return in;
  std::string out((size_t)olen, '\0');
  WideCharToMultiByte(to_cp, 0, w.c_str(), wlen, &out[0], olen, NULL, NULL);
  return out;
}
static std::string to_display(const char *s) { return convert_cp(s ? s : "", 932, CP_UTF8); }
static std::string to_core(const std::string &s) { return convert_cp(s, CP_UTF8, 932); }
#else
static std::string to_display(const char *s) { return std::string(s ? s : ""); }
static std::string to_core(const std::string &s) { return s; }
#endif

/* ---------------- widgets / state ---------------- */

static Fl_Window *g_win = NULL;
static Fl_Browser *g_members = NULL;
static Fl_Text_Display *g_log = NULL;
static Fl_Text_Buffer *g_logbuf = NULL;
static Fl_Box *g_offer_label = NULL;
static Fl_Button *g_get_btn = NULL;
static Fl_Input *g_input = NULL;
static Fl_Box *g_status = NULL;

static uint32_t g_latest_offer_id = 0;
static std::string g_my_nick_disp;
static int g_downloading = 0;

/* Truncate a UTF-8 label with an ellipsis so it fits maxw
   pixels in the current label font. Fl_Box does not clip its
   label to the widget, so a long file name in the offer bar
   used to run underneath the Get button. */
static std::string fit_label(const std::string &text, int maxw) {
  fl_font(FL_HELVETICA, 14);
  if (fl_width(text.c_str()) <= maxw) {
    return text;
  }
  std::string out = text;
  while (!out.empty() &&
         fl_width((out + "...").c_str()) > maxw) {
    /* Drop one UTF-8 character (never split a sequence). */
    size_t n = out.size() - 1;
    while (n > 0 && (out[n] & 0xC0) == 0x80) {
      n--;
    }
    out.erase(n);
  }
  return out + "...";
}

static void log_append(const std::string &line) {
  g_logbuf->append(line.c_str());
  g_logbuf->append("\n");
  g_log->insert_position(g_logbuf->length());
  g_log->show_insert_position();
}

static void refresh_members() {
  g_members->clear();
  int n = omni_core_peer_count();
  if (n == 0) {
    g_members->add("(no other members yet)");
    return;
  }
  for (int i = 0; i < n; i++) {
    const omni_peer_info *p = omni_core_peer_at(i);
    if (!p) continue;
    std::string row;
    if (p->is_self) {
      /* The core's own entry: marked "(self)"; the address
         is omitted when the stack could not determine one
         (ip is then "0.0.0.0"). */
      row = to_display(p->nick);
      if (strcmp(p->ip, "0.0.0.0") != 0) {
        row += " (" + std::string(p->ip) + ")";
      }
      row += " (self)";
    } else {
      row = to_display(p->nick) + " (" + p->ip + ")";
    }
    g_members->add(row.c_str());
  }
}

static void refresh_offers() {
  int n = omni_core_offer_count();
  if (n == 0) {
    g_offer_label->label("Files: no offers");
    g_get_btn->deactivate();
    g_latest_offer_id = 0;
    return;
  }
  const omni_offer_info *o = omni_core_offer_at(n - 1);
  if (!o) return;
  g_latest_offer_id = o->id;
  char buf[1024];
  snprintf(buf, sizeof(buf), "Offered by %s: %s (%llu bytes)  [id=%u]",
           to_display(o->nick).c_str(), to_display(o->name).c_str(),
           (unsigned long long)o->size, (unsigned)o->id);
  /* Ellipsize before the Get button: the label box is 430 px
     wide and Fl_Box would otherwise draw past it. */
  g_offer_label->copy_label(fit_label(buf, 426).c_str());
  if (!g_downloading) {
    g_get_btn->activate();
  }
}

/* ---------------- core callbacks ---------------- */

static void cb_chat(void *, const char *from_ip, const char *nick, const char *text) {
  std::string line;
  if (nick) {
    line = to_display(nick) + ": " + to_display(text);
  } else {
    line = std::string("[") + (from_ip ? from_ip : "") + "] " + to_display(text);
  }
  log_append(line);
}

static void cb_offer(void *, const omni_offer_info *o) {
  std::string line = "File offer from " + to_display(o->nick) + ": " +
                     to_display(o->name) + " (" +
                     std::to_string((unsigned long long)o->size) +
                     " bytes). Use the Get button to download.";
  log_append(line);
  refresh_offers();
}

static void cb_notice(void *, const char *msg) {
  log_append(to_display(msg));
  g_status->copy_label(fit_label(to_display(msg), 696).c_str());
}

static void cb_progress(void *, uint64_t done, uint64_t total) {
  char buf[160];
  unsigned pct = total ? (unsigned)(done * 100 / total) : 100;
  snprintf(buf, sizeof(buf), "Receiving: %u%% (%llu / %llu bytes)",
           pct, (unsigned long long)done, (unsigned long long)total);
  g_status->copy_label(buf);
}

static void cb_upload_progress(void *, uint64_t done, uint64_t total) {
  char buf[160];
  unsigned pct = total ? (unsigned)(done * 100 / total) : 100;
  snprintf(buf, sizeof(buf), "Sending: %u%% (%llu / %llu bytes)",
           pct, (unsigned long long)done, (unsigned long long)total);
  g_status->copy_label(buf);
}

static void cb_download_complete(void *, uint32_t, int result) {
  g_downloading = 0;
  g_get_btn->label("Get");
  g_status->label(result == 0 ? "Ready" : "Download failed");
  refresh_offers();
}

static void cb_peers(void *) {
  refresh_members();
}

/* ---------------- actions ---------------- */

static void do_send() {
  const char *t = g_input->value();
  if (!t || !t[0]) return;
  std::string core_text = to_core(t);
  /* No local echo here: the core fires on_chat once for a
     successful send, which is what lands the line in the log. */
  if (omni_core_send_chat(core_text.c_str()) != 0) {
    log_append("[error] send failed");
  }
  g_input->value("");
  g_input->take_focus();
}

static void on_send_btn(Fl_Widget *, void *) { do_send(); }

static void on_input_enter(Fl_Widget *, void *) { do_send(); }

static void on_get_btn(Fl_Widget *, void *) {
  if (g_downloading) {
    /* The button reads "Cancel" while a download runs. */
    (void)omni_core_cancel_download();
    return;
  }
  if (g_latest_offer_id == 0) return;
  if (omni_core_get(g_latest_offer_id) == 0) {
    /* The transfer now runs from the pump timer; the window
       stays responsive and chat keeps flowing. */
    g_downloading = 1;
    g_get_btn->label("Cancel");
    g_status->label("Downloading...");
  }
}

static void on_offer_btn(Fl_Widget *, void *) {
#if defined(__linux__)
  Fl_File_Chooser fc(".", NULL, Fl_File_Chooser::SINGLE,
                     "Choose a file to offer");
  fc.show();
  while (fc.shown()) {
    Fl::wait();
  }
  const char *path = fc.value();
#else
  Fl_Native_File_Chooser fc;
  fc.title("Choose a file to offer");
  fc.type(Fl_Native_File_Chooser::BROWSE_FILE);
  if (fc.show() != 0) return;
  const char *path = fc.filename();
#endif
  if (!path || !path[0]) return;
  std::string core_path = to_core(path);
  if (omni_core_send_offer(core_path.c_str(), NULL) < 0) {
    log_append("[error] offer failed (see status line)");
  }
}

static omni_demo g_demo;
static int g_demo_on = 0;

static void pump(void *) {
  omni_core_poll();
  if (g_demo_on) {
    omni_demo_tick(&g_demo);
  }
  /* Pump faster while a transfer is in progress so its
     bounded steps are not throttled by the idle rate. */
  Fl::repeat_timeout(omni_core_transfer_active() ? 0.005 : 0.05, pump);
}

static void set_platform_font() {
#if defined(_WIN32)
  Fl::set_font(FL_HELVETICA, "Yu Gothic UI");
  Fl::set_font(FL_COURIER, "Yu Gothic UI");
#elif defined(__APPLE__)
  Fl::set_font(FL_HELVETICA, "Hiragino Sans");
  Fl::set_font(FL_COURIER, "Hiragino Sans");
#else
  Fl::set_font(FL_HELVETICA, "Noto Sans CJK JP");
  Fl::set_font(FL_COURIER, "Noto Sans CJK JP");
#endif
}

int main(int argc, char **argv) {
#if defined(__APPLE__)
  fix_working_directory();
#endif
  const char *nick = NULL;
  int port = 24250;
  const char *bcast = NULL; /* NULL: core auto-selects the subnet broadcast */
  int demo = 0;

  for (int i = 1; i < argc; i++) {
    if (strcmp(argv[i], "--demo") == 0) {
      demo = 1;
    } else if ((strcmp(argv[i], "--nick") == 0 || strcmp(argv[i], "-n") == 0) && i + 1 < argc) {
      nick = argv[++i];
    } else if ((strcmp(argv[i], "--port") == 0 || strcmp(argv[i], "-p") == 0) && i + 1 < argc) {
      port = atoi(argv[++i]);
    } else if ((strcmp(argv[i], "--broadcast") == 0 || strcmp(argv[i], "-b") == 0) && i + 1 < argc) {
      bcast = argv[++i];
    }
  }
  if (nick && !nick[0]) {
    nick = NULL;
  }
  /* No --nick: pass NULL and let the core default to the host
     name (not the user account name). */

#if defined(OMNI_HAVE_FONTCONFIG)
  /* FLTK's Xft font loading touches fontconfig patterns
     without initializing fontconfig first, which newer
     fontconfig versions warn about ("using without calling
     FcInit()"). Initialize it ourselves; harmless when FLTK
     or Xft would have done it later. */
  (void)FcInit();
#endif
  set_platform_font();

  omni_config cfg;
  memset(&cfg, 0, sizeof(cfg));
#if defined(_WIN32)
  std::string nick_core = nick ? to_core(nick) : "";
  cfg.nick = nick ? nick_core.c_str() : NULL;
#else
  cfg.nick = nick;
#endif
  cfg.port = port;
  cfg.broadcast = bcast;

  omni_callbacks cb;
  memset(&cb, 0, sizeof(cb));
  cb.on_chat = cb_chat;
  cb.on_offer = cb_offer;
  cb.on_notice = cb_notice;
  cb.on_download_progress = cb_progress;
  cb.on_upload_progress = cb_upload_progress;
  cb.on_peers_changed = cb_peers;
  cb.on_download_complete = cb_download_complete;

  if (demo) {
    /* Demo mode: register the driver's wrapper callbacks; the
       label is this frontend's name in the core's local encoding
       (converted to CP932 on Windows, UTF-8 elsewhere). */
#if defined(_WIN32)
    std::string label_core = to_core("Windows\xe7\x89\x88");
    omni_demo_init(&g_demo, &cb, label_core.c_str());
#else
    omni_demo_init(&g_demo, &cb, "Windows\xe7\x89\x88");
#endif
    g_demo_on = 1;
  }

  if (omni_core_init(&cfg, g_demo_on ? omni_demo_callbacks(&g_demo) : &cb) != 0) {
    fprintf(stderr, "omni_core_init() failed (invalid nick or network setup)\n");
    return 1;
  }
  g_my_nick_disp = to_display(omni_core_my_nick());

  /* Window layout (720x520, resizable). */
  g_win = new Fl_Window(720, 520);
  std::string title = "omnimsg - " + g_my_nick_disp;
  g_win->copy_label(title.c_str());

  new Fl_Box(10, 8, 700, 20, "Members");
  g_members = new Fl_Browser(10, 30, 700, 58);
  g_members->type(FL_HOLD_BROWSER);

  g_logbuf = new Fl_Text_Buffer();
  g_log = new Fl_Text_Display(10, 96, 700, 300);
  g_log->buffer(g_logbuf);
  g_log->textfont(FL_HELVETICA);
  g_log->textsize(14);
  g_log->wrap_mode(Fl_Text_Display::WRAP_AT_BOUNDS, 0);

  g_offer_label = new Fl_Box(10, 404, 430, 28, "Files: no offers");
  g_offer_label->align(FL_ALIGN_LEFT | FL_ALIGN_INSIDE);
  g_get_btn = new Fl_Button(450, 404, 80, 28, "Get");
  g_get_btn->callback(on_get_btn);
  g_get_btn->deactivate();
  Fl_Button *offer_btn = new Fl_Button(540, 404, 170, 28, "Offer file...");
  offer_btn->callback(on_offer_btn);

  g_input = new Fl_Input(10, 442, 590, 32);
  g_input->when(FL_WHEN_ENTER_KEY);
  g_input->callback(on_input_enter);
  Fl_Button *send_btn = new Fl_Button(610, 442, 100, 32, "Send");
  send_btn->callback(on_send_btn);

  g_status = new Fl_Box(10, 482, 700, 24, "Ready");
  g_status->align(FL_ALIGN_LEFT | FL_ALIGN_INSIDE);

  g_win->end();
  g_win->resizable(g_log);
  g_win->show(); /* no argc/argv: FLTK would reject --nick etc. */
  g_input->take_focus();

  refresh_members();
  log_append("omnimsg GUI - nick: " + g_my_nick_disp);

  Fl::add_timeout(0.05, pump);
  int rc = Fl::run();
  omni_core_shutdown();
  return rc;
}
