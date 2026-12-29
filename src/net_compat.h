#ifndef NET_COMPAT_H
#define NET_COMPAT_H

/*
  net_compat.h (header-only)
  Small portability layer for sockets across:
    - Windows (Winsock2)
    - POSIX (Linux/macOS)
    - X68000 (elf2x68k + libsocket, Human68k)

  Notes (X68000 / libsocket):
    - errno is not reliable (often EIO for any error). Prefer SO_SOCKERR if needed.
    - setsockopt/getsockopt are driver-specific. Usual POSIX options like SO_BROADCAST may not exist.
    - emulate non-blocking UDP receive by checking SO_SOCKLENRECV via getsockopt.

  Wire format:
    - Use network byte order (big-endian) for binary headers so Intel (little-endian)
      and 68000 (big-endian) interoperate.
*/

/* getifaddrs() (used by net_broadcast_addrs below) needs the
   default feature set under -std=c99 on glibc. */
#if !defined(_WIN32) && !defined(__human68k__) && !defined(_DEFAULT_SOURCE)
  #define _DEFAULT_SOURCE 1
#endif

#include <stdint.h>
#include <stdlib.h>
#include <string.h>
#include <stdio.h>

#include "sjis.h"

#if !defined(_WIN32) && !defined(__human68k__)
  #include <iconv.h>
#endif

#if defined(_WIN32)
  #ifndef WIN32_LEAN_AND_MEAN
    #define WIN32_LEAN_AND_MEAN
  #endif
  #ifndef _WIN32_WINNT
    #define _WIN32_WINNT 0x0600 /* GetAdaptersAddresses + OnLinkPrefixLength */
  #endif
  #include <winsock2.h>
  #include <ws2tcpip.h>
  #include <iphlpapi.h>
  typedef SOCKET sock_t;
#else
  #include <sys/types.h>
  #include <sys/socket.h>
  #include <netinet/in.h>
  #include <arpa/inet.h>
  #include <unistd.h>
  #include <errno.h>
  #if !defined(__human68k__)
    #include <fcntl.h>
    #include <ifaddrs.h>
    #include <net/if.h>
    #include <sys/statvfs.h>
  #else
    #include <x68k/dos.h> /* dos_mep/dos_psp, _dos_getpdb (TI query) */
  #endif
  typedef int sock_t;
#endif

#ifndef INVALID_SOCKET
  #define INVALID_SOCKET (-1)
#endif
#ifndef SOCKET_ERROR
  #define SOCKET_ERROR (-1)
#endif

static inline int net_init(void) {
#if defined(_WIN32)
  WSADATA wsa;
  return (WSAStartup(MAKEWORD(2, 2), &wsa) == 0) ? 0 : -1;
#else
  return 0;
#endif
}

static inline void net_cleanup(void) {
#if defined(_WIN32)
  WSACleanup();
#endif
}

static inline void sock_close(sock_t s) {
#if defined(_WIN32)
  closesocket(s);
#else
  close(s);
#endif
}

static inline int sock_set_nonblock(sock_t s) {
#if defined(_WIN32)
  u_long mode = 1;
  return (ioctlsocket(s, FIONBIO, &mode) == 0) ? 0 : -1;
#else
  #if defined(__human68k__)
    /* This must really set SO_NONBLOCK, not be a no-op: with a
       blocking socket, elf2x68k libsocket's sendto()/send() retries
       forever when the driver reports an error (its
       __socket_handle_send_result() returns "retry" for any socket
       state other than SYN RECEIVED). If the network stack behind
       the driver cannot send at all (e.g. the hfsnet host process is
       down), one chat message hangs the whole application inside
       sendto(). Verified on ix68k + hfsnet 2026-11-27: thousands of
       retried SEND requests for a single message. With SO_NONBLOCK
       set, the same failure returns EIO/EAGAIN immediately. */
    int on = 1;
    return setsockopt(s, SOL_SOCKET, SO_NONBLOCK,
                      (const char *)&on, (socklen_t)sizeof(on)) == 0 ? 0 : -1;
  #else
    int flags = fcntl(s, F_GETFL, 0);
    if (flags < 0) {
      return -1;
    }
    if (fcntl(s, F_SETFL, flags | O_NONBLOCK) < 0) {
      return -1;
    }
    return 0;
  #endif
#endif
}

/* Force a socket back to blocking mode. Needed for accept()ed
   sockets: on Winsock an accepted socket inherits the listening
   socket's non-blocking state (POSIX accept() does not), which makes
   the blocking sock_recv_all()/sock_send_all() fail immediately
   with WSAEWOULDBLOCK. Found by real-machine testing on Windows
   2026-11-27: the Mac client connected, the server accepted, and
   then dropped the connection without sending the response header. */
