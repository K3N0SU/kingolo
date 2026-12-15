#!/bin/sh
U=user
mkdir -p /run/user/1000 && chown $U:$U /run/user/1000 && chmod 700 /run/user/1000
while [ ! -S /run/seatd.sock ]; do sleep 0.1; done
for f in kingolo chromium foot wine; do touch /tmp/$f.log; chown $U:$U /tmp/$f.log; done
[ -c /dev/ttyS0 ] && ! pgrep -f "tail -F /tmp/kingolo.log" >/dev/null && { tail -q -F /tmp/kingolo.log /tmp/chromium.log /tmp/foot.log /tmp/wine.log >/dev/ttyS0 2>/dev/null & }
R=pixman
D=$(readlink /sys/class/drm/card0/device/driver 2>/dev/null)
case "$D" in *amdgpu*|*i915*|*xe*|*nouveau*|*radeon*|*nvidia*) R=gles2 ;; esac
su -l $U -s /bin/sh -c "export XDG_RUNTIME_DIR=/run/user/1000 WLR_RENDERER=$R XDG_SESSION_TYPE=wayland XDG_CURRENT_DESKTOP=Kingolo; \
  command -v pipewire >/dev/null && { pipewire >/tmp/audio.log 2>&1 & sleep 0.5; wireplumber >>/tmp/audio.log 2>&1 & pipewire-pulse >>/tmp/audio.log 2>&1 & }; \
  (flatpak remote-add --user --if-not-exists flathub https://dl.flathub.org/repo/flathub.flatpakrepo >/tmp/flatpak.log 2>&1 &); \
  exec dbus-run-session /usr/bin/kingolo >>/tmp/kingolo.log 2>&1"
case $? in
    10) poweroff ;;
    11) reboot ;;
    *) sleep 1 ;;
esac
