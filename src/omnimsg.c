/*
  omnimsg.c
  Omni Messenger (omnimsg) - minimal serverless LAN messenger.

  Features:
    - Chat: UDP broadcast within a subnet
    - File transfer: TCP (announced over UDP)
    - Cross-platform: Windows / macOS / Linux / X68000 (elf2x68k + libsocket)

  Endianness:
    - UDP control messages are text (see Encoding).
    - TCP transfer uses a small binary header in network byte order (big-endian),
      so Intel (little-endian) and 68000 (big-endian) interoperate.

  Encoding:
    - All text on the wire (nicknames, chat text, file names) is
      Shift_JIS. The X68000 console and a Japanese Windows console
      (CP932) use it natively; POSIX hosts convert between the
      UTF-8 terminal and Shift_JIS in net_compat.h.
    - Field splitting and file-name handling are Shift_JIS aware
      (see sjis.h): 0x5C and 0x7C can appear as the trail byte of
      a 2-byte character and must not be treated as separators.

  X68000 notes:
    - UDP receive is non-blocking using SO_SOCKLENRECV.
    - Keyboard input is non-blocking via IOCS _B_KEYSNS/_B_KEYINP.
    - The current elf2x68k libsocket provides poll() (also for listen
      sockets and stdin). /send waits for a receiver with poll() on the
      listen socket instead of a blocking accept().
    - sleep uses IOCS _ONTIME (1/100 sec) via TRAP #15, then busy-waits.
*/

#include "net_compat.h"
#include "net_serialize.h"
#include "sjis.h"

#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <time.h>

#if defined(_WIN32)
  #include <conio.h>
  #include <windows.h>
#else
  #include <unistd.h>
  #include <poll.h>
  #include <signal.h>
  #if !defined(__human68k__)
    #include <fcntl.h>
  #endif
#endif

#if defined(__human68k__)
  #include <x68k/iocs.h>
#endif

#define DEFAULT_PORT 24250
#define MAX_NICK 32
#define MAX_TEXT 512
#define MAX_PKT  768
#define MAX_OFFERS 32
#define OM_MAX_PATH 260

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

static offer_t g_offers[MAX_OFFERS];
static sock_t g_tcp_listen = INVALID_SOCKET;

/* ---------------- timing / sleep ---------------- */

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

#if defined(_WIN32) || defined(__human68k__)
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

/* ---------------- argv[0] basename helpers ---------------- */

static const char *prog_basename(const char *argv0) {
  const char *base = argv0 ? argv0 : "omnimsg";
  for (const char *p = base; p && *p; ++p) {
    if (*p == '/' || *p == '\\' || *p == ':') {
      base = p + 1;
    }
  }
  return (base && *base) ? base : "omnimsg";
}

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

