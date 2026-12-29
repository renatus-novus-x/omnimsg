/*
  omnimsg.c
  Omni Messenger (omnimsg) - console frontend.

  All protocol and file-transfer logic lives in the UI-independent
  core (omni_core.c); this file is only the terminal: argument
  parsing, line input with local echo, and printing through the
  core callbacks. The FLTK GUI (gui_fltk.cpp) and the SX-Window
  frontend (gui_sx.c) drive the same core.

  Features:
    - Chat: UDP broadcast within a subnet
    - File transfer: TCP (announced over UDP)
    - Cross-platform: Windows / macOS / Linux / X68000 (elf2x68k + libsocket)

  Encoding:
    - All text on the wire (nicknames, chat text, file names) is
      Shift_JIS. The core converts between the wire format and the
      local encoding (see omni_core.h / net_compat.h).

  X68000 notes:
    - Keyboard input is non-blocking via IOCS _B_KEYSNS/_B_KEYINP.
    - /send waits for a receiver inside the core (poll() on the
      listen socket, bounded at 60 s).
*/

#include "omni_core.h"
#include "net_compat.h"
#include "sjis.h"

#include <stdio.h>
#include <stdlib.h>
#include <string.h>

#if defined(_WIN32)
  #include <conio.h>
  #include <wchar.h>
  #include <windows.h>
#else
  #include <unistd.h>
  #include <poll.h>
  #if !defined(__human68k__)
    #include <fcntl.h>
  #endif
#endif

#if defined(__human68k__)
  #include <x68k/iocs.h>
#endif

#define MAX_TEXT OMNI_MAX_TEXT

/* ---------------- small helpers ---------------- */

static const char *prog_basename(const char *argv0) {
  const char *base = argv0 ? argv0 : "omnimsg";
  for (const char *p = base; p && *p; ++p) {
    if (*p == '/' || *p == '\\' || *p == ':') {
      base = p + 1;
    }
  }
  return (base && *base) ? base : "omnimsg";
}

static void usage(const char *prog) {
  const char *app = prog_basename(prog);
  fprintf(stderr,
    "Omni Messenger (omnimsg) - serverless LAN chat + file transfer\n\n"
    "Usage: %s [options]\n\n"
    "Options:\n"
    "  --nick <name>        nickname (default: host name)\n"
    "  --port <port>        UDP port (default: 24250)\n"
    "  --broadcast <ip[,ip...]>  broadcast IPs (default: subnet broadcast, fallback 255.255.255.255)\n"
    "  --send <text>        send one chat message and exit\n"
    "  --help               show this help\n\n"
    "Interactive commands:\n"
    "  /quit\n"
    "  /help\n"
    "  /members\n"
    "  /files\n"
    "  /send <path>         broadcast file offer (TCP on UDP+1)\n"
    "  /get <id>            download offered file\n"
    "  /cancel              cancel the in-progress download\n",
    app);
}

#if defined(_WIN32) || defined(__human68k__)
#if defined(__human68k__)
static inline uint32_t x68k_ontime_cs(void) {
  /* IOCS _ONTIME (D0=0x7F) returns centiseconds (1/100 sec) in D0 */
  uint32_t cs;
  __asm__ volatile(
    "moveq  #0x7F,%%d0 \n\t"
    "trap   #15        \n\t"
    "move.l %%d0,%0    \n\t"
    : "=d"(cs)
    :
    : "d0","d1","a0","cc","memory"
  );
  return cs;
}
#endif

static void tiny_sleep_ms(int ms) {
  if (ms <= 0) {
    return;
  }
#if defined(_WIN32)
  Sleep((DWORD)ms);
#elif defined(__human68k__)
  /* Busy-wait using 1/100 sec tick. (10ms resolution) */
  uint32_t start = x68k_ontime_cs();
  uint32_t ticks = (uint32_t)((ms + 9) / 10); /* ceil(ms/10) */
  if (ticks == 0) {
    ticks = 1;
  }
  while ((uint32_t)(x68k_ontime_cs() - start) < ticks) {
    /* busy */
  }
#endif
}
#endif /* _WIN32 || __human68k__ */

/* ---------------- shared line-input state ----------------
   The partially typed line is kept in file-scope variables so an
   incoming message can be printed without losing it: after the
   message, the prompt and the partial line are redrawn. */

static char g_inbuf[MAX_TEXT];
static int g_inlen = 0;