static inline int sock_set_block(sock_t s) {
#if defined(_WIN32)
  u_long mode = 0;
  return (ioctlsocket(s, FIONBIO, &mode) == 0) ? 0 : -1;
#elif defined(__human68k__)
  int off = 0;
  return setsockopt(s, SOL_SOCKET, SO_NONBLOCK,
                    (const char *)&off, (socklen_t)sizeof(off)) == 0 ? 0 : -1;
#else
  int flags = fcntl(s, F_GETFL, 0);
  if (flags < 0) {
    return -1;
  }
  if (fcntl(s, F_SETFL, flags & ~O_NONBLOCK) < 0) {
    return -1;
  }
  return 0;
#endif
}

/*
  Non-blocking UDP receive helper.

  Returns:
    >0 : bytes received
     0 : no data available (would block)
    -1 : error
*/
static inline int udp_recvfrom_nb(sock_t s,
                                  void *buf,
                                  int buf_size,
                                  struct sockaddr_in *from,
                                  int *from_len) {
  if (!buf || buf_size <= 0 || !from || !from_len) {
    return -1;
  }

#if defined(__human68k__)
  /* X68000 / Human68k / elf2x68k libsocket:
     emulate non-blocking receive by checking SO_SOCKLENRECV. */
  {
    int avail = 0;
    socklen_t optlen = (socklen_t)sizeof(avail);
    if (getsockopt(s, 0, SO_SOCKLENRECV, &avail, &optlen) != 0) {
      return 0;
    }
    if (avail <= 0) {
      return 0;
    }
  }
  {
    socklen_t sl = (socklen_t)(*from_len);
    int n = (int)recvfrom(s, buf, (size_t)buf_size, 0,
                          (struct sockaddr *)from, &sl);
    if (n <= 0) {
      return -1;
    }
    *from_len = (int)sl;
    return n;
  }
#else
  {
    socklen_t sl = (socklen_t)(*from_len);
    int n = (int)recvfrom(s, buf, (size_t)buf_size, 0,
                          (struct sockaddr *)from, &sl);
    if (n < 0) {
#if defined(_WIN32)
      int err = WSAGetLastError();
      if (err == WSAEWOULDBLOCK) {
        return 0;
      }
      return -1;
#else
      if (errno == EWOULDBLOCK || errno == EAGAIN) {
        return 0;
      }
      return -1;
#endif
    }
    if (n == 0) {
      return 0;
    }
    *from_len = (int)sl;
    return n;
  }
#endif
}

/* True when the last socket call failed only because it would
   block (non-blocking socket, no data / no send room yet).
   Never true on X68000: the Keisoku Giken stack reports every
   error as EIO, so would-block cannot be distinguished there;
   the transfer state machine that relies on this is desktop
   only. */
static inline int sock_would_block(void) {
#if defined(_WIN32)
  return WSAGetLastError() == WSAEWOULDBLOCK;
#elif defined(__human68k__)
  return 0;
#else
  return errno == EWOULDBLOCK || errno == EAGAIN;
#endif
}

/* True when a non-blocking connect() is still in progress
   (completion is then reported by the socket becoming
   writable; check SO_ERROR for the outcome). */
static inline int sock_connect_pending(void) {
#if defined(_WIN32)
  return WSAGetLastError() == WSAEWOULDBLOCK;
#elif defined(__human68k__)
  return 0;
#else
  return errno == EINPROGRESS;
#endif
}

/* Free bytes available to this process on the volume holding
   the current directory (where received files land).
   Returns 0 and stores the count on success, -1 when the
   platform cannot report it; callers then proceed without
   the check, as before. */
static inline int omni_disk_free_bytes(uint64_t *out) {
#if defined(_WIN32)
  ULARGE_INTEGER avail;
  if (!GetDiskFreeSpaceExA(".", &avail, NULL, NULL)) {
    return -1;
  }
  *out = (uint64_t)avail.QuadPart;
  return 0;
#elif defined(__human68k__)
  /* Human68k _DSKFRE (drive 0 = current drive; the same DOS
     call is available under SX-Window). free/max are cluster
     counts, sec is sectors per cluster, byte bytes per
     sector. */
  struct dos_freeinf fi;
  if (_dos_dskfre(0, &fi) < 0) {
    return -1;
  }
  *out = (uint64_t)fi.free * (uint64_t)fi.sec * (uint64_t)fi.byte;
  return 0;
#else
  struct statvfs st;
  uint64_t unit;
  if (statvfs(".", &st) != 0) {
    return -1;
  }
  unit = st.f_frsize ? (uint64_t)st.f_frsize : (uint64_t)st.f_bsize;
  *out = (uint64_t)st.f_bavail * unit;
  return 0;
#endif
}

