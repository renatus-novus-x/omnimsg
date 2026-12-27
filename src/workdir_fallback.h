/*
  workdir_fallback.h
  Omni Messenger (omnimsg) - working-directory fallback decision.

  Received files and the demo file are written relative to the
  current working directory. That is fine from a terminal, but a
  macOS .app launched from Finder starts with "/" as its working
  directory, which is not writable. The GUI frontend therefore
  asks this helper whether to move somewhere writable first:
  ~/Downloads when it exists and is writable, otherwise $HOME.

  The decision is a pure function so it can be host-tested; the
  caller supplies the facts (cwd, writability, $HOME) and does
  the actual chdir(). Only the macOS GUI build calls it, so the
  console frontend and the other platforms keep their existing
  behaviour exactly.
*/

#ifndef OMNI_WORKDIR_FALLBACK_H
#define OMNI_WORKDIR_FALLBACK_H

#include <stdio.h>
#include <string.h>

/*
  Decide the fallback working directory.

  Returns 1 and writes the directory to move to into out when the
  current directory is "/" or not writable and a usable home
  directory is known. Returns 0 (stay put) when the current
  directory is a normal writable one, or when no fallback is
  available.
*/
static inline int omni_workdir_fallback(const char *cwd,
                                        int cwd_writable,
                                        const char *home,
                                        int downloads_writable,
                                        char *out, size_t out_size)
{
  if (cwd && cwd[0] && strcmp(cwd, "/") != 0 && cwd_writable) {
    return 0;
  }
  if (!home || !home[0] || !out || out_size == 0) {
    return 0;
  }
  if (downloads_writable) {
    if (snprintf(out, out_size, "%s/Downloads", home) >=
        (int)out_size) {
      return 0;
    }
  } else {
    if (snprintf(out, out_size, "%s", home) >= (int)out_size) {
      return 0;
    }
  }
  return 1;
}

#endif /* OMNI_WORKDIR_FALLBACK_H */
