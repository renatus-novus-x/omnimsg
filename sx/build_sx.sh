#!/bin/bash
# Build the SX-Window frontend (omnimsg-sx.x) with the elf2x68k-sx
# environment. Same steps as elf2x68k-sx's samples/build_sample.sh,
# plus -lsocket for the omnimsg core (the kit samples do not use
# sockets, so their script does not link it).
#
# The elf2x68k-sx environment is fetched at a pinned ref when it is
# not already present, and the development kit's files are fetched
# during the build, never stored in either repository: the kit
# headers and skeleton sources via elf2x68k-sx's
# samples/fetch_sources.sh, and the SX glue library (libsxglue.a)
# generated from SXLIB.L via samples/build_glue.sh. Both flows
# download from the public X68000 LIBRARY archive and verify
# SHA-256 checksums.
#
# Requirements:
#   - m68k-xelf-gcc in PATH (public elf2x68k tarball)
#   - git and curl (first build only, to fetch the environment)
#   - python3 with the lhafile module (first build only, for the
#     SXLIB.L extraction inside elf2x68k-sx)
# Environment:
#   SXDIR   elf2x68k-sx checkout to use
#           (default: ./.sxbuild/elf2x68k-sx, fetched at SXREF)
#   SXREF   elf2x68k-sx ref to fetch. Must name a commit that
#           contains the fetch-at-build flow (samples/build_glue.sh);
#           bump this when that flow changes.
#   SXREPO  elf2x68k-sx repository URL
# Output: ./omnimsg-sx.x
set -e
cd "$(dirname "$0")/.."
OMNIROOT=$PWD
SXREF=${SXREF:-65e3c31dd2a3e12b01ac73c594a8b6806c4b5d22}
SXREPO=${SXREPO:-https://github.com/renatus-novus-x/elf2x68k-sx.git}
SXDIR=${SXDIR:-$OMNIROOT/.sxbuild/elf2x68k-sx}
if [ ! -d "$SXDIR" ]; then
  mkdir -p "$(dirname "$SXDIR")"
  git clone --quiet "$SXREPO" "$SXDIR"
  git -C "$SXDIR" checkout --quiet "$SXREF"

  # The pinned kit's generator refers to its author's workspace. The
  # same inventory is included next to the script in the checkout.
  python3 - "$SXDIR/samples/gen_archive.py" <<'PY'
from pathlib import Path
import sys

generator = Path(sys.argv[1])
source = generator.read_text(encoding="utf-8")
old_path = "open('/home/hatch/workspace/x68k/sxwindow/b/samples/inventory.json')"
if old_path in source:
    generator.write_text(
        source.replace(old_path, "open(os.path.join(HERE, 'inventory.json'))"),
        encoding="utf-8",
    )
PY
fi
# The kit headers (include/) and skeleton sources are no longer
# bundled in elf2x68k-sx; fetch them (idempotent, SHA-256 checked)
# before compiling against -Iinclude.
if [ ! -f "$SXDIR/include/sxcall.h" ]; then
  (cd "$SXDIR" && bash samples/fetch_sources.sh)
fi
if [ ! -f "$SXDIR/libsxglue.a" ]; then
  (cd "$SXDIR" && bash samples/build_glue.sh)
fi
DST=$SXDIR/samples/omnimsg/src
mkdir -p "$DST"
cp src/gui_sx.c src/omni_core.c src/omni_demo.c "$DST/"
cp src/omni_core.h src/omni_demo.h src/net_compat.h src/net_serialize.h src/sjis.h src/recv_name.h "$DST/"

cd "$SXDIR"
CC=m68k-xelf-gcc
CFLAGS="-Wall -O2 -g -finput-charset=cp932 -fexec-charset=cp932 -D_VARLEN=0 -DOMNI_NICK_OS=\"SX-Window\" -Iinclude -I. -Isamples/compat -include samples/compat/compat.h -Wno-unused"
WORK=/tmp/sxbuild-omnimsg
mkdir -p $WORK
OBJS=""
for s in samples/omnimsg/src/*.c; do
  o=$WORK/$(basename $s .c).o
  $CC $CFLAGS -c -o $o $s
  OBJS="$OBJS $o"
done
$CC $CFLAGS -c -o $WORK/sxstart.o sxstart.s
$CC $CFLAGS -c -o $WORK/sxinit.o sxinit.c
$CC $CFLAGS -c -o $WORK/sxglue.o sxglue.s
$CC $CFLAGS -c -o $WORK/sxabort.o sxabort.c
$CC $CFLAGS -c -o $WORK/sxcompat.o samples/compat/sxcompat.c
OUT=samples/omnimsg/omnimsg.x
# libsocket ships with the elf2x68k toolchain; ask the compiler
# where it lives instead of assuming a directory layout.
SOCKLIB=${SOCKLIB:-$(dirname "$($CC -print-file-name=libsocket.a)")}
tdbmod() {
python3 -c "
import struct
d=open('$OUT','rb').read()
t,da,b=struct.unpack('>3L', d[12:24])
print((t+da+b)%8)"
}
for PAD in 0 4 2 6 1 3 5 7; do
  printf '\t.bss\n\t.align\t4\n__sx_sizepad:\n\t.space\t%d\n' $PAD > $WORK/sxpad.s
  $CC $CFLAGS -c -o $WORK/sxpad.o $WORK/sxpad.s
  $CC -nostartfiles -Wl,-T,x68k-sx.ld -o $OUT $WORK/sxstart.o $WORK/sxinit.o $OBJS $WORK/sxglue.o libsxglue.a $WORK/sxabort.o $WORK/sxcompat.o $WORK/sxpad.o -lm -L$SOCKLIB -lsocket 2>/dev/null
  if [ "$(tdbmod)" = "0" ]; then echo "pad=$PAD tdb%8=0"; break; fi
done
ls -l $OUT
cp $OUT "$OMNIROOT/omnimsg-sx.x"
ls -l "$OMNIROOT/omnimsg-sx.x"