static inline const char *net_last_error_str(void) {
#if defined(_WIN32)
  static char buf[64];
  int err = WSAGetLastError();
  snprintf(buf, sizeof(buf), "winsock error %d", err);
  return buf;
#else
  return strerror(errno);
#endif
}

/* ---------- 64-bit byte order helpers ----------
   Named omni_* on purpose: some system headers (notably macOS
   <sys/_endian.h>) define htonll/ntohll as macros, which breaks a
   plain function definition with those names. The wire code itself
   uses the byte-wise helpers in net_serialize.h. */

static inline uint64_t bswap64_u(uint64_t x) {
  return ((x & 0x00000000000000FFULL) << 56) |
         ((x & 0x000000000000FF00ULL) << 40) |
         ((x & 0x0000000000FF0000ULL) << 24) |
         ((x & 0x00000000FF000000ULL) <<  8) |
         ((x & 0x000000FF00000000ULL) >>  8) |
         ((x & 0x0000FF0000000000ULL) >> 24) |
         ((x & 0x00FF000000000000ULL) >> 40) |
         ((x & 0xFF00000000000000ULL) >> 56);
}

static inline uint64_t omni_hton64(uint64_t x) {
  return (htonl(1) == 1) ? x : bswap64_u(x);
}

static inline uint64_t omni_ntoh64(uint64_t x) {
  return (ntohl(1) == 1) ? x : bswap64_u(x);
}

/* ---------- full send/recv helpers (blocking) ---------- */

static inline int sock_send_all(sock_t s, const void *buf, int len) {
  const uint8_t *p = (const uint8_t *)buf;
  int sent_total = 0;
  while (sent_total < len) {
    int n = (int)send(s, (const char *)(p + sent_total), (size_t)(len - sent_total), 0);
    if (n <= 0) {
      return -1;
    }
    sent_total += n;
  }
  return sent_total;
}

static inline int sock_recv_all(sock_t s, void *buf, int len) {
  uint8_t *p = (uint8_t *)buf;
  int recvd_total = 0;
  while (recvd_total < len) {
    int n = (int)recv(s, (char *)(p + recvd_total), (size_t)(len - recvd_total), 0);
    if (n <= 0) {
      return -1;
    }
    recvd_total += n;
  }
  return recvd_total;
}

/* ---------- text encoding conversion ----------
   All text on the wire (nicknames, chat text, file names) is
   Shift_JIS. What "local" text means depends on the console:

     - X68000 (Human68k): the console is Shift_JIS already.
     - Windows: a Japanese Windows console runs code page 932,
       which is Shift_JIS for practical purposes.
     - macOS / Linux: the terminal is UTF-8, so text is converted
       with iconv (part of the system C library on both) at the
       boundary between the console and the wire.

   On Windows and X68000 the conversions below are plain copies.
   On POSIX, characters that Shift_JIS cannot represent are
   replaced with '?', and the output is truncated at a character
   boundary when it does not fit. */

#if !defined(_WIN32) && !defined(__human68k__)
/* Length in bytes of the UTF-8 character starting at s, with
   `remaining` bytes left in the input. Continuation bytes are
   validated: a lead byte not followed by proper continuation
   bytes counts as a 1-byte character, so each stray byte is
   replaced by a single '?' and the bytes after it are examined
   on their own. A truncated character at the end of the input
   counts as one character covering all remaining bytes. */
static inline int utf8_char_len(const char *s, size_t remaining) {
  unsigned char c = (unsigned char)s[0];
  int len;
  int i;

  if (c < 0x80) {
    return 1;
  }
  if (c >= 0xF0) {
    len = 4;
  } else if (c >= 0xE0) {
    len = 3;
  } else if (c >= 0xC0) {
    len = 2;
  } else {
    return 1; /* continuation byte in lead position */
  }
  if ((size_t)len > remaining) {
    return (int)remaining;
  }
  for (i = 1; i < len; i++) {
    if (((unsigned char)s[i] & 0xC0) != 0x80) {
      return 1;
    }
  }
  return len;
}

