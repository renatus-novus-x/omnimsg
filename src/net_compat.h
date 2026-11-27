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

#include <stdint.h>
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
  #include <winsock2.h>
  #include <ws2tcpip.h>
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

  while (in_left > 0) {
    size_t r = iconv(cd, &inp, &in_left, &outp, &out_left);
    if (r != (size_t)-1) {
      break;
    }
    if (errno == E2BIG) {
      break; /* output buffer full: truncate here */
    }
    /* EILSEQ (character not representable) or EINVAL (incomplete
       character at the end of the input): emit one '?' for the
       whole character, skip it, and reset the converter state.
       Skipping byte by byte instead would print one '?' per
       byte of a multi-byte character. */
    if (out_left == 0) {
      break;
    }
    *outp++ = '?';
    out_left--;
    {
      int skip;
      if (from_is_utf8) {
        unsigned char c = (unsigned char)*inp;
        skip = (c >= 0xF0) ? 4 : (c >= 0xE0) ? 3 : (c >= 0xC0) ? 2 : 1;
      } else {
        skip = sjis_char_len(inp);
      }
      if ((size_t)skip > in_left) {
        skip = (int)in_left;
      }
      inp += skip;
      in_left -= (size_t)skip;
    }
    (void)iconv(cd, NULL, NULL, NULL, NULL);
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