static void print_incoming(const char *from_ip, const char *nick,
                           const char *text) {
  g_inbuf[g_inlen] = '\0';
  if (nick) {
    printf("\n[%s] %s: %s\n> %s", from_ip, nick, text, g_inbuf);
  } else {
    printf("\n[%s] %s\n> %s", from_ip, text, g_inbuf);
  }
  fflush(stdout);
}

/* ---------------- core callbacks ---------------- */

static void cb_chat(void *ud, const char *from_ip,
                    const char *nick, const char *text) {
  (void)ud;
  print_incoming(from_ip, nick, text);
}

static void cb_offer(void *ud, const omni_offer_info *o) {
  char notice[MAX_TEXT * 2 + 128];
  (void)ud;
  snprintf(notice, sizeof(notice),
           "file offer from %s: id=%u %s (%llu bytes). Use /get %u",
           o->nick, (unsigned)o->id, o->name,
           (unsigned long long)o->size, (unsigned)o->id);
  print_incoming(o->host_ip, NULL, notice);
}

static void cb_notice(void *ud, const char *msg) {
  (void)ud;
  g_inbuf[g_inlen] = '\0';
  printf("\n%s\n> %s", msg, g_inbuf);
  fflush(stdout);
}

/* Progress is printed on its own line, throttled to whole
   percent changes, so chat arriving mid-transfer (printed
   through print_incoming with prompt redraw) stays readable
   and the console is never flooded per chunk. */
static void print_progress(const char *verb, uint64_t done, uint64_t total,
                           int *last_pct) {
  int pct = total ? (int)(done * 100 / total) : 100;
  if (pct == *last_pct && done < total) {
    return;
  }
  *last_pct = pct;
  printf("\n[info] %s: %d%% (%llu / %llu bytes)\n> %s",
         verb, pct, (unsigned long long)done,
         (unsigned long long)total, g_inbuf);
  fflush(stdout);
  if (done >= total) {
    *last_pct = -1;
  }
}

static void cb_progress(void *ud, uint64_t done, uint64_t total) {
  static int last_pct = -1;
  (void)ud;
  g_inbuf[g_inlen] = '\0';
  print_progress("receiving", done, total, &last_pct);
}

static void cb_upload_progress(void *ud, uint64_t done, uint64_t total) {
  static int last_pct = -1;
  (void)ud;
  g_inbuf[g_inlen] = '\0';
  print_progress("sending", done, total, &last_pct);
}

/* Key-by-key input path (X68000) with local echo. Windows uses
   the wide-character path (input_feed_wchar) instead.
   Returns 1 when a complete line is ready in out, 0 otherwise,
   -2 on Ctrl+C. */
#if defined(__human68k__)
static int input_feed_char(int c, char *out, int out_size) {
  if (c == 3) { /* Ctrl+C */
    return -2;
  }
  if (c == '\r' || c == '\n') {
    putchar('\n');
    g_inbuf[g_inlen] = '\0';
    snprintf(out, (size_t)out_size, "%s", g_inbuf);
    g_inlen = 0;
    return 1;
  }
  if (c == 8 || c == 127) { /* backspace / delete */
    if (g_inlen > 0) {
      /* Delete one whole character. The line is Shift_JIS on
         this input path (Windows CP932 / Human68k console): a
         2-byte character occupies two bytes and two console
         cells, so erase both. */
      int n = 1;
      if (g_inlen >= 2 &&
          sjis_is_lead((unsigned char)g_inbuf[g_inlen - 2]) &&
          sjis_is_trail((unsigned char)g_inbuf[g_inlen - 1])) {
        n = 2;
      }
      g_inlen -= n;
      fputs((n == 2) ? "\b \b\b \b" : "\b \b", stdout);
      fflush(stdout);
    }
    return 0;
  }
  if (c >= 32 && c != 127) {
    /* Bytes >= 0x80 are accepted as well: they are the lead and
       trail bytes of Shift_JIS characters (and halfwidth
       katakana) typed on the console. */
    if (g_inlen < (int)sizeof(g_inbuf) - 1) {
      g_inbuf[g_inlen++] = (char)c;
      putchar((char)c);
      fflush(stdout);
    }
  }
  return 0;
}
#endif /* __human68k__ */

#if defined(_WIN32)
/* Windows wide-character input path.
   The byte path (_getch) garbles Japanese typed through an IME
   in Windows Terminal: the terminal delivers composed text as
   Unicode, and the byte-wise read mangles and repeats it.
   _getwch() returns UTF-16 code units regardless of the console
   code page, so accumulate the line as wide characters, echo
   with _putwch(), and convert the finished character to
   Shift_JIS (CP932) for the shared line buffer g_inbuf. */