static inline int text_convert_iconv(const char *from_enc, const char *to_enc,
                                     int from_is_utf8,
                                     const char *in, char *out, int out_size) {
  char tmp[1024];
  char *inp;
  size_t in_left;
  char *outp;
  size_t out_left;
  iconv_t cd;

  if (!in) {
    in = "";
  }
  if (!out || out_size <= 0) {
    return -1;
  }
  out[0] = '\0';

  cd = iconv_open(to_enc, from_enc);
  if (cd == (iconv_t)-1) {
    /* No converter available: fall back to a plain copy so ASCII
       text keeps working. */
    snprintf(out, (size_t)out_size, "%s", in);
    return 0;
  }

  snprintf(tmp, sizeof(tmp), "%s", in); /* iconv wants a char* */
  inp = tmp;
  in_left = strlen(tmp);
  outp = out;
  out_left = (size_t)out_size - 1;

  /* Convert one character at a time, so that the '?'
     substitution is a property of this code and not of the
     libc iconv. A single streaming conversion cannot
     guarantee it: implementations disagree on how a
     character the target encoding cannot represent is
     reported. glibc stops with EILSEQ and leaves the input
     pointer on the character. NetBSD's Citrus iconv instead
     substitutes the geta mark (U+3013) itself and returns
     success, reporting the substitution only in the return
     value - the count of non-reversible conversions
     (measured on NetBSD 11.1: converting U+1F600 to
     Shift_JIS returns 1 and produces the geta bytes).
     Here the character boundaries come from our own length
     functions, each character is converted in isolation,
     and a character counts as converted only when iconv
     reports zero non-reversible conversions and consumes
     the whole character. Anything else - an error return,
     a nonzero conversion count, or input left over -
     discards whatever the converter produced for that
     character and emits one '?'. Skipping byte by byte
     instead would print one '?' per byte of a multi-byte
     character. */
  while (in_left > 0) {
    int clen;
    char *cin;
    size_t cin_left;
    char *cout;
    size_t cout_left;
    size_t r;

    if (from_is_utf8) {
      clen = utf8_char_len(inp, in_left);
    } else {
      clen = sjis_char_len(inp);
    }
    if (clen < 1) {
      clen = 1;
    }
    if ((size_t)clen > in_left) {
      clen = (int)in_left;
    }

    cin = inp;
    cin_left = (size_t)clen;
    cout = outp;
    cout_left = out_left;
    r = iconv(cd, &cin, &cin_left, &cout, &cout_left);
    if (r == 0 && cin_left == 0) {
      /* Whole character converted reversibly: keep its
         output. (r > 0 means the converter substituted
         something it could not represent; see above.) */
      outp = cout;
      out_left = cout_left;
    } else if (r == (size_t)-1 && errno == E2BIG) {
      break; /* does not fit: truncate at this boundary */
    } else {
      /* Not representable, or invalid: emit one '?'. The
         partial output above is dropped by not advancing
         outp / out_left. */
      if (out_left == 0) {
        break;
      }
      *outp++ = '?';
      out_left--;
      (void)iconv(cd, NULL, NULL, NULL, NULL); /* reset state */
    }
    inp += clen;
    in_left -= (size_t)clen;
  }
  iconv_close(cd);
  *outp = '\0';
  return 0;
}
#endif /* POSIX text conversion */

static inline int text_local_to_wire(const char *in, char *out, int out_size) {
#if defined(_WIN32) || defined(__human68k__)
  if (!in) {
    in = "";
  }
  if (!out || out_size <= 0) {
    return -1;
  }
  snprintf(out, (size_t)out_size, "%s", in);
  return 0;
#else
  return text_convert_iconv("UTF-8", "SHIFT_JIS", 1, in, out, out_size);
#endif
}

static inline int text_wire_to_local(const char *in, char *out, int out_size) {
#if defined(_WIN32) || defined(__human68k__)
  if (!in) {
    in = "";
  }
  if (!out || out_size <= 0) {
    return -1;
  }
  snprintf(out, (size_t)out_size, "%s", in);
  return 0;
#else
  return text_convert_iconv("SHIFT_JIS", "UTF-8", 0, in, out, out_size);
#endif
}

/* Truncate a local-encoding string in place to at most max_bytes
   bytes without splitting a character. The local encoding is
   Shift_JIS on Windows / X68000 and UTF-8 on POSIX hosts. */
/* ---------- broadcast destination discovery ----------
   The core sends OM0/OM1/OM2O to the subnet-directed broadcast
   address of every local interface (see docs/protocol.md,
   "Broadcast addressing"). The directed address is the
   interface address with all host bits set, e.g. 192.168.11.255
   on 192.168.11.0/24. The limited broadcast 255.255.255.255 is
   NOT equivalent in practice: the X68000 TCPPACK stack
   (INETD.X) does not treat it as a broadcast address at all and
   silently drops such packets (measured 2026-11-29). */

