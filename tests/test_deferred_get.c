/*
  test_deferred_get.c - host-side unit tests for the deferred
  download queue in omni_core.c: deferred_get_enqueue() /
  deferred_get_pop_due(), the mechanism behind
  omni_core_get_deferred().

  A queued request is due only when BOTH hold: it was queued
  in an earlier omni_core_poll() cycle than the current one,
  AND it is at least DEFERRED_GET_GRACE_MS old. The cases below
  pin down:

    same cycle, any age        -> not due (never inline)
    next cycle, within grace   -> not due
    next cycle, past grace     -> due, oldest first (FIFO)
    head not due               -> nothing behind it runs
    queue full                 -> enqueue fails; a pop frees
                                  a slot (ring wraparound)
    empty queue                -> pop reports nothing

  The queue helpers take the cycle counter and the clock as
  parameters, so the test drives them with synthetic values
  and needs no sockets. The download itself is not exercised
  here (it needs a live TCP peer; the end-to-end ordering is
  covered by the Mac live check recorded in
  docs/development.md).

  Build and run (host, from the repository root):
    cc -std=c99 -Wall -Wextra -Isrc tests/test_deferred_get.c -o test_deferred_get
    ./test_deferred_get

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

static struct in_addr make_host(uint32_t ip_host_order) {
  struct in_addr a;
  a.s_addr = htonl(ip_host_order);
  return a;
}

static void queue_reset(void) {
  g_deferred_head = 0;
  g_deferred_count = 0;
}

int main(void) {
  const struct in_addr host_a = make_host(0xC0A80B08u); /* 192.168.11.8 */
  const struct in_addr host_b = make_host(0xC0A80B0Fu); /* 192.168.11.15 */
  const uint32_t t0 = 100000; /* arbitrary clock origin */
  deferred_get_t out;

  /* --- due conditions: cycle AND grace --- */
  queue_reset();
  CHECK(deferred_get_enqueue(host_a, 111, 10, t0) == 0);
  /* Same cycle: never due, however old the request gets. */
  CHECK(deferred_get_pop_due(10, t0 + 100000, &out) == 0);
  /* Next cycle but still inside the grace period. */
  CHECK(deferred_get_pop_due(11, t0 + DEFERRED_GET_GRACE_MS - 1, &out) == 0);
  /* Next cycle, grace elapsed: due, and the entry is intact. */
  CHECK(deferred_get_pop_due(11, t0 + DEFERRED_GET_GRACE_MS, &out) == 1);
  CHECK(out.id == 111 && out.host.s_addr == host_a.s_addr);
  CHECK(out.queued_poll == 10 && out.queued_ms == t0);
  /* Queue is empty again. */
  CHECK(deferred_get_pop_due(12, t0 + 100000, &out) == 0);

  /* --- FIFO order; a not-due head blocks the entries behind it --- */
  queue_reset();
  CHECK(deferred_get_enqueue(host_a, 201, 20, t0) == 0);
  CHECK(deferred_get_enqueue(host_b, 202, 21, t0 + 5000) == 0);
  /* At cycle 21 the first entry is due (older cycle, past
     grace); the second was queued THIS cycle and must wait,
     even though its own grace has also elapsed by t0+10000. */
  CHECK(deferred_get_pop_due(21, t0 + 10000, &out) == 1);
  CHECK(out.id == 201);
  CHECK(deferred_get_pop_due(21, t0 + 10000, &out) == 0);
  CHECK(deferred_get_pop_due(22, t0 + 10000, &out) == 1);
  CHECK(out.id == 202 && out.host.s_addr == host_b.s_addr);

  /* --- capacity and ring wraparound --- */
  queue_reset();
  {
    int i;
    for (i = 0; i < MAX_DEFERRED_GETS; i++) {
      CHECK(deferred_get_enqueue(host_a, (uint32_t)(300 + i), 30, t0) == 0);
    }
    CHECK(deferred_get_enqueue(host_a, 399, 30, t0) == -1); /* full */
    /* Pop the oldest (due in a later cycle, past grace); the
       freed slot accepts a new entry at the tail of the ring. */
    CHECK(deferred_get_pop_due(31, t0 + DEFERRED_GET_GRACE_MS, &out) == 1);
    CHECK(out.id == 300);
    CHECK(deferred_get_enqueue(host_b, 399, 31,
                                 t0 + DEFERRED_GET_GRACE_MS) == 0);
    /* Remaining entries still come out in queue order. */
    for (i = 1; i < MAX_DEFERRED_GETS; i++) {
      CHECK(deferred_get_pop_due(32, t0 + 100000, &out) == 1);
      CHECK(out.id == (uint32_t)(300 + i));
    }
    CHECK(deferred_get_pop_due(32, t0 + 100000, &out) == 1);
    CHECK(out.id == 399);
    CHECK(deferred_get_pop_due(33, t0 + 100000, &out) == 0);
  }

  if (failures == 0) {
    printf("test_deferred_get: all cases passed\n");
    return 0;
  }
  printf("test_deferred_get: %d failure(s)\n", failures);
  return 1;
}
