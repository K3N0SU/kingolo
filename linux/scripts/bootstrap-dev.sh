#!/bin/sh
set -e
B=/build; R=$B/dev; V=v3.25
mkdir -p $R
cd $B
[ -x apk.static ] || { curl -sSL -o apk.tgz https://dl-cdn.alpinelinux.org/alpine/$V/main/x86_64/apk-tools-static-3.0.12-r0.apk; tar -xzf apk.tgz sbin/apk.static 2>/dev/null; mv sbin/apk.static .; }
if [ ! -f $R/etc/alpine-release ]; then
  ./apk.static --arch x86_64 -X https://dl-cdn.alpinelinux.org/alpine/$V/main -U --allow-untrusted --root $R --initdb add alpine-base >/dev/null
fi
printf "https://dl-cdn.alpinelinux.org/alpine/$V/main\nhttps://dl-cdn.alpinelinux.org/alpine/$V/community\n" > $R/etc/apk/repositories
cp -L /etc/resolv.conf $R/etc/resolv.conf
for d in proc sys dev; do mountpoint -q $R/$d || mount --rbind /$d $R/$d; done
chroot $R apk update >/dev/null
chroot $R apk search wlroots | head -20