static void usage(const char *prog) {
  const char *app = prog_basename(prog);
  fprintf(stderr,
    "Omni Messenger (omnimsg) - serverless LAN chat + file transfer\n\n"
    "Usage: %s [options]\n\n"
    "Options:\n"
    "  --nick <name>        nickname (default: anon)\n"
    "  --port <port>        UDP port (default: 24250)\n"
    "  --broadcast <ip>     broadcast IP (default: 255.255.255.255)\n"
    "  --send <text>        send one chat message and exit\n"
    "  --help               show this help\n\n"
    "Interactive commands:\n"
    "  /quit\n"
    "  /help\n"
    "  /files\n"
    "  /send <path>         broadcast file offer (TCP on UDP+1)\n"
    "  /get <id>            download offered file\n",
    app);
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

/* ---------------- chat protocol (Stage 1) ----------------
   Packet: OM1|<nick>|<text>   (nick and text are Shift_JIS)
*/

static void format_chat_packet(char *out, int out_size,
                               const char *nick, const char *text) {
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
  snprintf(out, (size_t)out_size, "OM1|%s|%s", nick, tmp);
}

static int parse_chat_packet(const char *pkt,
                             char *nick_out, int nick_out_size,
                             char *text_out, int text_out_size) {
  if (!pkt || !nick_out || !text_out || nick_out_size <= 0 || text_out_size <= 0) {
    return -1;
  }
  nick_out[0] = '\0';
  text_out[0] = '\0';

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
  int tlen = (int)strlen(p);
  if (tlen >= text_out_size) {
    tlen = text_out_size - 1;
  }
  memcpy(text_out, p, (size_t)tlen);
  text_out[tlen] = '\0';
  sjis_truncate(text_out, (size_t)(text_out_size - 1));
  return 0;
}

/* ---------------- file offer protocol (Stage 2) ----------------
   UDP Offer (text; nick and name are Shift_JIS):
     OM2O|<nick>|<id>|<tcp_port>|<name>|<size>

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
     would corrupt names - e.g. the second byte of U+8868 (0x95
     0x5C) would be replaced with '_'. Only single-byte characters
     at character boundaries are tested. (On POSIX the input is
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
    printf("\n[warn] offer table full\n> ");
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

static void offer_add_remote(const char *nick, struct in_addr host, uint32_t id, uint16_t tcp_port,
                             const char *name, uint64_t size) {
  offer_t *o;
  /* Our own broadcast offer loops back to us: it is already in the
     table as a local offer and must not be duplicated/overwritten. */
  if (offer_find_local(id)) {
    return;
  }
  o = offer_find_remote(host, id);
  if (!o) {
    o = offer_alloc();
  }
  if (!o) {
    printf("\n[warn] offer table full\n> ");
    return;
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
}

static void offers_list(void) {
  int any = 0;
  printf("\nKnown file offers:\n");
  for (int i = 0; i < MAX_OFFERS; i++) {
    if (!g_offers[i].used || g_offers[i].is_local) {
      continue;
    }
    printf("  id=%u from %s@%s:%u  %s  (%llu bytes)\n",
           (unsigned)g_offers[i].id,
           g_offers[i].nick,
           inet_ntoa(g_offers[i].host),
           (unsigned)g_offers[i].tcp_port,
           g_offers[i].name,
           (unsigned long long)g_offers[i].size);
    any = 1;
  }
  if (!any) {
    printf("  (none)\n");
  }
  printf("> ");
}

static int udp_send_offer(sock_t udp_sock, const struct sockaddr_in *dest,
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
  return (int)sendto(udp_sock, msg, (int)strlen(msg), 0,
                     (const struct sockaddr *)dest, (socklen_t)sizeof(*dest));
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
      if (v < 1 || v > 65535) return -1;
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

static int serve_file_once(sock_t client) {
  /* Request: "OM2G" + u32(id_be) */
  uint8_t req[8];
  if (sock_recv_all(client, req, (int)sizeof(req)) < 0) {
    return -1;
  }
  if (memcmp(req, "OM2G", 4) != 0) {
    return -1;
  }
  uint32_t id = read_be32(req + 4);

  offer_t *o = offer_find_local(id);
  if (!o) {
    return -1;
  }

  FILE *fp = fopen(o->path, "rb");
  if (!fp) {
    return -1;
  }

  /* The name travels in Shift_JIS; o->name is in local encoding. */
  char name_wire[MAX_TEXT];
  text_local_to_wire(o->name, name_wire, (int)sizeof(name_wire));
  uint16_t name_len = (uint16_t)strlen(name_wire);

  /* Response header, encoded byte by byte (alignment-safe). */
  uint8_t hdr[18];
  memcpy(hdr + 0, "OM2D", 4);
  write_be32(hdr + 4, o->id);
  write_be64(hdr + 8, o->size);
  write_be16(hdr + 16, name_len);

  if (sock_send_all(client, hdr, (int)sizeof(hdr)) < 0) {
    fclose(fp);
    return -1;
  }
  if (sock_send_all(client, name_wire, (int)name_len) < 0) {
    fclose(fp);
    return -1;
  }

  uint8_t buf[1024];
  uint64_t remain = o->size;
  while (remain > 0) {
    size_t chunk = (remain > sizeof(buf)) ? sizeof(buf) : (size_t)remain;
    size_t n = fread(buf, 1, chunk, fp);
    if (n == 0) {
      fclose(fp);
      return -1;
    }
    if (sock_send_all(client, buf, (int)n) < 0) {
      fclose(fp);
      return -1;
    }
    remain -= (uint64_t)n;
  }

  if (fclose(fp) != 0) {
    return -1;
  }
  return 0;
}

static int download_file(const offer_t *o) {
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

  printf("\n[info] connecting to %s:%u ...\n", inet_ntoa(o->host), (unsigned)o->tcp_port);
  if (connect(s, (struct sockaddr *)&addr, (socklen_t)sizeof(addr)) == SOCKET_ERROR) {
    printf("[error] connect failed\n> ");
    sock_close(s);
    return -1;
  }

  uint8_t req[8];
  memcpy(req, "OM2G", 4);
  write_be32(req + 4, o->id);

  if (sock_send_all(s, req, (int)sizeof(req)) < 0) {
    printf("[error] request send failed\n> ");
    sock_close(s);
    return -1;
  }

  uint8_t resp[18];
  if (sock_recv_all(s, resp, (int)sizeof(resp)) < 0) {
    printf("[error] response header recv failed\n> ");
    sock_close(s);
    return -1;
  }
  if (memcmp(resp, "OM2D", 4) != 0) {
    printf("[error] bad response\n> ");
    sock_close(s);
    return -1;
  }

  uint32_t rid = read_be32(resp + 4);
  uint64_t fsize = read_be64(resp + 8);
  uint16_t nlen = read_be16(resp + 16);

  if (rid != o->id || nlen == 0 || nlen > 512) {
    printf("[error] mismatched response\n> ");
    sock_close(s);
    return -1;
  }

  /* The TCP response must agree with the UDP offer. */
  if (fsize != o->size) {
    printf("[error] size mismatch: offer=%llu response=%llu\n> ",
           (unsigned long long)o->size, (unsigned long long)fsize);
    sock_close(s);
    return -1;
  }

  char name_wire[513];
  memset(name_wire, 0, sizeof(name_wire));
  if (sock_recv_all(s, name_wire, (int)nlen) < 0) {
    printf("[error] name recv failed\n> ");
    sock_close(s);
    return -1;
  }
  name_wire[nlen] = '\0';

  /* The name arrives in Shift_JIS; from here on it is a local
     file name and is handled in the local encoding. */
  char name[MAX_TEXT * 2];
  text_wire_to_local(name_wire, name, (int)sizeof(name));

  char safe[520];
  make_safe_filename(name, safe, (int)sizeof(safe));

  /* Build the local names. Never overwrite an existing file: the
     first choice is recv_<name>, then recv_<base>_1<ext>,
     recv_<base>_2<ext>, ... The transfer goes to a temporary file
     first and is renamed only when it completes, so a failed
     transfer never leaves a complete-looking file behind.
     The names must stay valid on Human68k too: a single dot, a
     name part of at most 18 characters and an extension of at
     most 3. Appending the counter or the temporary suffix after
     the extension (recv_<name>.1 / recv_<name>.part) breaks that
     rule whenever the offered name has an extension - verified
     on XEiJ + hfsnet 2026-11-27, where creating
     "recv_winfile.bin.part" failed outright. So the counter goes
     before the extension and the temporary name is
     recv_<base>.prt. */
  char base[520];
  char ext[64];
  {
    const char *dot = strrchr(safe, '.');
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
#if defined(__human68k__)
  /* Keep "recv_" + base + "_99" within the 18-character name
     limit, and the extension within 3 characters (plus the dot).
     Truncate at a character boundary: cutting a Shift_JIS name
     at a fixed byte offset could split a 2-byte character. */
  sjis_truncate(base, 10);
  sjis_truncate(ext, 4);
#endif

  char outname[600];
  {
    int n_try;
    int found = 0;
    for (n_try = 0; n_try < 100 && !found; n_try++) {
      FILE *probe;
      if (n_try == 0) {
        snprintf(outname, sizeof(outname), "recv_%s%s", base, ext);
      } else {
        snprintf(outname, sizeof(outname), "recv_%s_%d%s", base, n_try, ext);
      }
      probe = fopen(outname, "rb");
      if (!probe) {
        found = 1;
      } else {
        fclose(probe);
      }
    }
    if (!found) {
      printf("[error] too many existing files for %s\n> ", safe);
      sock_close(s);
      return -1;
    }
  }

  char partname[640];
  snprintf(partname, sizeof(partname), "recv_%s.prt", base);

  FILE *fp = fopen(partname, "wb");
  if (!fp) {
    printf("[error] cannot open output file: %s\n> ", partname);
    sock_close(s);
    return -1;
  }

  printf("[info] receiving %s (%llu bytes) -> %s\n",
         name, (unsigned long long)fsize, outname);

  uint8_t buf[1024];
  uint64_t remain = fsize;
  uint64_t done = 0;
  int io_failed = 0;
  while (remain > 0) {
    int want = (remain > sizeof(buf)) ? (int)sizeof(buf) : (int)remain;
    int n = (int)recv(s, (char *)buf, (size_t)want, 0);
    if (n <= 0) {
      io_failed = 1;
      break;
    }
    if (fwrite(buf, 1, (size_t)n, fp) != (size_t)n) {
      io_failed = 1;
      break;
    }
    remain -= (uint64_t)n;
    done += (uint64_t)n;

    if ((done & 0xFFFF) == 0 || remain == 0) {
      printf("\r[info] %llu / %llu bytes", (unsigned long long)done, (unsigned long long)fsize);
    }
  }
  if (fclose(fp) != 0) {
    io_failed = 1;
  }
  sock_close(s);

  if (io_failed) {
    remove(partname);
    printf("\n[error] transfer failed; partial file removed\n> ");
    return -1;
  }

  printf("\r[info] %llu / %llu bytes\n", (unsigned long long)done, (unsigned long long)fsize);
  if (rename(partname, outname) != 0) {
    remove(partname);
    printf("[error] cannot rename %s to %s\n> ", partname, outname);
    return -1;
  }
  printf("[info] download complete: %s\n> ", outname);
  return 0;
}

#if !defined(__human68k__)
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
#endif /* !__human68k__ */

static void tcp_server_stop(void) {
  if (g_tcp_listen != INVALID_SOCKET) {
    sock_close(g_tcp_listen);
    g_tcp_listen = INVALID_SOCKET;
  }
}

static void tcp_server_poll_and_serve(void) {
  if (g_tcp_listen == INVALID_SOCKET) {
    return;
  }

#if defined(__human68k__)
  /* The X68000 file server is started on demand inside /send
     (see x68k_wait_and_serve_once). Nothing to do here. */
  return;
#elif defined(_WIN32)
  {
    struct sockaddr_in cli;
    socklen_t cl = (socklen_t)sizeof(cli);
    sock_t c = accept(g_tcp_listen, (struct sockaddr *)&cli, &cl);
    if (c == INVALID_SOCKET) {
      return;
    }
    printf("\n[info] file connection from %s\n", inet_ntoa(cli.sin_addr));
    (void)sock_set_block(c); /* Winsock accept() inherits non-blocking */
    (void)serve_file_once(c);
    sock_close(c);
    printf("> ");
  }
#else
  /* The listen socket is non-blocking, but poll() tells us a
     connection is really pending before we call accept(). */
  {
    struct pollfd pfd;
    pfd.fd = (int)g_tcp_listen;
    pfd.events = POLLIN;
    pfd.revents = 0;
    if (poll(&pfd, 1, 0) <= 0 || !(pfd.revents & POLLIN)) {
      return;
    }
  }
  {
    struct sockaddr_in cli;
    socklen_t cl = (socklen_t)sizeof(cli);
    sock_t c = accept(g_tcp_listen, (struct sockaddr *)&cli, &cl);
    if (c == INVALID_SOCKET) {
      return;
    }
    printf("\n[info] file connection from %s\n", inet_ntoa(cli.sin_addr));
    (void)sock_set_block(c); /* Winsock accept() inherits non-blocking */
    (void)serve_file_once(c);
    sock_close(c);
    printf("> ");
  }
#endif
}

#if defined(__human68k__)
/* X68000 /send serving path.
   The listen socket is created and listening BEFORE the UDP offer is
   sent (a receiver must never connect to a port that is not ready).
   The wait uses poll() on the listen socket - implemented by the
   current elf2x68k libsocket - with a bounded timeout, instead of a
   blocking accept() that would freeze the whole program forever. */
#define X68K_SERVE_WAIT_MS 60000

static int x68k_wait_and_serve_once(sock_t udp_sock,
                                    const struct sockaddr_in *dest,
                                    const char *nick, const char *path,
                                    uint32_t id, uint16_t tcp_port) {
  uint64_t size = 0;
  if (get_file_size_bytes(path, &size) != 0) {
    printf("\n[error] cannot open file: %s\n> ", path);
    return -1;
  }

  sock_t ls = socket(AF_INET, SOCK_STREAM, 0);
  if (ls == INVALID_SOCKET) {
    printf("\n[error] cannot create TCP listen socket\n> ");
    return -1;
  }

  struct sockaddr_in local;
  memset(&local, 0, sizeof(local));
  local.sin_family = AF_INET;
  local.sin_addr.s_addr = htonl(INADDR_ANY);
  local.sin_port = htons(tcp_port);

  if (bind(ls, (struct sockaddr *)&local, (socklen_t)sizeof(local)) == SOCKET_ERROR) {
    sock_close(ls);
    printf("\n[error] bind failed\n> ");
    return -1;
  }
  if (listen(ls, 1) == SOCKET_ERROR) {
    sock_close(ls);
    printf("\n[error] listen failed\n> ");
    return -1;
  }

  /* Only now - with the listener ready - register and send the offer. */
  if (offer_add_local(nick, path, id, tcp_port) != 0) {
    sock_close(ls);
    printf("\n[error] cannot register offer\n> ");
    return -1;
  }
  (void)udp_send_offer(udp_sock, dest, nick, id, tcp_port,
                       file_basename(path), size);
  printf("\n[info] offered file id=%u name=%s size=%llu bytes (tcp %u)\n",
         (unsigned)id, file_basename(path),
         (unsigned long long)size, (unsigned)tcp_port);
  printf("[info] waiting for receiver to connect (up to %d s)...\n",
         X68K_SERVE_WAIT_MS / 1000);

  {
    struct pollfd pfd;
    pfd.fd = (int)ls;
    pfd.events = POLLIN;
    pfd.revents = 0;
    if (poll(&pfd, 1, X68K_SERVE_WAIT_MS) <= 0 || !(pfd.revents & POLLIN)) {
      sock_close(ls);
      printf("[info] no receiver connected in time\n> ");
      return 0;
    }
  }

  {
    struct sockaddr_in cli;
    socklen_t cl = (socklen_t)sizeof(cli);
    sock_t c = accept(ls, (struct sockaddr *)&cli, &cl);
    if (c == INVALID_SOCKET) {
      sock_close(ls);
      printf("[error] accept failed\n> ");
      return -1;
    }
    printf("[info] connected: %s\n", inet_ntoa(cli.sin_addr));
    (void)sock_set_block(c);
    (void)serve_file_once(c);
    sock_close(c);
  }
  sock_close(ls);
  printf("[info] file transfer done\n> ");
  return 0;
}
#endif /* __human68k__ */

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

/* Key-by-key input paths (Windows, X68000) echo locally.
   Returns 1 when a complete line is ready in out, 0 otherwise,
   -2 on Ctrl+C. */
#if defined(_WIN32) || defined(__human68k__)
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
#endif /* _WIN32 || __human68k__ */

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
    int c = _getch();
    int r = input_feed_char(c, out, out_size);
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
/* X68000 non-blocking keyboard input via IOCS _B_KEYSNS/_B_KEYINP.
   Replaces the old blocking fgets() loop, so incoming messages are
   shown while the user is typing. Runtime verification is pending;
   see docs/development.md. */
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

static void handle_user_line(sock_t udp_sock,
                             const struct sockaddr_in *bcast_dest,
                             const char *my_nick,
                             uint16_t tcp_port,
                             const char *line) {
  if (!line || !bcast_dest) {
    return;
  }

  if (strcmp(line, "/help") == 0) {
    printf("Commands:\n  /quit\n  /help\n  /files\n  /send <path>\n  /get <id>\n");
    printf("> ");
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

    uint32_t id = gen_xfer_id();

#if defined(__human68k__)
    /* Listener first, offer second (handled inside). One receiver. */
    (void)x68k_wait_and_serve_once(udp_sock, bcast_dest, my_nick, path, id, tcp_port);
#else
    /* The standing TCP server was started at program startup. If it
       is not running, do not send an offer nobody can download. */
    if (g_tcp_listen == INVALID_SOCKET) {
      printf("\n[error] file server is not running; offer not sent\n> ");
      return;
    }
    if (offer_add_local(my_nick, path, id, tcp_port) != 0) {
      printf("\n[error] cannot open file: %s\n> ", path);
      return;
    }
    {
      offer_t *o = offer_find_local(id);
      (void)udp_send_offer(udp_sock, bcast_dest, my_nick, id, tcp_port, o->name, o->size);
      printf("\n[info] offered file id=%u name=%s size=%llu bytes (tcp %u)\n> ",
             (unsigned)id, o->name, (unsigned long long)o->size, (unsigned)tcp_port);
    }
#endif
    return;
  }

  if (strncmp(line, "/get ", 5) == 0) {
    const char *idstr = line + 5;
    while (*idstr == ' ') idstr++;
    uint32_t id = (uint32_t)strtoul(idstr, NULL, 10);
    offer_t *o = NULL;
    for (int i = 0; i < MAX_OFFERS; i++) {
      if (g_offers[i].used && !g_offers[i].is_local && g_offers[i].id == id) {
        o = &g_offers[i];
        break;
      }
    }
    if (!o) {
      printf("\n[error] unknown offer id=%u\n> ", (unsigned)id);
      return;
    }
    (void)download_file(o);
    return;
  }

  /* Normal chat message. The line is in local encoding; the
     packet carries Shift_JIS. my_nick is already wire format. */
  if (line[0] == '\0') {
    printf("> ");
    return;
  }
  char pkt[MAX_PKT];
  char line_wire[MAX_TEXT];
  text_local_to_wire(line, line_wire, (int)sizeof(line_wire));
  format_chat_packet(pkt, (int)sizeof(pkt), my_nick, line_wire);
  (void)sendto(udp_sock, pkt, (int)strlen(pkt), 0,
               (const struct sockaddr *)bcast_dest, (socklen_t)sizeof(*bcast_dest));
  printf("> ");
}

int main(int argc, char **argv) {
  setvbuf(stdout, NULL, _IONBF, 0);
  setvbuf(stderr, NULL, _IONBF, 0);

  const char *nick = "anon";
  int port = DEFAULT_PORT;
  const char *bcast_ip = "255.255.255.255";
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

  if (port < 1 || port > 65535) {
    fprintf(stderr, "Invalid port number: %d (must be 1-65535)\n", port);
    return 1;
  }
  if (port == 65535) {
    fprintf(stderr, "Invalid port number: %d (file TCP port would overflow)\n", port);
    return 1;
  }

  /* Nickname: converted to the wire format (Shift_JIS) once,
     here. The limit is 1..MAX_NICK-1 bytes on the wire, with no
     '|' at a character boundary (packet separator), no control
     characters, and no broken 2-byte characters. A '|' that is
     the trail byte of a 2-byte character is fine. */
  static char nick_wire[MAX_NICK];
  {
    char nick_conv[MAX_NICK * 2];
    text_local_to_wire(nick, nick_conv, (int)sizeof(nick_conv));
    if (nick_conv[0] == '\0' || strlen(nick_conv) >= MAX_NICK ||
        sjis_check_text(nick_conv, 1) != 0) {
      fprintf(stderr, "Invalid nickname (1-%d bytes in Shift_JIS, no '|')\n",
              MAX_NICK - 1);
      return 1;
    }
    strcpy(nick_wire, nick_conv);
  }

  srand((unsigned)time(NULL));

#if !defined(_WIN32) && !defined(__human68k__)
  /* A disconnected TCP peer must not kill the process with SIGPIPE;
     send() should return an error instead. */
  signal(SIGPIPE, SIG_IGN);
#endif

  if (net_init() != 0) {
    fprintf(stderr, "net_init() failed\n");
    return 1;
  }

  sock_t sock = socket(AF_INET, SOCK_DGRAM, 0);
  if (sock == INVALID_SOCKET) {
    fprintf(stderr, "socket() failed: %s\n", net_last_error_str());
    net_cleanup();
    return 1;
  }

  /* Best-effort socket options (guarded for X68000/libsocket). */
  {
    int yes = 1;
    #ifdef SO_REUSEADDR
      (void)setsockopt(sock, SOL_SOCKET, SO_REUSEADDR, (const char *)&yes, (socklen_t)sizeof(yes));
    #endif
    #ifdef SO_REUSEPORT
      (void)setsockopt(sock, SOL_SOCKET, SO_REUSEPORT, (const char *)&yes, (socklen_t)sizeof(yes));
    #endif
    #ifdef SO_BROADCAST
      (void)setsockopt(sock, SOL_SOCKET, SO_BROADCAST, (const char *)&yes, (socklen_t)sizeof(yes));
    #endif
  }

  /* Bind local UDP port */
  {
    struct sockaddr_in local;
    memset(&local, 0, sizeof(local));
    local.sin_family = AF_INET;
    local.sin_addr.s_addr = htonl(INADDR_ANY);
    local.sin_port = htons((unsigned short)port);

    if (bind(sock, (struct sockaddr *)&local, (socklen_t)sizeof(local)) == SOCKET_ERROR) {
      fprintf(stderr, "bind() failed: %s\n", net_last_error_str());
      sock_close(sock);
      net_cleanup();
      return 1;
    }
  }

  /* Broadcast destination */
  struct sockaddr_in dest;
  memset(&dest, 0, sizeof(dest));
  dest.sin_family = AF_INET;
  dest.sin_port = htons((unsigned short)port);
  {
    uint32_t addr_be = 0;
    if (parse_ipv4(bcast_ip, &addr_be) != 0) {
      fprintf(stderr, "Invalid broadcast IP: %s\n", bcast_ip);
      sock_close(sock);
      net_cleanup();
      return 1;
    }
    dest.sin_addr.s_addr = addr_be;
  }

  (void)sock_set_nonblock(sock); /* also keeps a failed sendto() from
                                    spinning inside libsocket on X68000 */

  uint16_t tcp_port = (uint16_t)(port + 1);

#if !defined(__human68k__)
  if (tcp_server_start(tcp_port) != 0) {
    fprintf(stderr, "Warning: could not start TCP file server on port %u\n", (unsigned)tcp_port);
  }
#endif

  /* Send-once chat mode */
  if (send_once) {
    char pkt[MAX_PKT];
    char send_wire[MAX_TEXT];
    text_local_to_wire(send_once, send_wire, (int)sizeof(send_wire));
    format_chat_packet(pkt, (int)sizeof(pkt), nick_wire, send_wire);
    int sent = (int)sendto(sock, pkt, (int)strlen(pkt), 0,
                           (struct sockaddr *)&dest, (socklen_t)sizeof(dest));
    if (sent < 0) {
      fprintf(stderr, "sendto() failed: %s\n", net_last_error_str());
    }
    sock_close(sock);
    tcp_server_stop();
    net_cleanup();
    return (sent < 0) ? 1 : 0;
  }

  printf("Omni Messenger (omnimsg)\n");
  printf("  nick      : %s\n", nick);
  printf("  udp port  : %d\n", port);
  printf("  broadcast : %s\n", bcast_ip);
  printf("  file TCP  : %u\n", (unsigned)tcp_port);
  printf("\nType a message and press Enter to broadcast.\n");
  printf("Commands: /quit, /help, /files, /send <path>, /get <id>\n\n");

#if !defined(__human68k__)
  int old_stdin_flags = -1;
  (void)stdin_make_nonblock_posix(&old_stdin_flags);
#endif

  printf("> ");

  for (;;) {
    /* Drain pending UDP packets */
    for (;;) {
      char buf[MAX_PKT];
      struct sockaddr_in from;
      int from_len = (int)sizeof(from);

      int n = udp_recvfrom_nb(sock, buf, (int)sizeof(buf) - 1, &from, &from_len);
      if (n < 0) {
        fprintf(stderr, "\nrecvfrom() failed: %s\n", net_last_error_str());
        break;
      }
      if (n == 0) {
        break;
      }
      buf[n] = '\0';

      char from_nick[MAX_NICK];
      char from_text[MAX_TEXT];
      if (parse_chat_packet(buf, from_nick, (int)sizeof(from_nick),
                            from_text, (int)sizeof(from_text)) == 0) {
        /* The packet text is Shift_JIS; display in local encoding. */
        char nick_local[MAX_NICK * 2];
        char text_local[MAX_TEXT * 2];
        text_wire_to_local(from_nick, nick_local, (int)sizeof(nick_local));
        text_wire_to_local(from_text, text_local, (int)sizeof(text_local));
        print_incoming(inet_ntoa(from.sin_addr), nick_local, text_local);
        continue;
      }

      /* File offer? */
      char onick[MAX_NICK];
      char oname[MAX_TEXT];
      uint32_t oid = 0;
      uint16_t otcp = 0;
      uint64_t osz = 0;
      if (parse_offer_msg(buf, onick, (int)sizeof(onick), &oid, &otcp, oname, (int)sizeof(oname), &osz) == 0) {
        char notice[MAX_TEXT * 2 + 128];
        char onick_local[MAX_NICK * 2];
        char oname_local[MAX_TEXT * 2];
        text_wire_to_local(onick, onick_local, (int)sizeof(onick_local));
        text_wire_to_local(oname, oname_local, (int)sizeof(oname_local));
        offer_add_remote(onick_local, from.sin_addr, oid, otcp, oname_local, osz);
        snprintf(notice, sizeof(notice),
                 "file offer from %s: id=%u %s (%llu bytes). Use /get %u",
                 onick_local, (unsigned)oid, oname_local,
                 (unsigned long long)osz, (unsigned)oid);
        print_incoming(inet_ntoa(from.sin_addr), NULL, notice);
        continue;
      }

      /* Unknown packet: show raw */
      print_incoming(inet_ntoa(from.sin_addr), NULL, buf);
    }

    /* Serve one TCP file request if present (non-X68000). */
    tcp_server_poll_and_serve();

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
        handle_user_line(sock, &dest, nick_wire, tcp_port, line);
      }
    }

#if !defined(_WIN32) && !defined(__human68k__)
    /* Wait for the next event with poll() instead of sleeping:
       stdin, the UDP socket and the TCP listen socket. */
    {
      struct pollfd pfds[3];
      int np = 0;
      pfds[np].fd = 0;           pfds[np].events = POLLIN; pfds[np].revents = 0; np++;
      pfds[np].fd = (int)sock;   pfds[np].events = POLLIN; pfds[np].revents = 0; np++;
      if (g_tcp_listen != INVALID_SOCKET) {
        pfds[np].fd = (int)g_tcp_listen; pfds[np].events = POLLIN; pfds[np].revents = 0; np++;
      }
      (void)poll(pfds, (nfds_t)np, 10);
    }
#else
    tiny_sleep_ms(10);
#endif
  }

#if !defined(__human68k__)
  stdin_restore_flags_posix(old_stdin_flags);
#endif

  sock_close(sock);
  tcp_server_stop();
  net_cleanup();
  printf("\nBye.\n");
  return 0;
}
