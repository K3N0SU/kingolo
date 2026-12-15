#!/bin/sh
set -e
SRC="$1"; R=/build/dev
mountpoint -q $R/src || { mkdir -p $R/src; mount --bind "$SRC" $R/src; }
for d in proc sys dev; do mountpoint -q $R/$d || mount --rbind /$d $R/$d; done
python3 "$SRC/linux/scripts/gen_initfs.py" "$SRC" $R/tmp/kgen/initfs.c
chroot $R sh -c '
set -e
cd /src
mkdir -p /tmp/kobj
PKGS="wlroots-0.20 wayland-server xkbcommon pixman-1 libdrm"
CFLAGS="-O2 -g -std=gnu11 -Wall -Wno-unused-function -Wno-format -DKINGOLO -DKINGOLO_LINUX -DROOK_NO_OS -DWLR_USE_UNSTABLE -Ikernel -Irook -Iinclude -Ilinux/src $(pkg-config --cflags $PKGS)"
OBJS=""
for f in kernel/ui/*.c kernel/apps/*.c kernel/gfx/*.c kernel/fs/vfs.c kernel/sec/sha256.c kernel/sec/password.c rook/*.c linux/src/*.c /tmp/kgen/initfs.c; do
  o=/tmp/kobj/$(echo $f | tr / _).o
  if [ ! -f $o ] || [ $f -nt $o ] || [ -n "$(find kernel/ui/ui.h kernel/drv/input.h linux/src/linux.h -newer $o 2>/dev/null)" ]; then
    gcc $CFLAGS -c $f -o $o 2>&1 | grep -E "error|warning" || true
    [ -f $o ] || { echo "FAILED $f"; exit 1; }
  fi
  OBJS="$OBJS $o"
done
gcc -o /tmp/kingolo $OBJS $(pkg-config --libs $PKGS) -lm
strip -o /tmp/kingolo.stripped /tmp/kingolo
ls -la /tmp/kingolo.stripped | awk "{print \"built kingolo\", \$5, \"bytes\"}"
'