static int input_feed_wchar(int c, char *out, int out_size) {
  static wchar_t pending_high = 0; /* high surrogate awaiting its pair */
  if (c == 0 || c == 0xE0) {
    /* Function/arrow key: a scan code follows; swallow and ignore. */
    (void)_getwch();
    pending_high = 0;
    return 0;
  }
  if (c == 3) { /* Ctrl+C */
    return -2;
  }
  if (c == '\r' || c == '\n') {
    pending_high = 0;
    putchar('\n');
    g_inbuf[g_inlen] = '\0';
    snprintf(out, (size_t)out_size, "%s", g_inbuf);
    g_inlen = 0;
    return 1;
  }
  if (c == 8 || c == 127) { /* backspace / delete */
    pending_high = 0;
    if (g_inlen > 0) {
      /* g_inbuf is Shift_JIS: remove one whole character and
         erase its console cells (2 for a 2-byte character). */
      int n = 1;
      if (g_inlen >= 2 &&
          sjis_is_lead((unsigned char)g_inbuf[g_inlen - 2]) &&
          sjis_is_trail((unsigned char)g_inbuf[g_inlen - 1])) {
        n = 2;
      }
      g_inlen -= n;
      fputs((n == 2) ? "\b \b\b \b" : "\b \b", stdout);
      fflush(stdout);
    }
    return 0;
  }
  if (c < 32) {
    return 0;
  }
  {
    wchar_t wbuf[3];
    char mb[4];
    int wn = 0;
    int mn;
    if (pending_high) {
      wbuf[wn++] = pending_high;
      pending_high = 0;
    }
    if (c >= 0xD800 && c <= 0xDBFF) {
      pending_high = (wchar_t)c; /* wait for the low surrogate */
      return 0;
    }
    wbuf[wn++] = (wchar_t)c;
    wbuf[wn] = L'\0';
    mn = WideCharToMultiByte(932, 0, wbuf, wn, mb, (int)sizeof(mb),
                             NULL, NULL);
    if (mn <= 0) {
      return 0; /* not representable in Shift_JIS: drop silently */
    }
    if (g_inlen + mn > (int)sizeof(g_inbuf) - 1) {
      return 0;
    }
    memcpy(g_inbuf + g_inlen, mb, (size_t)mn);
    g_inlen += mn;
    /* Echo wide so the terminal shows the character itself,
       independent of the console output code page. */
    if (wn == 2) {
      _putwch(wbuf[0]);
    }
    _putwch((wchar_t)c);
    fflush(stdout);
  }
  return 0;
}
#endif /* _WIN32 */

/* ---------------- stdin handling (best-effort) ---------------- */

#if !defined(__human68k__)

static int stdin_make_nonblock_posix(int *old_flags) {
#if defined(_WIN32)
  (void)old_flags;
  return 0;
#else
  if (!old_flags) return -1;
  int flags = fcntl(0, F_GETFL, 0);
  if (flags < 0) return -1;
  *old_flags = flags;
  if (fcntl(0, F_SETFL, flags | O_NONBLOCK) < 0) return -1;
  return 0;
#endif
}

static void stdin_restore_flags_posix(int old_flags) {
#if defined(_WIN32)
  (void)old_flags;
#else
  if (old_flags >= 0) {
    fcntl(0, F_SETFL, old_flags);
  }
#endif
}

static int stdin_poll_line(char *out, int out_size) {
#if defined(_WIN32)
  while (_kbhit()) {
    int c = _getwch();
    int r = input_feed_wchar(c, out, out_size);
    if (r != 0) {
      return r;
    }
  }
  return 0;
#else
  /* Leftover bytes from a previous read() are kept between calls, so
     when several lines arrive in one read() none of them is lost. */
  static char pending[512];
  static size_t pending_len = 0;
  static size_t pending_pos = 0;

  for (;;) {
    if (pending_pos >= pending_len) {
      ssize_t n = read(0, pending, sizeof(pending));
      if (n < 0) {
        if (errno == EWOULDBLOCK || errno == EAGAIN) {
          return 0;
        }
        return -1;
      }
      if (n == 0) {
        return 0;
      }
      pending_len = (size_t)n;
      pending_pos = 0;
    }

    while (pending_pos < pending_len) {
      int c = (unsigned char)pending[pending_pos++];
      if (c == '\n') {
        /* The tty echoes input on POSIX; do not echo again. */
        g_inbuf[g_inlen] = '\0';
        snprintf(out, (size_t)out_size, "%s", g_inbuf);
        g_inlen = 0;
        return 1;
      }
      if (c == '\r') {
        continue;
      }
      if (c == 3) {
        return -2;
      }
      if (c == 8 || c == 127) {
        if (g_inlen > 0) {
          g_inlen--;
        }
      } else if (g_inlen < (int)sizeof(g_inbuf) - 1) {
        g_inbuf[g_inlen++] = (char)c;
      }
      if (pending_pos >= pending_len) {
        break;
      }
    }
  }
#endif
}