#if defined(__human68k__)
/* TCPPACK's driver interface ("TI") can report the interface
 * list, including each interface's own broadcast address -- the
 * only way to learn the real netmask under the resident stack,
 * since libsocket cannot. The entry point is found the way
 * TCPPACK's own network library does it: walk the DOS memory
 * chain for the resident block whose program area starts with
 * "TCP/IP"; the entry point is 8 bytes in. Calling convention:
 * D0 = function code (6 = get_iface_list), A0 = argument (NULL),
 * result in D0. The iface record layout mirrors TCPPACK's
 * network.h (address fields at offsets 52/56/60); every
 * candidate entry is validated with the invariant
 * broadcast == ip | ~mask before it is trusted, and every
 * pointer is range-checked before it is followed, so a stack
 * without this call simply yields "not found". Verified against
 * INETD.X 1.20 (pix68k) 2026-11-29: it reported
 * 192.168.11.21 / 255.255.255.0 / 192.168.11.255. */
struct omni_ti_iface {
  struct omni_ti_iface *next; /* 0 */
  char *name;                 /* 4 */
  void *funcs[10];            /* 8..47 */
  int mtu;                    /* 48 */
  uint32_t my_ip_addr;        /* 52 */
  uint32_t net_mask;          /* 56 */
  uint32_t broad_cast;        /* 60 */
};

static inline void *omni_ti_find_entry(void) {
  struct dos_psp *psp = _dos_getpdb();
  char *cur = (char *)psp - sizeof(struct dos_mep);
  int i;
  for (i = 0; i < 1024 && cur; i++) {
    struct dos_mep *mep = (struct dos_mep *)cur;
    void *prev = mep->prev_mp;
    if (((unsigned long)mep->parent_mp & 0xff000000UL) ==
        0xff000000UL) {
      const char *prog =
          cur + sizeof(struct dos_mep) + sizeof(struct dos_psp);
      if (memcmp(prog, "TCP/IP", 6) == 0) {
        return (void *)(prog + 8);
      }
    }
    if (!prev || (char *)prev >= cur ||
        (unsigned long)prev < 0x2000UL) {
      break;
    }
    cur = (char *)prev;
  }
  return NULL;
}

static inline long omni_ti_call(void *entry, long code, void *arg) {
  /* The arguments must reach the driver in D0/A0 with the entry
   * in A1. Bind them to those registers explicitly: moving them
   * inside the asm template is unsafe, because the compiler may
   * keep an operand in a register the template writes first
   * (observed in the wild: entry held in D0 was overwritten by
   * the function code, and the call jumped to address 6). */
  register long d0v __asm__("d0") = code;
  register void *a0v __asm__("a0") = arg;
  register void *a1v __asm__("a1") = entry;
  __asm__ volatile("jsr (%%a1)"
                   : "+d"(d0v)
                   : "a"(a0v), "a"(a1v)
                   : "d1", "d2", "a2", "memory");
  return d0v;
}

/* Fill out[] (s_addr values, network byte order) from the TI
 * interface list. Returns the count (0 = unavailable). */
static inline int omni_ti_broadcast_addrs(uint32_t *out, int max) {
  void *entry = omni_ti_find_entry();
  long top;
  struct omni_ti_iface *it;
  int n = 0, guard = 0;
  if (!entry) {
    return 0;
  }
  top = omni_ti_call(entry, 6 /* _TI_get_iface_list */, NULL);
  if (top == 0 || top == -1 || (top & 1) ||
      (unsigned long)top >= 0xC00000UL) {
    return 0;
  }
  for (it = (struct omni_ti_iface *)top; it && guard < 16;
       guard++) {
    uint32_t ip, mask, bcast;
    memcpy(&ip, &it->my_ip_addr, 4);
    memcpy(&mask, &it->net_mask, 4);
    memcpy(&bcast, &it->broad_cast, 4);
    if (ip != 0 && bcast != 0 && (ip >> 24) != 127 &&
        (ip | ~mask) == bcast) {
      int dup = 0, i;
      for (i = 0; i < n; i++) {
        if (out[i] == bcast) {
          dup = 1;
          break;
        }
      }
      if (!dup && n < max) {
        out[n++] = bcast;
      }
    }
    if (!it->next) {
      break;
    }
    if (((unsigned long)it->next & 1) ||
        (unsigned long)it->next >= 0xC00000UL || it->next == it) {
      break;
    }
    it = it->next;
  }
  return n;
}

/* Fill out[] with the local interface addresses themselves
 * (s_addr values, network byte order) from the TI interface
 * list, validated the same way as omni_ti_broadcast_addrs().
 * Returns the count (0 = unavailable). */
