#!/bin/bash
# Build the SX-Window frontend (omnimsg-sx.x) with the elf2x68k-sx
# environment. Same steps as elf2x68k-sx's samples/build_sample.sh,
# plus -lsocket for the omnimsg core (the kit samples do not use
# sockets, so their script does not link it).
#
# Requirements:
#   - elf2x68k-sx checkout (default: ~/workspace/x68k/github/elf2x68k-sx)
#   - m68k-xelf-gcc in PATH
# Output: ./omnimsg-sx.x (also left in the samples tree)
set -e
SXDIR=${SXDIR:-$HOME/workspace/x68k/github/elf2x68k-sx}
cd "$(dirname "$0")/.."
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
SOCKLIB=$HOME/workspace/x68k/m68k-xelf/m68k-xelf/lib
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
cp $OUT ~/workspace/x68k/github/omnimsg/omnimsg-sx.x
ls -l ~/workspace/x68k/github/omnimsg/omnimsg-sx.x