#endif /* !__human68k__ */

#if defined(__human68k__)
/* X68000 non-blocking keyboard input via IOCS _B_KEYSNS/_B_KEYINP. */
static int stdin_poll_line_x68k(char *out, int out_size) {
  while (_iocs_b_keysns() != 0) {
    int k = _iocs_b_keyinp();
    int c = k & 0xFF;
    int r = input_feed_char(c, out, out_size);
    if (r != 0) {
      return r;
    }
  }
  return 0;
}
#endif /* __human68k__ */

/* ---------------- commands ---------------- */

static void members_list(void) {
  int i;
  int n = omni_core_peer_count();
  printf("\nMembers:\n");
  for (i = 0; i < n; i++) {
    const omni_peer_info *p = omni_core_peer_at(i);
    if (!p) continue;
    if (p->is_self && strcmp(p->ip, "0.0.0.0") == 0) {
      /* Own entry, address unknown on this stack. */
      printf("  %s (self)\n", p->nick);
    } else if (p->is_self) {
      printf("  %s (%s) (self)\n", p->nick, p->ip);
    } else {
      printf("  %s (%s)\n", p->nick, p->ip);
    }
  }
  if (n == 0) {
    printf("  (none)\n");
  }
  printf("> ");
}

static void offers_list(void) {
  int any = 0;
  int i;
  int n = omni_core_offer_count();
  printf("\nKnown file offers:\n");
  for (i = 0; i < n; i++) {
    const omni_offer_info *o = omni_core_offer_at(i);
    if (!o) continue;
    printf("  id=%u from %s@%s:%u  %s  (%llu bytes)\n",
           (unsigned)o->id, o->nick, o->host_ip,
           (unsigned)o->tcp_port, o->name,
           (unsigned long long)o->size);
    any = 1;
  }
  if (!any) {
    printf("  (none)\n");
  }
  printf("> ");
}

static void handle_user_line(const char *line) {
  if (!line) {
    return;
  }

  if (strcmp(line, "/help") == 0) {
    printf("Commands:\n  /quit\n  /help\n  /members\n  /files\n  /send <path>\n  /get <id>\n  /cancel\n");
    printf("> ");
    return;
  }

  if (strcmp(line, "/members") == 0) {
    members_list();
    return;
  }

  if (strcmp(line, "/files") == 0) {
    offers_list();
    return;
  }

  if (strncmp(line, "/send ", 6) == 0) {
    const char *path = line + 6;
    while (*path == ' ') path++;
    if (*path == '\0') {
      printf("\n[error] usage: /send <path>\n> ");
      return;
    }
    (void)omni_core_send_offer(path, NULL);
    printf("> ");
    return;
  }

  if (strncmp(line, "/get ", 5) == 0) {
    const char *idstr = line + 5;
    while (*idstr == ' ') idstr++;
    uint32_t id = (uint32_t)strtoul(idstr, NULL, 10);
    /* Starts the download; it advances from the poll loop
       while chat keeps flowing (on X68000 it runs to
       completion here). Progress and completion arrive
       through the callbacks. */
    (void)omni_core_get(id);
    printf("> ");
    return;
  }

  if (strcmp(line, "/cancel") == 0) {
    if (omni_core_cancel_download() != 0) {
      printf("\n[info] no download in progress\n");
    }
    printf("> ");
    return;
  }

  /* Normal chat message (local encoding; the core converts).
     On success the core's send echo prints the line back
     through cb_chat (print_incoming redraws the prompt), so a
     prompt is only printed here when the send failed. */
  if (line[0] == '\0') {
    printf("> ");
    return;
  }
  if (omni_core_send_chat(line) != 0) {
    printf("> ");
  }
}