static inline int omni_ti_local_addrs(uint32_t *out, int max) {
  void *entry = omni_ti_find_entry();
  long top;
  struct omni_ti_iface *it;
  int n = 0, guard = 0;
  if (!entry) {
    return 0;
  }
  top = omni_ti_call(entry, 6 /* _TI_get_iface_list */, NULL);
  if (top == 0 || top == -1 || (top & 1) ||
      (unsigned long)top >= 0xC00000UL) {
    return 0;
  }
  for (it = (struct omni_ti_iface *)top; it && guard < 16;
       guard++) {
    uint32_t ip, mask, bcast;
    memcpy(&ip, &it->my_ip_addr, 4);
    memcpy(&mask, &it->net_mask, 4);
    memcpy(&bcast, &it->broad_cast, 4);
    if (ip != 0 && bcast != 0 && (ip >> 24) != 127 &&
        (ip | ~mask) == bcast) {
      int dup = 0, i;
      for (i = 0; i < n; i++) {
        if (out[i] == ip) {
          dup = 1;
          break;
        }
      }
      if (!dup && n < max) {
        out[n++] = ip;
      }
    }
    if (!it->next) {
      break;
    }
    if (((unsigned long)it->next & 1) ||
        (unsigned long)it->next >= 0xC00000UL || it->next == it) {
      break;
    }
    it = it->next;
  }
  return n;
}
#endif /* __human68k__ */

/* Directed broadcast for a host-order IPv4 address and prefix
   length (clamped to 0..32), in host order. */
static inline uint32_t omni_directed_broadcast(uint32_t ip_host_order,
                                               int prefix_len) {
  uint32_t mask;
  if (prefix_len <= 0) {
    return 0xFFFFFFFFu;
  }
  if (prefix_len >= 32) {
    return ip_host_order;
  }
  mask = 0xFFFFFFFFu << (32 - prefix_len);
  return ip_host_order | ~mask;
}

#define OMNI_MAX_BCAST_ADDRS 8

/* Fill out[] with the subnet-directed broadcast addresses of
   the local interfaces (each entry a struct in_addr s_addr,
   network byte order) and return how many were found; 0 means
   "could not determine any" and the caller falls back to
   255.255.255.255. Duplicates are not removed here; the
   caller dedupes. Interfaces that are down, loopback or have
   no broadcast address are skipped. */
static inline int net_broadcast_addrs(uint32_t *out, int max) {
  if (!out || max <= 0) {
    return 0;
  }
#if defined(_WIN32)
  {
    ULONG len = 16 * 1024;
    IP_ADAPTER_ADDRESSES *buf = (IP_ADAPTER_ADDRESSES *)malloc(len);
    IP_ADAPTER_ADDRESSES *a;
    ULONG rc;
    int n = 0;
    if (!buf) {
      return 0;
    }
    rc = GetAdaptersAddresses(AF_INET,
                              GAA_FLAG_SKIP_ANYCAST |
                              GAA_FLAG_SKIP_MULTICAST |
                              GAA_FLAG_SKIP_DNS_SERVER,
                              NULL, buf, &len);
    if (rc == ERROR_BUFFER_OVERFLOW) {
      free(buf);
      buf = (IP_ADAPTER_ADDRESSES *)malloc(len);
      if (!buf) {
        return 0;
      }
      rc = GetAdaptersAddresses(AF_INET,
                                GAA_FLAG_SKIP_ANYCAST |
                                GAA_FLAG_SKIP_MULTICAST |
                                GAA_FLAG_SKIP_DNS_SERVER,
                                NULL, buf, &len);
    }
    if (rc != NO_ERROR) {
      free(buf);
      return 0;
    }
    for (a = buf; a && n < max; a = a->Next) {
      IP_ADAPTER_UNICAST_ADDRESS *u;
      if (a->OperStatus != IfOperStatusUp) {
        continue;
      }
      if (a->IfType == IF_TYPE_SOFTWARE_LOOPBACK) {
        continue;
      }
      for (u = a->FirstUnicastAddress; u && n < max; u = u->Next) {
        struct sockaddr_in *sin;
        uint32_t ip_host;
        if (!u->Address.lpSockaddr ||
            u->Address.lpSockaddr->sa_family != AF_INET) {
          continue;
        }
        sin = (struct sockaddr_in *)u->Address.lpSockaddr;
        ip_host = ntohl(sin->sin_addr.s_addr);
        if (ip_host == 0) {
          continue;
        }
        out[n++] = htonl(omni_directed_broadcast(
            ip_host, (int)u->OnLinkPrefixLength));
      }
    }
    free(buf);
    return n;
  }
#elif defined(__human68k__)
  {
    /* Preferred: ask the stack itself via TI get_iface_list
       (above); it returns the driver's own broadcast address.
       Fallback for stacks without a usable TI answer: learn
       the local IP from a throwaway UDP socket (connect()
       sends nothing; getsockname() then reports the interface
       address for that route) and derive the directed
       broadcast with a /24 assumption. Note the fallback
       cannot work under INETD.X, whose getsockname() only
       reports addresses for bound sockets -- hence the TI
       route first. (The core's display-address probes avoid
       getsockname() entirely for the same reason; see
       own_primary_addr() in omni_core.c.) */
    int tn = omni_ti_broadcast_addrs(out, max);
    if (tn > 0) {
      return tn;
    }
    sock_t probe = socket(AF_INET, SOCK_DGRAM, 0);
    struct sockaddr_in dest;
    struct sockaddr_in me;
    socklen_t me_len;
    const unsigned char *b;
    uint32_t ip_host;
    if (probe == INVALID_SOCKET) {
      return 0;
    }
    memset(&dest, 0, sizeof(dest));
    dest.sin_family = AF_INET;
    dest.sin_port = htons(24250);
    {
      unsigned char *db = (unsigned char *)&dest.sin_addr.s_addr;
      db[0] = db[1] = db[2] = db[3] = 0xFF; /* 255.255.255.255 */
    }
    memset(&me, 0, sizeof(me));
    me_len = (socklen_t)sizeof(me);
    if (connect(probe, (struct sockaddr *)&dest,
                (socklen_t)sizeof(dest)) != 0 ||
        getsockname(probe, (struct sockaddr *)&me, &me_len) != 0) {
      sock_close(probe);
      return 0;
    }
    sock_close(probe);
    b = (const unsigned char *)&me.sin_addr.s_addr;
    if ((b[0] | b[1] | b[2] | b[3]) == 0) {
      return 0;
    }
    ip_host = ((uint32_t)b[0] << 24) | ((uint32_t)b[1] << 16) |
              ((uint32_t)b[2] << 8) | (uint32_t)b[3];
    out[0] = htonl(omni_directed_broadcast(ip_host, 24));
    return 1;
  }
#else
  {
    struct ifaddrs *list = NULL;
    struct ifaddrs *it;
    int n = 0;
    if (getifaddrs(&list) != 0) {
      return 0;
    }
    for (it = list; it && n < max; it = it->ifa_next) {
      if (!it->ifa_addr || it->ifa_addr->sa_family != AF_INET) {
        continue;
      }
      if (!(it->ifa_flags & IFF_UP)) {
        continue;
      }
      if (it->ifa_flags & IFF_LOOPBACK) {
        continue;
      }
      if (!(it->ifa_flags & IFF_BROADCAST) || !it->ifa_broadaddr) {
        continue;
      }
      out[n++] = ((struct sockaddr_in *)it->ifa_broadaddr)
                     ->sin_addr.s_addr;
    }
    freeifaddrs(list);
    return n;
  }
#endif
}

