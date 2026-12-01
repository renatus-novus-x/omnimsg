#!/bin/sh
# Build the omnimsg console natively on NetBSD/x68k, using only the
# base system compiler (no CMake and no pkgsrc packages needed).
# Run inside the NetBSD guest, from anywhere; the script locates the
# repository root relative to itself.
#
# Output: ./omnimsg-netbsd (repository root)
#
# The GUI is not built here: it needs FLTK from pkgsrc
# (fltk13, /usr/pkg) and is a separate step.
set -e
cd "$(dirname "$0")/.."
CC=${CC:-cc}
# NetBSD's iconv(3) is part of the base C library, and sockets need
# no extra library either, so the link line stays empty.
$CC -O2 -std=c99 -Wall -Wextra -Isrc \
  -o omnimsg-netbsd src/omnimsg.c src/omni_core.c
ls -l omnimsg-netbsd
