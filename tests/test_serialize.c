/*
  test_serialize.c - unit tests for src/net_serialize.h

  Verifies that fixed byte patterns are produced/consumed on any host
  CPU, including at unaligned buffer offsets (Motorola 68000 safety).

  Build and run (host):
    cc -std=c99 -Wall -Wextra -Isrc tests/test_serialize.c -o test_serialize
    ./test_serialize
*/

#include <stdio.h>
#include <string.h>

#include "net_serialize.h"

static int failures = 0;

#define CHECK(cond)                         \
  do {                                      \
    if (!(cond)) {                          \
      printf("FAIL %s:%d: %s\n", __FILE__, \
             __LINE__, #cond);              \
      failures++;                           \
    }                                       \
  } while (0)

int main(void) {
  uint8_t buf[16];

  /* be16: 0x1234 -> 12 34 */
  memset(buf, 0, sizeof(buf));
  write_be16(buf, 0x1234);
  CHECK(buf[0] == 0x12 && buf[1] == 0x34);
  CHECK(read_be16(buf) == 0x1234);

  /* be32: 0x12345678 -> 12 34 56 78 */
  memset(buf, 0, sizeof(buf));
  write_be32(buf, 0x12345678UL);
  CHECK(buf[0] == 0x12 && buf[1] == 0x34 && buf[2] == 0x56 &&
        buf[3] == 0x78);
  CHECK(read_be32(buf) == 0x12345678UL);

  /* be64: 0x123456789ABCDEF0 -> 12 34 56 78 9A BC DE F0 */
  memset(buf, 0, sizeof(buf));
  write_be64(buf, (uint64_t)0x123456789ABCDEF0ULL);
  CHECK(buf[0] == 0x12 && buf[1] == 0x34 && buf[2] == 0x56 &&
        buf[3] == 0x78 && buf[4] == 0x9A && buf[5] == 0xBC &&
        buf[6] == 0xDE && buf[7] == 0xF0);
  CHECK(read_be64(buf) == (uint64_t)0x123456789ABCDEF0ULL);

  /* Unaligned offsets must work and must not touch neighbours. */
  memset(buf, 0xAA, sizeof(buf));
  write_be32(buf + 1, 0xDEADBEEFUL);
  CHECK(buf[0] == 0xAA && buf[5] == 0xAA);
  CHECK(read_be32(buf + 1) == 0xDEADBEEFUL);
  write_be64(buf + 3, (uint64_t)0x0102030405060708ULL);
  CHECK(read_be64(buf + 3) == (uint64_t)0x0102030405060708ULL);

  /* Round-trip edge values. */
  write_be16(buf, 0);
  CHECK(read_be16(buf) == 0);
  write_be32(buf, 0xFFFFFFFFUL);
  CHECK(read_be32(buf) == 0xFFFFFFFFUL);
  write_be64(buf, (uint64_t)0xFFFFFFFFFFFFFFFFULL);
  CHECK(read_be64(buf) == (uint64_t)0xFFFFFFFFFFFFFFFFULL);

  if (failures == 0) {
    printf("test_serialize: all tests passed\n");
    return 0;
  }
  printf("test_serialize: %d failure(s)\n", failures);
  return 1;
}
