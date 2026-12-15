#!/usr/bin/env python3
import os, subprocess, sys, time
from pathlib import Path
sys.path.insert(0, os.path.dirname(__file__))
import qa
from qa import build

IMG = build.ROOT / "build" / "linux" / "kingolo-linux.img"
LOG = build.ROOT / "build" / "linux" / "serial.log"


def wait_for(text, timeout):
    end = time.time() + timeout
    while time.time() < end:
        if LOG.exists() and text in LOG.read_text(errors="replace"):
            return True
        time.sleep(0.5)
    return False


class LinuxVM(qa.VM):
    def __init__(self, out, mem="4096"):
        self.out = Path(out)
        self.out.mkdir(parents=True, exist_ok=True)
        code, vars_src = build.firmware()
        vars_copy = build.ROOT / "build" / "linux" / "vars.fd"
        if not vars_copy.exists():
            import shutil
            shutil.copy(vars_src, vars_copy)
        LOG.unlink(missing_ok=True)
        cmd = [build.qemu_exe(), "-machine", "q35", "-m", mem, "-smp", "4", "-cpu", "max",
               "-accel", "whpx,kernel-irqchip=off", "-accel", "tcg",
               "-drive", f"if=pflash,format=raw,readonly=on,file={code}",
               "-drive", f"if=pflash,format=raw,file={vars_copy}",
               "-drive", f"if=virtio,format=raw,file={IMG}",
               *(["-device", "VGA,xres=1920,yres=1080,vgamem_mb=64"] if int(os.environ.get("KINGOLO_SCREENS", "1")) < 2 else
                 ["-vga", "none", "-device", f"virtio-vga,id=video0,max_outputs={os.environ['KINGOLO_SCREENS']},xres=1920,yres=1080"]),
               "-device", "qemu-xhci", "-device", "usb-tablet", "-device", "usb-kbd",
               "-netdev", "user,id=n0", "-device", "virtio-net-pci,netdev=n0,romfile=",
               "-serial", f"file:{LOG}", "-qmp", "tcp:127.0.0.1:4445,server,nowait",
               "-rtc", "base=localtime", "-display", "none"]
        self.p = subprocess.Popen(cmd)
        if not wait_for("desktop: ready", 240):
            self.p.kill()
            raise SystemExit("desktop never came up")
        self.q = build.QMP()
        time.sleep(2)


if __name__ == "__main__":
    vm = LinuxVM(sys.argv[1] if len(sys.argv) > 1 else "build/qa-linux")
    try:
        vm.shot("01-desktop")
        vm.key("ctrl", "k")
        vm.type("chromium")
        vm.key("ret")
        time.sleep(30)
        vm.shot("02-chromium")
        vm.key("ctrl", "l")
        vm.type("example.com")
        vm.key("ret")
        time.sleep(10)
        vm.shot("03-page")
        vm.key("meta_l", "k")
        time.sleep(0.5)
        vm.type("linux terminal")
        vm.key("ret")
        time.sleep(6)
        vm.type("uname -sr; grep PRETTY /etc/os-release; free -m | head -2\n")
        time.sleep(2)
        vm.shot("04-terminal")
        vm.key("meta_l", "left")
        time.sleep(1)
        vm.shot("05-snapped")
        vm.ev({"type": "key", "data": {"down": True, "key": {"type": "qcode", "data": "alt"}}})
        time.sleep(0.1)
        vm.key("tab")
        time.sleep(0.8)
        vm.shot("06-alttab")
        vm.ev({"type": "key", "data": {"down": False, "key": {"type": "qcode", "data": "alt"}}})
        time.sleep(1)
        vm.key("meta_l", "right")
        time.sleep(1)
        vm.shot("07-side-by-side")
        vm.key("meta_l", "s"); time.sleep(0.8); vm.type("windows notepad"); time.sleep(0.5); vm.key("ret")
        time.sleep(25)
        vm.type("Typed into Notepad, a Windows program, inside Kingolo.")
        time.sleep(1)
        vm.shot("08-wine-notepad")
        vm.key("meta_l", "t"); time.sleep(2)
        vm.type("wine ~/Downloads/hello.exe"); vm.key("ret")
        time.sleep(15)
        vm.shot("09-wine-exe")
        vm.key("meta_l", "d"); time.sleep(1)
        vm.key("ctrl", "k"); time.sleep(0.8); vm.type("windows apps"); time.sleep(0.5); vm.key("ret")
        time.sleep(15)
        vm.shot("10-winefile")
    finally:
        vm.close()
    print(LOG.read_text(errors="replace")[-2500:])