int main(int argc, char **argv) {
#if defined(_WIN32)
  /* The core treats the Windows console as code page 932
     (Shift_JIS) and does no conversion. Modern terminals
     (Windows Terminal, PowerShell 7) default the console to
     UTF-8 instead, which garbles both display and input, so
     pin the console code pages to 932 before anything is
     printed or read. */
  SetConsoleOutputCP(932);
  SetConsoleCP(932);
#endif
  setvbuf(stdout, NULL, _IONBF, 0);
  setvbuf(stderr, NULL, _IONBF, 0);

  const char *nick = NULL; /* NULL: core defaults to the host name */
  int port = 24250;
  const char *bcast_ip = NULL; /* NULL: core auto-selects the
                                  subnet broadcast (see banner) */
  const char *send_once = NULL;

  for (int i = 1; i < argc; i++) {
    if (strcmp(argv[i], "--help") == 0 || strcmp(argv[i], "-h") == 0) {
      usage(argv[0]);
      return 0;
    }
    if ((strcmp(argv[i], "--nick") == 0 || strcmp(argv[i], "-n") == 0) && i + 1 < argc) {
      nick = argv[++i];
      continue;
    }
    if ((strcmp(argv[i], "--port") == 0 || strcmp(argv[i], "-p") == 0) && i + 1 < argc) {
      port = atoi(argv[++i]);
      continue;
    }
    if ((strcmp(argv[i], "--broadcast") == 0 || strcmp(argv[i], "-b") == 0) && i + 1 < argc) {
      bcast_ip = argv[++i];
      continue;
    }
    if (strcmp(argv[i], "--send") == 0 && i + 1 < argc) {
      send_once = argv[++i];
      continue;
    }
    fprintf(stderr, "Unknown/invalid argument: %s\n", argv[i]);
    usage(argv[0]);
    return 1;
  }

  {
    omni_config cfg;
    omni_callbacks cb;
    int rc;

    memset(&cfg, 0, sizeof(cfg));
    cfg.nick = nick;
    cfg.port = port;
    cfg.broadcast = bcast_ip;
    memset(&cb, 0, sizeof(cb));
    cb.on_chat = cb_chat;
    cb.on_offer = cb_offer;
    cb.on_notice = cb_notice;
    cb.on_download_progress = cb_progress;
    cb.on_upload_progress = cb_upload_progress;
    cb.ud = NULL;

    rc = omni_core_init(&cfg, &cb);
    if (rc == -2) {
      fprintf(stderr, "Invalid nickname (1-%d bytes in Shift_JIS, no '|')\n",
              OMNI_MAX_NICK - 1);
      return 1;
    }
    if (rc != 0) {
      fprintf(stderr, "omni_core_init() failed\n");
      return 1;
    }
  }

  /* Send-once chat mode */
  if (send_once) {
    int rc = omni_core_send_chat(send_once);
    omni_core_shutdown();
    if (rc != 0) {
      fprintf(stderr, "send failed\n");
    }
    return (rc != 0) ? 1 : 0;
  }

  printf("Omni Messenger (omnimsg)\n");
  printf("  nick      : %s\n", omni_core_my_nick());
  printf("  udp port  : %d\n", port);
  printf("  broadcast : %s\n", omni_core_broadcast_summary());
  printf("  file TCP  : %u\n", (unsigned)(port + 1));
  printf("\nType a message and press Enter to broadcast.\n");
  printf("Commands: /quit, /help, /files, /send <path>, /get <id>, /cancel\n\n");

#if !defined(__human68k__)
  int old_stdin_flags = -1;
  (void)stdin_make_nonblock_posix(&old_stdin_flags);
#endif

  printf("> ");

  for (;;) {
    omni_core_poll();

    /* Read user input (non-blocking on all platforms). */
    {
      char line[MAX_TEXT];
#if defined(__human68k__)
      int r = stdin_poll_line_x68k(line, (int)sizeof(line));
#else
      int r = stdin_poll_line(line, (int)sizeof(line));
#endif
      if (r == -2) { /* Ctrl+C */
        break;
      }
      if (r < 0) {
        fprintf(stderr, "\nstdin read failed\n");
        break;
      }
      if (r == 1) {
        if (strcmp(line, "/quit") == 0) {
          break;
        }
        handle_user_line(line);
      }
    }

#if !defined(_WIN32) && !defined(__human68k__)
    /* Wait briefly for stdin activity instead of spinning. */
    {
      struct pollfd pfd;
      pfd.fd = 0;
      pfd.events = POLLIN;
      pfd.revents = 0;
      (void)poll(&pfd, 1, 10);
    }
#else
    tiny_sleep_ms(10);
#endif
  }

#if !defined(__human68k__)
  stdin_restore_flags_posix(old_stdin_flags);
#endif

  omni_core_shutdown();
  printf("\nBye.\n");
  return 0;
}
