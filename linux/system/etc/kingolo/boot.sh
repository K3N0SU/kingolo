#!/bin/sh
mountpoint -q /proc || mount -t proc proc /proc
mount -o remount,hidepid=invisible /proc 2>/dev/null
mountpoint -q /sys || mount -t sysfs sys /sys
mount -t devtmpfs dev /dev 2>/dev/null
mkdir -p /dev/pts /dev/shm /run /tmp
mount -t devpts -o gid=5,mode=620 devpts /dev/pts
mount -t tmpfs -o mode=1777,nosuid,nodev,noexec shm /dev/shm
mount -t tmpfs -o mode=755,nosuid,nodev run /run
mount -t tmpfs -o mode=1777,nosuid,nodev tmp /tmp
mount -o remount,rw /
[ -d /sys/firmware/efi/efivars ] && mount -t efivarfs efivarfs /sys/firmware/efi/efivars 2>/dev/null
hostname -F /etc/hostname
dmesg -n 1

udevd --daemon
udevadm trigger --type=subsystems --action=add
udevadm trigger --type=devices --action=add
udevadm settle --timeout=15

ip link set lo up
command -v nft >/dev/null && nft -f /etc/nftables.d/kingolo.nft 2>/dev/null
for dev in /sys/class/net/*; do
    n=${dev##*/}
    [ "$n" = lo ] && continue
    ip link set "$n" up
    udhcpc -b -S -i "$n" -s /usr/share/udhcpc/default.script >/dev/null 2>&1
done
sysctl -q -p /etc/sysctl.d/kingolo.conf 2>/dev/null
command -v nft >/dev/null && nft -f /etc/nftables.d/kingolo.nft 2>/dev/null
chmod 700 /root 2>/dev/null
crond -b -L /var/log/crond.log 2>/dev/null

mkdir -p /run/dbus && dbus-uuidgen --ensure && dbus-daemon --system
seatd -g video >/var/log/seatd.log 2>&1 &
hwclock -s -u 2>/dev/null
exit 0
