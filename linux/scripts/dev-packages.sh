#!/bin/sh
set -e
R=/build/dev
for d in proc sys dev; do mountpoint -q $R/$d || mount --rbind /$d $R/$d; done
chroot $R apk add -q build-base pkgconf meson ninja wlroots0.20-dev wayland-dev wayland-protocols libxkbcommon-dev \
  pixman-dev libinput-dev libdrm-dev eudev-dev seatd chromium font-dejavu font-noto mesa-dri-gallium xkeyboard-config \
  linux-lts linux-firmware-none systemd-efistub squashfs-tools e2fsprogs dosfstools mtools 2>&1 | tail -3
chroot $R sh -c 'pkg-config --modversion wlroots-0.20 wayland-server pixman-1 libinput; chromium --version; ls /boot; ls /usr/lib/systemd/boot/efi 2>/dev/null'
