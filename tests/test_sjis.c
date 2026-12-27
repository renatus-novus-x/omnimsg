/*
  test_sjis.c - unit tests for the Shift_JIS handling: the byte
  level helpers in src/sjis.h, the SJIS-aware packet parsers and
  file-name handling in src/omni_core.c, and (on POSIX hosts) the
  UTF-8 <-> Shift_JIS conversion in src/net_compat.h.

  The point of most cases: in Shift_JIS the trail byte of a
  2-byte character can be 0x5C ('\\') or 0x7C ('|'), so code that
  searches for those bytes naively corrupts Japanese text.

  Build and run (host, from the repository root):
    cc -std=c99 -Wall -Wextra -Isrc tests/test_sjis.c -o test_sjis
    ./test_sjis

  Exit status 0 means every case passed.
*/

#define main omnimsg_app_main
#include "../src/omni_core.c"
#undef main

static int failures = 0;

#define CHECK(cond)                         \
  do {                                      \
    if (!(cond)) {                          \
      printf("FAIL %s:%d: %s\n", __FILE__, \
             __LINE__, #cond);              \
      failures++;                           \
    }                                       \
  } while (0)

/* Byte strings used below, written as escapes:
     HYOU  = U+8868, SJIS 0x95 0x5C (trail byte is '\\')
     PAIR7C = a structural pair 0x82 0x7C (trail byte is '|')
     A_SJIS = U+3042, SJIS 0x82 0xA0 ; I_SJIS = U+3044, 0x82 0xA2
*/
#define HYOU "\x95\x5C"
#define PAIR7C "\x82\x7C"

static void test_sjis_helpers(void) {
  /* sjis_strchr must skip the 0x7C trail byte inside a pair. */
  {
    const char *s = "A" PAIR7C "B|rest";
    const char *hit = sjis_strchr(s, '|');
    CHECK(hit != NULL);
    CHECK(hit == s + 4); /* A, pair(2), B, then '|' */
    CHECK(strcmp(hit, "|rest") == 0);
  }
  /* No delimiter present. */
  CHECK(sjis_strchr("abc", '|') == NULL);
  CHECK(sjis_strchr(HYOU, '\\') == NULL); /* 0x5C is a trail byte */

  /* sjis_check_text */
  CHECK(sjis_check_text("abc", 1) == 0);
  CHECK(sjis_check_text("a|b", 1) != 0);
  CHECK(sjis_check_text("a|b", 0) == 0);
  CHECK(sjis_check_text(PAIR7C, 1) == 0); /* '|' as a trail byte is fine */
  CHECK(sjis_check_text("\x82", 1) != 0); /* lone lead byte */
  CHECK(sjis_check_text("a\x01" "b", 1) != 0); /* control character */
  CHECK(sjis_check_text(HYOU, 1) == 0);

  /* sjis_truncate never splits a pair. */
  {
    char buf[16];
    strcpy(buf, "\x82\xA0\x82\xA2\x82\xA4"); /* a i u */
    sjis_truncate(buf, 5);
    CHECK(strcmp(buf, "\x82\xA0\x82\xA2") == 0);
    strcpy(buf, "\x82\xA0\x82\xA2\x82\xA4");
    sjis_truncate(buf, 6);
    CHECK(strcmp(buf, "\x82\xA0\x82\xA2\x82\xA4") == 0);
    strcpy(buf, "\x82\xA0\x82\xA2\x82\xA4");
    sjis_truncate(buf, 1);
    CHECK(strcmp(buf, "") == 0);
  }
}

static void test_parse_chat(void) {
  char nick[MAX_NICK];
  char text[MAX_TEXT];

  /* Nickname containing a 2-byte character whose trail byte is
     the field separator itself. */
  CHECK(parse_chat_packet_id("OM1|" PAIR7C "|hello", nick, (int)sizeof(nick),
                          text, (int)sizeof(text), NULL, NULL, NULL) == 0);
  CHECK(strcmp(nick, PAIR7C) == 0);
  CHECK(strcmp(text, "hello") == 0);

  /* Nickname with the 0x5C-trail character. */
  CHECK(parse_chat_packet_id("OM1|" HYOU "|hi", nick, (int)sizeof(nick),
                          text, (int)sizeof(text), NULL, NULL, NULL) == 0);
  CHECK(strcmp(nick, HYOU) == 0);
  CHECK(strcmp(text, "hi") == 0);

  /* Plain ASCII still works. */
  CHECK(parse_chat_packet_id("OM1|Mac|hello x68k", nick, (int)sizeof(nick),
                          text, (int)sizeof(text), NULL, NULL, NULL) == 0);
  CHECK(strcmp(nick, "Mac") == 0);
  CHECK(strcmp(text, "hello x68k") == 0);

  /* A long nickname is truncated at a character boundary. */
  {
    char small[3];
    CHECK(parse_chat_packet_id("OM1|\x82\xA0\x82\xA2|x", small, (int)sizeof(small),
                            text, (int)sizeof(text), NULL, NULL, NULL) == 0);
    CHECK(strcmp(small, "\x82\xA0") == 0);
  }

  /* Malformed packets are rejected. */
  CHECK(parse_chat_packet_id("OM1|noseparator", nick, (int)sizeof(nick),
                          text, (int)sizeof(text), NULL, NULL, NULL) != 0);
  CHECK(parse_chat_packet_id("OM2|a|b", nick, (int)sizeof(nick),
                          text, (int)sizeof(text), NULL, NULL, NULL) != 0);
}

static void test_parse_offer(void) {
  char nick[MAX_NICK];
  char name[MAX_TEXT];
  uint32_t id = 0;
  uint16_t port = 0;
  uint64_t size = 0;

  /* Japanese file name containing both dangerous trail bytes. */
  CHECK(parse_offer_msg("OM2O|nick|123|24251|" HYOU PAIR7C ".bin|4000",
                        nick, (int)sizeof(nick), &id, &port,
                        name, (int)sizeof(name), &size) == 0);
  CHECK(strcmp(nick, "nick") == 0);
  CHECK(id == 123);
  CHECK(port == 24251);
  CHECK(strcmp(name, HYOU PAIR7C ".bin") == 0);
  CHECK(size == 4000);

  /* Japanese nickname, ASCII name. */
  CHECK(parse_offer_msg("OM2O|" HYOU "|777|24251|winfile.bin|4000",
                        nick, (int)sizeof(nick), &id, &port,
                        name, (int)sizeof(name), &size) == 0);
  CHECK(strcmp(nick, HYOU) == 0);
  CHECK(strcmp(name, "winfile.bin") == 0);

  /* ASCII regression. */
  CHECK(parse_offer_msg("OM2O|Mac|1|24251|a.bin|0",
                        nick, (int)sizeof(nick), &id, &port,
                        name, (int)sizeof(name), &size) == 0);
  CHECK(size == 0);

  /* Malformed offers are rejected. */
  CHECK(parse_offer_msg("OM2O|n|0|24251|a.bin|1",
                        nick, (int)sizeof(nick), &id, &port,
                        name, (int)sizeof(name), &size) != 0);
  CHECK(parse_offer_msg("OM2O|n|1|70000|a.bin|1",
                        nick, (int)sizeof(nick), &id, &port,
                        name, (int)sizeof(name), &size) != 0);
  CHECK(parse_offer_msg("OM2O|n|1|24251||1",
                        nick, (int)sizeof(nick), &id, &port,
                        name, (int)sizeof(name), &size) != 0);
  CHECK(parse_offer_msg("OM2O|n|1|24251|a.bin|12x",
                        nick, (int)sizeof(nick), &id, &port,
                        name, (int)sizeof(name), &size) != 0);
}

static void test_filenames(void) {
  char out[256];

  /* The 0x5C trail byte inside a character is not a separator
     and must survive make_safe_filename unchanged. */
  make_safe_filename(HYOU ".txt", out, (int)sizeof(out));
  CHECK(strcmp(out, HYOU ".txt") == 0);

  /* Real separators are still replaced. */
  make_safe_filename("a\\b|c.txt", out, (int)sizeof(out));
  CHECK(strcmp(out, "a_b_c.txt") == 0);
  make_safe_filename("dir/" PAIR7C ".bin", out, (int)sizeof(out));
  CHECK(strcmp(out, "dir_" PAIR7C ".bin") == 0);

  /* file_basename: the 0x5C inside the name is not a path
     separator, so the whole name is the basename. */
  CHECK(strcmp(file_basename("A:\\" HYOU ".TXT"), HYOU ".TXT") == 0);
  CHECK(strcmp(file_basename("dir/file.bin"), "file.bin") == 0);
}

#if !defined(_WIN32) && !defined(__human68k__)
static void test_conversion(void) {
  char buf[256];

  /* UTF-8 "aiueo" (hiragana) -> Shift_JIS bytes. */
  CHECK(text_local_to_wire("\xE3\x81\x82\xE3\x81\x84\xE3\x81\x86\xE3\x81\x88\xE3\x81\x8A",
                           buf, (int)sizeof(buf)) == 0);
  CHECK(strcmp(buf, "\x82\xA0\x82\xA2\x82\xA4\x82\xA6\x82\xA8") == 0);

  /* And back. */
  {
    char back[256];
    CHECK(text_wire_to_local(buf, back, (int)sizeof(back)) == 0);
    CHECK(strcmp(back, "\xE3\x81\x82\xE3\x81\x84\xE3\x81\x86\xE3\x81\x88\xE3\x81\x8A") == 0);
  }

  /* ASCII passes through unchanged. */
  CHECK(text_local_to_wire("hello", buf, (int)sizeof(buf)) == 0);
  CHECK(strcmp(buf, "hello") == 0);

  /* A character Shift_JIS cannot represent becomes '?'. */
  CHECK(text_local_to_wire("a\xF0\x9F\x98\x80" "b", buf, (int)sizeof(buf)) == 0);
  CHECK(strcmp(buf, "a?b") == 0);

  /* UTF-8 truncation does not split a sequence. */
  {
    char t[16];
    strcpy(t, "\xE3\x81\x82\xE3\x81\x84"); /* a i */
    text_truncate_local(t, 4);
    CHECK(strcmp(t, "\xE3\x81\x82") == 0);
  }
}
#endif

int main(void) {
  test_sjis_helpers();
  test_parse_chat();
  test_parse_offer();
  test_filenames();
#if !defined(_WIN32) && !defined(__human68k__)
  test_conversion();
#endif

  if (failures == 0) {
    printf("test_sjis: all tests passed\n");
    return 0;
  }
  printf("test_sjis: %d failure(s)\n", failures);
  return 1;
}
