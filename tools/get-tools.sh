#!/bin/sh
# Fetch the build and test tools into .tools/ without root access.
#
# Works on a Debian 13 (trixie) x86-64 machine: the packages are downloaded
# from the Debian mirror and unpacked with dpkg-deb, nothing is installed.
# On other systems install the equivalents yourself (aarch64 binutils,
# qemu-system-aarch64, qemu-aarch64, mtools, dosfstools, xz) and adjust the
# paths at the top of the Makefile.
#
# Usage: tools/get-tools.sh [target directory, default .tools]
set -eu

ROOT=$(cd "$(dirname "$0")/.." && pwd)
D=${1:-"$ROOT/.tools"}
MIRROR=${MIRROR:-https://deb.debian.org/debian}

PKGS="binutils-aarch64-linux-gnu qemu-user qemu-system-arm qemu-system-common
qemu-system-data mtools libcapstone5 libfdt1 libibverbs1 libpmem1 librdmacm1t64
libslirp0 libvdeplug2t64 libndctl6 libdaxctl1 libnl-3-200 libnl-route-3-200"

mkdir -p "$D/deb" "$D/root"
for p in $PKGS; do
    uri=$(apt-get download --print-uris "$p" | head -1 | awk '{print $1}' | tr -d "'")
    case "$uri" in
        */pool/*) path="pool/${uri#*/pool/}" ;;
        *) echo "cannot find package $p" >&2; exit 1 ;;
    esac
    echo "fetching $p"
    curl -fsSL --max-time 600 -o "$D/deb/$p.deb" "$MIRROR/$path"
    dpkg-deb -x "$D/deb/$p.deb" "$D/root"
done

LD_LIBRARY_PATH=$(find "$D/root/usr/lib" -type d | tr '\n' ':')
export LD_LIBRARY_PATH
"$D/root/usr/bin/aarch64-linux-gnu-as" --version | head -1
"$D/root/usr/bin/qemu-system-aarch64" --version | head -1
"$D/root/usr/bin/qemu-aarch64" --version | head -1
echo "tools are in $D"