/* First local IPv4 address (s_addr, network byte order) of
   this machine, or 0 when none can be determined. A fallback
   for display purposes (the member list's self entry) when
   the route-based probe in sock_local_ip_toward() finds
   nothing. X68000: the first entry of the TI interface list.
   Windows: the first unicast address of the first up,
   non-loopback adapter. POSIX: the first up, non-loopback
   getifaddrs() entry. */
static inline uint32_t sock_first_local_ip(void) {
#if defined(__human68k__)
  uint32_t addrs[4];
  int n = omni_ti_local_addrs(addrs, 4);
  return (n > 0) ? addrs[0] : 0;
#elif defined(_WIN32)
  ULONG len = 16 * 1024;
  IP_ADAPTER_ADDRESSES *buf = (IP_ADAPTER_ADDRESSES *)malloc(len);
  IP_ADAPTER_ADDRESSES *a;
  ULONG rc;
  uint32_t result = 0;
  if (!buf) {
    return 0;
  }
  rc = GetAdaptersAddresses(AF_INET,
                            GAA_FLAG_SKIP_ANYCAST |
                            GAA_FLAG_SKIP_MULTICAST |
                            GAA_FLAG_SKIP_DNS_SERVER,
                            NULL, buf, &len);
  if (rc == ERROR_BUFFER_OVERFLOW) {
    free(buf);
    buf = (IP_ADAPTER_ADDRESSES *)malloc(len);
    if (!buf) {
      return 0;
    }
    rc = GetAdaptersAddresses(AF_INET,
                              GAA_FLAG_SKIP_ANYCAST |
                              GAA_FLAG_SKIP_MULTICAST |
                              GAA_FLAG_SKIP_DNS_SERVER,
                              NULL, buf, &len);
  }
  if (rc != NO_ERROR) {
    free(buf);
    return 0;
  }
  for (a = buf; a && result == 0; a = a->Next) {
    IP_ADAPTER_UNICAST_ADDRESS *u;
    if (a->OperStatus != IfOperStatusUp) {
      continue;
    }
    if (a->IfType == IF_TYPE_SOFTWARE_LOOPBACK) {
      continue;
    }
    for (u = a->FirstUnicastAddress; u; u = u->Next) {
      struct sockaddr_in *sin;
      if (!u->Address.lpSockaddr ||
          u->Address.lpSockaddr->sa_family != AF_INET) {
        continue;
      }
      sin = (struct sockaddr_in *)u->Address.lpSockaddr;
      if (sin->sin_addr.s_addr != 0) {
        result = sin->sin_addr.s_addr;
        break;
      }
    }
  }
  free(buf);
  return result;
#else
  struct ifaddrs *list = NULL;
  struct ifaddrs *it;
  uint32_t result = 0;
  if (getifaddrs(&list) != 0) {
    return 0;
  }
  for (it = list; it; it = it->ifa_next) {
    if (!it->ifa_addr || it->ifa_addr->sa_family != AF_INET) {
      continue;
    }
    if (!(it->ifa_flags & IFF_UP)) {
      continue;
    }
    if (it->ifa_flags & IFF_LOOPBACK) {
      continue;
    }
    result = ((struct sockaddr_in *)it->ifa_addr)->sin_addr.s_addr;
    if (result != 0) {
      break;
    }
  }
  freeifaddrs(list);
  return result;
#endif
}

