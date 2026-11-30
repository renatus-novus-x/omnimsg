/*
  test_recv_name.c - host-side unit tests for the X68000 8.3
  received-file naming in src/recv_name.h.

  Background: on a volume that truncates file names to 8.3,
  every candidate of the long scheme (recv_<name>,
  recv_<base>_1<ext>, ...) whose first 8 characters agree
  collapses onto one single name, so one existing file blocks
  all 100 candidates and the download fails. The 8.3 scheme
  (R<stem><NN><ext>, counter inside the 8 base characters)
  must therefore guarantee, for any offered name:

    - every candidate is already in 8.3 form (base <= 8
      bytes, extension <= 3 bytes), so a truncating volume
      changes nothing;
    - the 100 candidates are pairwise distinct, and stay
      distinct under a simulated 8.3 truncation;
    - no Shift_JIS 2-byte character is ever split, neither by
      the stem truncation nor anywhere else in the candidate;
    - the base/extension split lands on a real '.' at a
      character boundary, never inside a 2-byte character.

  Build and run (host, from the repository root):
    cc -std=c99 -Wall -Wextra -Isrc tests/test_recv_name.c -o test_recv_name
    ./test_recv_name

  Exit status 0 means every case passed.
*/

#include <stdio.h>
#include <string.h>

#include "../src/recv_name.h"

static int failures = 0;

