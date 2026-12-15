#!/bin/sh
set -e
OUT="$1"; B=/build; R=$B/root; DEV=$B/dev; W=$B/img
mkdir -p $W $DEV/mnt/root $DEV/mnt/img
mountpoint -q $DEV/mnt/root || mount --bind $R $DEV/mnt/root
mountpoint -q $DEV/mnt/img || mount --bind $W $DEV/mnt/img
chroot $DEV apk add -q ukify sfdisk binutils 2>&1 | tail -1
chroot $DEV sh -c '
set -e
cd /mnt/img
R=/mnt/root
K=$(ls $R/lib/modules | head -1)
cat > os-release <<OS
NAME="Kingolo"
ID=kingolo
PRETTY_NAME="Kingolo Linux"
VERSION_ID=0.4
OS
ukify build --linux=$R/boot/vmlinuz-lts --initrd=$R/boot/initramfs-lts --os-release=@os-release \
  --cmdline="root=LABEL=KINGOLO rootfstype=ext4 rw quiet loglevel=3 modules=sd-mod,usb-storage,ext4,nvme,virtio_blk" \
  --stub=/usr/lib/systemd/boot/efi/linuxx64.efi.stub --output=kingolo.efi >/dev/null
rm -f esp.img root.img
mkfs.vfat -C -n KINGOLO-ESP esp.img 262144 >/dev/null
mmd -i esp.img ::/EFI ::/EFI/BOOT
mcopy -i esp.img kingolo.efi ::/EFI/BOOT/BOOTX64.EFI
SZ=$(du -sm $R | cut -f1); SZ=$((SZ * 13 / 10 + 512))
mkfs.ext4 -q -L KINGOLO -d $R root.img ${SZ}M
TOTAL=$((1 + 256 + SZ + 1))
rm -f disk.img; truncate -s ${TOTAL}M disk.img
printf "label: gpt\nstart=1MiB, size=256MiB, type=uefi, name=ESP\nstart=257MiB, size=${SZ}MiB, type=linux, name=KINGOLO\n" | sfdisk -q disk.img
dd if=esp.img of=disk.img bs=1M seek=1 conv=notrunc status=none
dd if=root.img of=disk.img bs=1M seek=257 conv=notrunc status=none
ls -la disk.img kingolo.efi | awk "{print \$9, \$5}"
'
cp $W/disk.img "$OUT"
