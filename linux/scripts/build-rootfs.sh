#!/bin/sh
set -e
SRC="$1"; B=/build; R=$B/root; V=v3.25; DEV=$B/dev
MIRROR=https://dl-cdn.alpinelinux.org/alpine/$V
if [ ! -f $R/etc/alpine-release ]; then
  mkdir -p $R
  $B/apk.static --arch x86_64 -X $MIRROR/main -X $MIRROR/community -U --allow-untrusted --root $R --initdb add \
    alpine-base busybox-suid eudev seatd libinput wlroots0.20 xkeyboard-config libxkbcommon \
    chromium foot font-dejavu font-liberation font-noto mesa-dri-gallium mesa-gbm \
    linux-lts linux-firmware-none kmod e2fsprogs dosfstools ca-certificates tzdata 2>&1 | tail -2
fi
chroot $R apk add -q dbus 2>/dev/null || $B/apk.static --root $R -X $MIRROR/main -X $MIRROR/community --allow-untrusted add -q dbus
[ -x $R/usr/bin/wine ] || $B/apk.static --root $R -X $MIRROR/main -X $MIRROR/community --allow-untrusted add -q wine
printf "$MIRROR/main\n$MIRROR/community\n" > $R/etc/apk/repositories
EXTRA="git build-base cmake meson ninja pkgconf python3 py3-pip nodejs npm go rust cargo clang lld gdb strace neovim nano htop ripgrep fd jq curl wget openssh-client docker docker-cli-compose code-oss
mpv ffmpeg yt-dlp pipewire wireplumber pipewire-pulse pipewire-alsa alsa-utils libva mesa-va-gallium intel-media-driver libva-utils imv
vulkan-loader vulkan-tools mesa-vulkan-ati mesa-vulkan-intel mesa-vulkan-layers mesa-gl mesa-egl gamemode mangohud flatpak xdg-desktop-portal xdg-desktop-portal-wlr xwayland
linux-firmware-amdgpu linux-firmware-i915 linux-firmware-nvidia linux-firmware-radeon nftables font-noto-cjk font-noto-emoji font-noto gnome-software gnome-software-plugin-flatpak openjdk21-jre"
MISSING=""
for p in $EXTRA; do
  [ -e $R/lib/apk/db/installed ] && grep -qx "P:$p" $R/lib/apk/db/installed && continue
  $B/apk.static --root $R -X $MIRROR/main -X $MIRROR/community --allow-untrusted add -q $p >/dev/null 2>&1 || MISSING="$MISSING $p"
done
[ -n "$MISSING" ] && echo "not in Alpine $V:$MISSING"
chroot $R sh -c 'flatpak remote-add --if-not-exists flathub https://dl.flathub.org/repo/flathub.flatpakrepo' >/dev/null 2>&1 || true
install -m 755 $DEV/tmp/kingolo.stripped $R/usr/bin/kingolo
mkdir -p $R/usr/share/kingolo/config $R/usr/share/kingolo/wallpapers
sed -e 's/^pin("terminal");/pin("terminal");\npin("chromium");\npin("foot");\npin("code");\npin("store");\npin("steam");\npin("minecraft");\npin("office");\npin("videos");\npin("windows");/' -e "/^pin(\"snake\");/d" -e "/^pin(\"calc\");/d" -e "/^pin(\"web\");/d" -e "/^pin(\"notes\");/d" -e "/^pin(\"monitor\");/d" "$SRC/rootfs/config/shell.rk" > $R/usr/share/kingolo/config/shell.rk
cp "$SRC"/rootfs/wallpapers/* $R/usr/share/kingolo/wallpapers/ 2>/dev/null || true
cp -r "$SRC/linux/system/etc/." $R/etc/
cp -r "$SRC/linux/system/usr/." $R/usr/
chmod 755 $R/etc/kingolo/*.sh && chmod 755 $R/etc/periodic/daily/kingolo-updates && chmod 600 $R/etc/nftables.d/kingolo.nft
chroot $R sh -c 'id user >/dev/null 2>&1 || adduser -D -s /bin/sh -g "Kingolo user" user; \
  for g in video input audio seat netdev gamemode; do addgroup -S $g 2>/dev/null; addgroup user $g 2>/dev/null; done; \
  passwd -l root >/dev/null; mkdir -p /home/user/Pictures /home/user/.config/chromium/Default; \
  [ -f /home/user/.config/chromium/Default/Preferences ] || echo "{\"browser\":{\"custom_chrome_frame\":false}}" > /home/user/.config/chromium/Default/Preferences; \
  touch "/home/user/.config/chromium/First Run"; chown -R user:user /home/user'
du -sh $R | awk '{print "rootfs", $1}'
for d in proc sys dev; do mkdir -p $R/$d; mountpoint -q $R/$d || mount --rbind /$d $R/$d; done
[ -f $R/boot/initramfs-lts ] || chroot $R mkinitfs -o /boot/initramfs-lts $(ls $R/lib/modules | head -1)
[ -f "$SRC/build/hello.exe" ] && install -D -m 644 "$SRC/build/hello.exe" $R/home/user/Downloads/hello.exe && chroot $R chown -R user:user /home/user/Downloads
if [ ! -f $R/home/user/.wine/system.reg ]; then
  chroot $R su -l user -c 'export WINEDEBUG=-all WINEDLLOVERRIDES="mscoree,mshtml=" DISPLAY= WAYLAND_DISPLAY=; \
    wineboot -i >/dev/null 2>&1; wine reg add "HKCU\\Software\\Wine\\Drivers" /v Graphics /d wayland /f >/dev/null 2>&1; wineserver -w' || true
fi
chroot $R su -l user -c 'WINEDEBUG=-all DISPLAY= WAYLAND_DISPLAY= wine reg import /usr/share/kingolo/wine-kingolo.reg >/dev/null 2>&1; wineserver -w' || true
grep -c "GradientActiveTitle" $R/home/user/.wine/user.reg
ls $R/home/user/.wine/drive_c 2>/dev/null | tr '\n' ' '; echo
for d in dev sys proc; do umount -R $R/$d 2>/dev/null || true; done
ls -la $R/boot | grep -E "vmlinuz|initramfs" | awk '{print $9, $5}'
