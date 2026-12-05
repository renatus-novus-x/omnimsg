/*
  recv_name.h - local file naming for received files (header-only).

  When a download completes, the core stores it under a fresh
  local name derived from the offered name; it never overwrites
  an existing file. Two naming schemes exist:

    - The long scheme (desktop platforms) is built inline in
      omni_core.c: recv_<name>, then recv_<base>_1<ext>,
      recv_<base>_2<ext>, ... up to _99.

    - The 8.3 scheme in this header is used on X68000 builds
      (Human68k). A volume that truncates names to 8.3 (an
      8.3-format floppy image, real DOS media) collapses every
      long-scheme candidate whose first 8 characters agree onto
      one single name: once RECV_WIN.TXT exists, all 100
      candidates for WINSEND2.TXT (recv_WINSEND2.TXT,
      recv_WINSEND2_1.TXT, ...) truncate to RECV_WIN.TXT, every
      existence probe hits that one file, and the download
      fails with "too many existing files" - after the data has
      already arrived (seen live on the ix68k + hfsnet rig,
      2026-11-30). The core's Human68k naming used to assume
      names longer than the standard 8.3 form, with the counter
      placed after character 8 - exactly beyond the 8.3
      truncation point.

  So on X68000 the candidates are generated in 8.3 form from
  the start:

      R<stem><NN><ext>        NN = 00..99, always present

    - 'R' marks the file as a received one and keeps received
      files together in a directory listing.
    - <stem> is the offered name's base part truncated to
      5 bytes, so the original name stays as recognisable as
      the 8-character budget permits.
    - The two-digit counter sits INSIDE the 8 base characters
      and is present in every candidate, so the layout is
      uniform and all 100 candidates are pairwise distinct by
      construction; no truncation can ever merge two of them.
    - <ext> is the original extension: a dot plus at most
      3 bytes.

  The in-progress temporary file is R<stem>.PRT.

  Splitting and truncation are Shift_JIS aware (sjis.h): a
  2-byte character is never split, and a '.' is only
  recognised at a character boundary. ('.' itself, 0x2E, can
  never be a trail byte - trail bytes are 0x40 and above -
  but the split walks characters anyway so the rule is
  explicit rather than incidental.) Inside the stem and the
  extension, '.' and ' ' become '_': an 8.3 name part holds
  neither a second dot nor spaces.
*/

#ifndef OMNIMSG_RECV_NAME_H
#define OMNIMSG_RECV_NAME_H

#include <stddef.h>
#include <stdio.h>

#include "sjis.h"

/* Byte budget for the stem inside the 8-character base:
   'R' (1) + stem (5) + counter (2) = 8. */
#define RECV_NAME_83_STEM_BYTES 5

/* Pointer to the last '.' at a character boundary in s, or
   NULL when there is none. */
static inline const char *recv_name_last_dot(const char *s) {
  const char *last = NULL;
  if (!s) {
    return NULL;
  }
  for (; *s; s += sjis_char_len(s)) {
    if (*s == '.') {
      last = s;
    }
  }
  return last;
}

/* Extract the 8.3 stem from a base name: at most
   RECV_NAME_83_STEM_BYTES bytes, never splitting a 2-byte
   character, with '.' and ' ' mapped to '_'. stem must hold
   RECV_NAME_83_STEM_BYTES + 1 bytes. */
static inline void recv_name_stem_83(const char *base, char *stem) {
  size_t used = 0;
  size_t i;
  if (!stem) {
    return;
  }
  if (base) {
    for (i = 0; base[i] && used < RECV_NAME_83_STEM_BYTES;) {
      int n = sjis_char_len(base + i);
      int k;
      if (used + (size_t)n > RECV_NAME_83_STEM_BYTES) {
        break;
      }
      for (k = 0; k < n; k++) {
        char c = base[i + (size_t)k];
        if (n == 1 && (c == '.' || c == ' ')) {
          c = '_';
        }
        stem[used++] = c;
      }
      i += (size_t)n;
    }
  }
  stem[used] = '\0';
}

/* Build the n_try-th (0-based) never-overwrite candidate in
   8.3 form: R<stem><NN><ext>. base is the offered name without
   its extension; ext is the extension including its dot (or
   empty). n_try is clamped to 0..99. The result is at most
   8 + 1 + 3 bytes plus the terminating NUL, however long the
   inputs are. */
static inline void recv_name_83(const char *base, const char *ext,
                                int n_try, char *out, size_t out_size) {
  char stem[RECV_NAME_83_STEM_BYTES + 1];
  char e[5]; /* dot + up to 3 bytes + NUL */
  size_t el = 0;

  recv_name_stem_83(base, stem);

  if (ext && ext[0]) {
    size_t i = (ext[0] == '.') ? 1 : 0;
    size_t used = 0;
    e[el++] = '.';
    for (; ext[i] && used < 3;) {
      int n = sjis_char_len(ext + i);
      int k;
      if (used + (size_t)n > 3) {
        break;
      }
      for (k = 0; k < n; k++) {
        char c = ext[i + (size_t)k];
        if (n == 1 && (c == '.' || c == ' ')) {
          c = '_';
        }
        e[el++] = c;
      }
      used += (size_t)n;
      i += (size_t)n;
    }
  }
  e[el] = '\0';

  if (n_try < 0) {
    n_try = 0;
  }
  if (n_try > 99) {
    n_try = 99;
  }
  if (out && out_size > 0) {
    snprintf(out, out_size, "R%s%02d%s", stem, n_try, e);
  }
}

/* Temporary name used while a download is in progress on
   X68000: R<stem>.PRT. Renamed to the final candidate only
   when the transfer completes. */
static inline void recv_part_name_83(const char *base, char *out,
                                     size_t out_size) {
  char stem[RECV_NAME_83_STEM_BYTES + 1];
  recv_name_stem_83(base, stem);
  if (out && out_size > 0) {
    snprintf(out, out_size, "R%s.PRT", stem);
  }
}

#endif /* OMNIMSG_RECV_NAME_H */
