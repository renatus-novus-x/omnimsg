/* Host test for src/workdir_fallback.h (macOS .app launch). */
#include "workdir_fallback.h"

#include <stdio.h>
#include <string.h>

static int failures = 0;

static void check(const char *name, int got, int want,
                  const char *out, const char *want_out)
{
  if (got != want || (want && strcmp(out, want_out) != 0)) {
    printf("FAIL %s: got %d \"%s\", want %d \"%s\"\n",
           name, got, out, want, want_out);
    failures++;
  } else {
    printf("ok   %s\n", name);
  }
}

int main(void)
{
  char out[256];

  /* Normal writable directory: stay put. */
  check("writable cwd",
        omni_workdir_fallback("/Users/x/work", 1, "/Users/x", 1,
                              out, sizeof(out)),
        0, out, "");

  /* Finder .app launch: cwd is "/", move to ~/Downloads. */
  check("root cwd",
        omni_workdir_fallback("/", 0, "/Users/x", 1,
                              out, sizeof(out)),
        1, out, "/Users/x/Downloads");

  /* "/" even if somehow writable: still move. */
  check("root cwd writable",
        omni_workdir_fallback("/", 1, "/Users/x", 1,
                              out, sizeof(out)),
        1, out, "/Users/x/Downloads");

  /* Unwritable cwd, no usable Downloads: fall back to $HOME. */
  check("unwritable cwd, no Downloads",
        omni_workdir_fallback("/Volumes/ro", 0, "/Users/x", 0,
                              out, sizeof(out)),
        1, out, "/Users/x");

  /* Unknown cwd (getcwd failed): treat like a bad cwd. */
  check("unknown cwd",
        omni_workdir_fallback(NULL, 0, "/Users/x", 1,
                              out, sizeof(out)),
        1, out, "/Users/x/Downloads");

  /* No home known: nowhere to go, stay put. */
  check("no home",
        omni_workdir_fallback("/", 0, NULL, 0, out, sizeof(out)),
        0, out, "");
  check("empty home",
        omni_workdir_fallback("/", 0, "", 0, out, sizeof(out)),
        0, out, "");

  /* Output buffer too small: stay put rather than truncate. */
  {
    char tiny[8];
    check("tiny buffer",
          omni_workdir_fallback("/", 0, "/Users/x", 1,
                                tiny, sizeof(tiny)),
          0, tiny, "");
  }

  if (failures) {
    printf("%d failure(s)\n", failures);
    return 1;
  }
  printf("all ok\n");
  return 0;
}