#define CHECK(cond)                         \
  do {                                      \
    if (!(cond)) {                          \
      printf("FAIL %s:%d: %s\n", __FILE__, \
             __LINE__, #cond);              \
      failures++;                           \
    }                                       \
  } while (0)

/* Simulate a truncating 8.3 volume: base cut to 8 bytes,
   extension body cut to 3 bytes (byte-wise, like the real
   thing - that is exactly what used to merge the long
   scheme's candidates). */
static void truncate_83(const char *in, char *out, size_t out_size) {
  const char *dot = strrchr(in, '.');
  size_t blen = dot ? (size_t)(dot - in) : strlen(in);
  size_t elen = dot ? strlen(dot + 1) : 0;
  size_t o = 0;
  size_t i;
  if (blen > 8) {
    blen = 8;
  }
  if (elen > 3) {
    elen = 3;
  }
  for (i = 0; i < blen && o + 1 < out_size; i++) {
    out[o++] = in[i];
  }
  if (dot) {
    if (o + 1 < out_size) {
      out[o++] = '.';
    }
    for (i = 0; i < elen && o + 1 < out_size; i++) {
      out[o++] = dot[1 + i];
    }
  }
  out[o] = '\0';
}

/* Pin the full candidate set for one (base, ext) pair. */
static void check_candidate_set(const char *base, const char *ext) {
  char cand[100][32];
  char truncd[100][32];
  int n, m;
  for (n = 0; n < 100; n++) {
    const char *dot;
    recv_name_83(base, ext, n, cand[n], sizeof(cand[n]));
    /* Already 8.3: base <= 8 bytes, extension <= 3 bytes. */
    dot = recv_name_last_dot(cand[n]);
    if (dot) {
      CHECK((size_t)(dot - cand[n]) <= 8);
      CHECK(strlen(dot + 1) <= 3);
    } else {
      CHECK(strlen(cand[n]) <= 8);
    }
    /* No split Shift_JIS character anywhere. */
    CHECK(sjis_check_text(cand[n], 0) == 0);
    truncate_83(cand[n], truncd[n], sizeof(truncd[n]));
    /* A truncating volume must not change the name at all. */
    CHECK(strcmp(truncd[n], cand[n]) == 0);
  }
  for (n = 0; n < 100; n++) {
    for (m = n + 1; m < 100; m++) {
      CHECK(strcmp(cand[n], cand[m]) != 0);
      CHECK(strcmp(truncd[n], truncd[m]) != 0);
    }
  }
}

int main(void) {
  char buf[64];
  const char *d;

  /* --- recv_name_last_dot --- */
  d = recv_name_last_dot("a.b.txt");
  CHECK(d && d - "a.b.txt" == 3);
  CHECK(recv_name_last_dot("noext") == NULL);
  CHECK(recv_name_last_dot(NULL) == NULL);
  /* U+8868 (0x95 0x5C): the trail byte looks like a
     backslash, not a dot, but the walk must not mistake
     anything inside the pair; the real dot follows it. */
  d = recv_name_last_dot("\x95\x5C.txt");
  CHECK(d && d[1] == 't');
  CHECK(recv_name_last_dot("\x95\x5C") == NULL);

  /* --- Long ASCII name (the live failure case) --- */
  recv_name_83("WINSEND2", ".TXT", 0, buf, sizeof(buf));
  CHECK(strcmp(buf, "RWINSE00.TXT") == 0);
  recv_name_83("WINSEND2", ".TXT", 1, buf, sizeof(buf));
  CHECK(strcmp(buf, "RWINSE01.TXT") == 0);
  recv_name_83("WINSEND2", ".TXT", 99, buf, sizeof(buf));
  CHECK(strcmp(buf, "RWINSE99.TXT") == 0);
  check_candidate_set("WINSEND2", ".TXT");
  /* WINSEND and WINSEND2 share the 5-byte stem; the counter
     is what separates their files, and the probe skips the
     taken ones. Both sets must still be internally distinct. */
  check_candidate_set("WINSEND", ".TXT");

  /* --- Shift_JIS name: nihongo.bin ---
     Base bytes: 82 C9 (ni) 82 DB (ho) 82 F1 (n) 82 B4 (go).
     The 5-byte stem budget holds two full characters (4
     bytes); a third would need 6. */
  recv_name_83("\x82\xC9\x82\xDB\x82\xF1\x82\xB4", ".bin", 0,
               buf, sizeof(buf));
  CHECK(strcmp(buf, "R\x82\xC9\x82\xDB" "00.bin") == 0);
  check_candidate_set("\x82\xC9\x82\xDB\x82\xF1\x82\xB4", ".bin");

  /* --- Truncation must stop before a character that does
     not fit whole: "AB" + ni + ho is 6 bytes; the stem keeps
     "AB" + ni (4 bytes), never half of ho. --- */
  recv_name_83("AB\x82\xC9\x82\xDB", ".TXT", 0, buf, sizeof(buf));
  CHECK(strcmp(buf, "RAB\x82\xC9" "00.TXT") == 0);
  CHECK(sjis_check_text(buf, 0) == 0);
  check_candidate_set("AB\x82\xC9\x82\xDB", ".TXT");

  /* --- Dots and spaces inside the base become '_' --- */
  recv_name_83("a.b c", "", 0, buf, sizeof(buf));
  CHECK(strcmp(buf, "Ra_b_c00") == 0);
  check_candidate_set("a.b c", "");

  /* --- Extension longer than 3 bytes is truncated --- */
  recv_name_83("FILE", ".TEXT", 0, buf, sizeof(buf));
  CHECK(strcmp(buf, "RFILE00.TEX") == 0);
  check_candidate_set("FILE", ".TEXT");

  /* --- No extension --- */
  recv_name_83("README", "", 0, buf, sizeof(buf));
  CHECK(strcmp(buf, "RREADM00") == 0);
  check_candidate_set("README", "");

  /* --- Counter clamping --- */
  recv_name_83("WINSEND2", ".TXT", 150, buf, sizeof(buf));
  CHECK(strcmp(buf, "RWINSE99.TXT") == 0);
  recv_name_83("WINSEND2", ".TXT", -1, buf, sizeof(buf));
  CHECK(strcmp(buf, "RWINSE00.TXT") == 0);

  /* --- Temporary (in-progress) name --- */
  recv_part_name_83("WINSEND2", buf, sizeof(buf));
  CHECK(strcmp(buf, "RWINSE.PRT") == 0);
  recv_part_name_83("\x82\xC9\x82\xDB\x82\xF1\x82\xB4", buf, sizeof(buf));
  CHECK(strcmp(buf, "R\x82\xC9\x82\xDB" ".PRT") == 0);
  CHECK(sjis_check_text(buf, 0) == 0);

  if (failures == 0) {
    printf("test_recv_name: all cases passed\n");
  } else {
    printf("test_recv_name: %d failure(s)\n", failures);
  }
  return failures != 0;
}
