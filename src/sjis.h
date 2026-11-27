/*
  sjis.h - byte-level Shift_JIS helpers (header-only).

  All text on the wire (nicknames, chat text, file names) is
  Shift_JIS. Two properties of Shift_JIS drive everything here:

    - A 2-byte character is a lead byte (0x81-0x9F, 0xE0-0xFC)
      followed by a trail byte (0x40-0x7E, 0x80-0xFC).
    - The trail-byte range includes ASCII bytes such as '\\'
      (0x5C) and '|' (0x7C). A byte-wise search for those
      characters can therefore match inside a 2-byte character
      and corrupt it (the classic example is U+8868 "hyou",
      0x95 0x5C, whose second byte looks like a backslash).

  So any scan that looks for an ASCII delimiter or separator must
  walk the string character by character with these helpers and
  only test bytes at character boundaries. Bytes below 0x40 can
  never be trail bytes, so control characters are always safe to
  test byte-wise.

  The helpers are purely structural: they do not check that a
  2-byte pair is an assigned character, only that it has the
  lead/trail shape. That is all the parsers need.
*/

#ifndef OMNIMSG_SJIS_H
#define OMNIMSG_SJIS_H

#include <stddef.h>

static inline int sjis_is_lead(unsigned char c) {
  return (c >= 0x81 && c <= 0x9F) || (c >= 0xE0 && c <= 0xFC);
}

static inline int sjis_is_trail(unsigned char c) {
  return (c >= 0x40 && c <= 0x7E) || (c >= 0x80 && c <= 0xFC);
}

/* Length in bytes of the character starting at s: 2 for a
   well-formed lead+trail pair, 1 otherwise (including a lead
   byte at the end of the string or followed by a non-trail). */
static inline int sjis_char_len(const char *s) {
  if (sjis_is_lead((unsigned char)s[0]) && s[1] != '\0' &&
      sjis_is_trail((unsigned char)s[1])) {
    return 2;
  }
  return 1;
}

/* strchr() that never matches a byte inside a 2-byte character. */
static inline const char *sjis_strchr(const char *s, int ch) {
  if (!s) {
    return NULL;
  }
  for (; *s; s += sjis_char_len(s)) {
    if (*s == (char)ch) {
      return s;
    }
  }
  return NULL;
}

/* Length of the field starting at s: bytes up to the next '|'
   at a character boundary (or the terminating NUL). Returns
   the field length; *end_out, if given, points at the '|' or
   at the NUL. */
static inline int sjis_field_len(const char *s, const char **end_out) {
  const char *q = s;
  while (*q && *q != '|') {
    q += sjis_char_len(q);
  }
  if (end_out) {
    *end_out = q;
  }
  return (int)(q - s);
}

/* Check a Shift_JIS string that will travel on the wire: every
   2-byte character must be a complete lead+trail pair, and no
   single-byte character may be a control character. When
   forbid_delim is non-zero, a '|' at a character boundary is
   also rejected (it is the packet field separator). A '|'
   that is the trail byte of a 2-byte character is fine.
   Returns 0 when the string is acceptable, -1 otherwise. */
static inline int sjis_check_text(const char *s, int forbid_delim) {
  const char *p = s;
  if (!p) {
    return -1;
  }
  while (*p) {
    unsigned char c = (unsigned char)*p;
    int n = sjis_char_len(p);
    if (n == 1) {
      if (c < 32 || c == 127) {
        return -1;
      }
      if (sjis_is_lead(c)) {
        return -1; /* lead byte without a valid trail byte */
      }
      if (forbid_delim && c == '|') {
        return -1;
      }
    }
    p += n;
  }
  return 0;
}

/* Truncate s in place to at most max_bytes bytes without
   splitting a 2-byte character. */
static inline void sjis_truncate(char *s, size_t max_bytes) {
  size_t len = 0;
  if (!s) {
    return;
  }
  while (s[len] != '\0' && len < max_bytes) {
    int n = sjis_char_len(s + len);
    if (len + (size_t)n > max_bytes) {
      break;
    }
    len += (size_t)n;
  }
  s[len] = '\0';
}

#endif /* OMNIMSG_SJIS_H */