/* Local IPv4 address (s_addr, network byte order) used to talk
   to the peer at dst_ip (dotted string); 0 when it cannot be
   determined. The demo driver uses it to pick the initiator /
   responder role. Desktop stacks: a throwaway UDP connect() +
   getsockname() probe (connect() on a datagram socket sends
   nothing). X68000: the TI interface list, because under INETD.X
   getsockname() only reports addresses for bound sockets. */
static inline uint32_t sock_local_ip_toward(const char *dst_ip) {
#if defined(__human68k__)
  uint32_t addrs[4];
  int n;
  (void)dst_ip;
  n = omni_ti_local_addrs(addrs, 4);
  return (n > 0) ? addrs[0] : 0;
#else
  sock_t probe;
  struct sockaddr_in dest;
  struct sockaddr_in me;
  socklen_t me_len;
  uint32_t result = 0;
  if (!dst_ip) {
    return 0;
  }
  probe = socket(AF_INET, SOCK_DGRAM, 0);
  if (probe == INVALID_SOCKET) {
    return 0;
  }
  memset(&dest, 0, sizeof(dest));
  dest.sin_family = AF_INET;
  dest.sin_port = htons(24250);
  if (inet_pton(AF_INET, dst_ip, &dest.sin_addr) != 1) {
    sock_close(probe);
    return 0;
  }
  memset(&me, 0, sizeof(me));
  me_len = (socklen_t)sizeof(me);
  if (connect(probe, (struct sockaddr *)&dest,
              (socklen_t)sizeof(dest)) == 0 &&
      getsockname(probe, (struct sockaddr *)&me, &me_len) == 0) {
    result = me.sin_addr.s_addr;
  }
  sock_close(probe);
  return result;
#endif
}

/* 1 when ip (s_addr, network byte order) is one of this
   machine's own interface addresses. A multi-homed machine
   hears its own broadcasts on its other interfaces and can
   register itself as a peer; the demo driver uses this to skip
   such entries. Desktop: the source address chosen for a
   datagram to a local destination is that destination itself.
   X68000: membership in the TI interface list. */
static inline int sock_is_local_ip(uint32_t ip) {
#if defined(__human68k__)
  uint32_t addrs[4];
  int n = omni_ti_local_addrs(addrs, 4);
  int i;
  for (i = 0; i < n; i++) {
    if (addrs[i] == ip) {
      return 1;
    }
  }
  return 0;
#else
  char dotted[16];
  const unsigned char *b = (const unsigned char *)&ip;
  snprintf(dotted, sizeof(dotted), "%u.%u.%u.%u", b[0], b[1], b[2],
           b[3]);
  return sock_local_ip_toward(dotted) == ip;
#endif
}

static inline void text_truncate_local(char *s, int max_bytes) {
  if (!s || max_bytes < 0) {
    return;
  }
#if defined(_WIN32) || defined(__human68k__)
  sjis_truncate(s, (size_t)max_bytes);
#else
  {
    size_t len = strlen(s);
    size_t cut;
    if ((int)len <= max_bytes) {
      return;
    }
    cut = (size_t)max_bytes;
    while (cut > 0 && ((unsigned char)s[cut] & 0xC0) == 0x80) {
      cut--; /* back off to the start of the split sequence */
    }
    s[cut] = '\0';
  }
#endif
}

#endif /* NET_COMPAT_H */
