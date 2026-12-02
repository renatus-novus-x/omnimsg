#!/bin/sh
# Assemble the NetBSD/x68k distribution zip.
#
# Usage: netbsd/make_package.sh <version> <bindir>
#   <version>  e.g. v0.1.3 (used in the zip file name)
#   <bindir>   directory holding the guest-built binaries
#              "omnimsg" (console) and "omnimsg-gui"
#
# The bundled Japanese font is fetched from the official
# noto-cjk repository and verified against a pinned SHA-256
# (it is not stored in this repository). Output:
#   omnimsg-netbsd-x68k-<version>.zip  (current directory)
set -e
VERSION=${1:?usage: make_package.sh <version> <bindir>}
BINDIR=${2:?usage: make_package.sh <version> <bindir>}
cd "$(dirname "$0")/.."
ROOT=$PWD
FONT=NotoSansCJKjp-Regular.otf
FONT_URL=https://raw.githubusercontent.com/notofonts/noto-cjk/main/Sans/OTF/Japanese/NotoSansCJKjp-Regular.otf
FONT_SHA256=68a3fc98800b2a27b371f2fb79991daf3633bd89309d4ffaa6946fd587f375b5
WORK=$(mktemp -d)
trap 'rm -rf "$WORK"' EXIT
for b in omnimsg omnimsg-gui; do
  test -f "$BINDIR/$b" || { echo "missing binary: $BINDIR/$b" >&2; exit 1; }
  cp "$BINDIR/$b" "$WORK/$b"
  chmod +x "$WORK/$b"
done
if test -f "$FONT"; then
  cp "$FONT" "$WORK/$FONT"
else
  curl -fsSL -o "$WORK/$FONT" "$FONT_URL"
fi
echo "$FONT_SHA256  $WORK/$FONT" | sha256sum -c - > /dev/null
cp packaging/netbsd/README-netbsd.txt packaging/netbsd/FONT-LICENSE.txt "$WORK/"
OUT=$ROOT/omnimsg-netbsd-x68k-$VERSION.zip
rm -f "$OUT"
(cd "$WORK" && zip -q "$OUT" omnimsg omnimsg-gui "$FONT" FONT-LICENSE.txt README-netbsd.txt)
unzip -l "$OUT"
