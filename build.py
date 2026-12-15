#!/usr/bin/env python3
import json
import os
import shutil
import socket
import subprocess
import sys
import time
from concurrent.futures import ThreadPoolExecutor
from pathlib import Path

ROOT = Path(__file__).resolve().parent
BUILD = ROOT / "build"
OBJ = BUILD / "obj"
GEN = BUILD / "gen"
ESP = BUILD / "esp"
EFI = ESP / "EFI" / "BOOT" / "BOOTX64.EFI"

CC = os.environ.get("CC", "gcc")
NASM = os.environ.get("NASM", "nasm")
QEMU_DIRS = [Path(r"C:\Program Files\qemu"), Path("/usr/share/qemu"), Path("/usr/local/share/qemu")]


def gcc_include():
    return subprocess.check_output([CC, "-print-file-name=include"], text=True).strip()


CFLAGS = [
    "-std=gnu11", "-O2", "-g0",
    "-ffreestanding", "-fno-stack-protector", "-fno-stack-check", "-mno-stack-arg-probe",
    "-mno-red-zone", "-fshort-wchar", "-fno-math-errno", "-fno-asynchronous-unwind-tables",
    "-fno-tree-loop-distribute-patterns", "-fno-common", "-msse2",
    "-Wall", "-Wextra", "-Wno-unused-parameter", "-Wno-sign-compare",
    "-nostdinc", "-DROOK_NO_OS", "-DKINGOLO",
    "-Iinclude", "-Ilibc/include", "-Ikernel", "-Irook",
]
LDFLAGS = [
    "-nostdlib", "-Wl,--subsystem,10", "-Wl,-e,efi_main", "-Wl,--dynamicbase",
    "-Wl,--image-base,0x40000000", "-Wl,--no-insert-timestamp",
]


def sources():
    srcs = sorted(ROOT.glob("boot/*.c")) + sorted(p for p in ROOT.glob("kernel/**/*.c") if not (os.environ.get("KINGOLO_NO_NET") and ("net" in p.parts or p.name == "e1000.c"))) + sorted(ROOT.glob("rook/*.c"))
    srcs.append(gen_initfs())
    return srcs, sorted(ROOT.glob("kernel/**/*.asm"))


def gen_initfs():
    GEN.mkdir(parents=True, exist_ok=True)
    out = GEN / "initfs.c"
    lines = ['#include "fs/initfs.h"', ""]
    entries = []
    for i, p in enumerate(sorted(x for x in (ROOT / "rootfs").rglob("*") if x.is_file() and "wallpapers" not in x.parts)):
        data = p.read_bytes()
        rel = "/" + p.relative_to(ROOT / "rootfs").as_posix()
        body = ",".join(str(b) for b in data) or "0"
        lines.append(f"static const unsigned char f{i}[] = {{{body}}};")
        entries.append(f'    {{"{rel}", f{i}, {len(data)}}},')
    lines.append("const InitFile initfs_files[] = {")
    lines += entries
    lines.append("    {0, 0, 0},")
    lines.append("};")
    text = "\n".join(lines) + "\n"
    if not out.exists() or out.read_text() != text:
        out.write_text(text)
    return out


def stage_boot_volume():
    dest = ESP / "kingolo"
    (dest / "config").mkdir(parents=True, exist_ok=True)
    (dest / "wallpapers").mkdir(exist_ok=True)
    shutil.copy2(ROOT / "rootfs" / "config" / "shell.rk", dest / "config" / "shell.rk")
    for img in sorted((ROOT / "rootfs" / "wallpapers").glob("*")):
        out = dest / "wallpapers" / img.name
        if not out.exists() or out.stat().st_mtime < img.stat().st_mtime:
            shutil.copy2(img, out)


def obj_for(src):
    rel = src.relative_to(ROOT) if ROOT in src.parents else Path("gen") / src.name
    return OBJ / (str(rel).replace("\\", "_").replace("/", "_") + ".o")


def stale(src, obj, deps):
    if not obj.exists():
        return True
    t = obj.stat().st_mtime
    return src.stat().st_mtime > t or any(d.stat().st_mtime > t for d in deps)


def build():
    OBJ.mkdir(parents=True, exist_ok=True)
    EFI.parent.mkdir(parents=True, exist_ok=True)
    csrc, asrc = sources()
    headers = list(ROOT.glob("**/*.h"))
    flags = CFLAGS + (["-DKINGOLO_NO_NET"] if os.environ.get("KINGOLO_NO_NET") else [])
    jobs = []
    for s in csrc:
        o = obj_for(s)
        if stale(s, o, headers):
            jobs.append([CC] + flags + ["-c", str(s), "-o", str(o)])
    for s in asrc:
        o = obj_for(s)
        if stale(s, o, []):
            jobs.append([NASM, "-f", "win64", str(s), "-o", str(o)])

    def run(cmd):
        r = subprocess.run(cmd, cwd=ROOT, capture_output=True, text=True)
        return cmd, r

    failed = False
    with ThreadPoolExecutor(max_workers=os.cpu_count() or 4) as ex:
        for cmd, r in ex.map(run, jobs):
            msg = (r.stdout + r.stderr).strip()
            if msg:
                print(msg)
            if r.returncode != 0:
                failed = True
    if failed:
        sys.exit("build failed")

    objs = [str(obj_for(s)) for s in csrc + asrc]
    r = subprocess.run([CC] + LDFLAGS + objs + ["-lgcc", "-o", str(EFI)], cwd=ROOT, capture_output=True, text=True)
    if r.returncode != 0:
        print(r.stdout + r.stderr)
        sys.exit("link failed")
    stage_boot_volume()
    print(f"built {EFI.relative_to(ROOT)} ({EFI.stat().st_size // 1024} KiB, {len(jobs)} compiled)")


def firmware():
    for d in QEMU_DIRS:
        code = d / "share" / "edk2-x86_64-code.fd" if (d / "share").exists() else d / "edk2-x86_64-code.fd"
        if code.exists():
            vars_src = code.parent / "edk2-i386-vars.fd"
            return code, vars_src
    sys.exit("could not find edk2-x86_64-code.fd (install QEMU)")


def qemu_exe():
    for d in QEMU_DIRS:
        exe = d / "qemu-system-x86_64.exe"
        if exe.exists():
            return str(exe)
    return shutil.which("qemu-system-x86_64") or sys.exit("qemu-system-x86_64 not found")


def qemu_cmd(headless, qmp_port=4445, screens=None):
    screens = screens or int(os.environ.get("KINGOLO_SCREENS", "1"))
    code, vars_src = firmware()
    vars_copy = BUILD / "vars.fd"
    if not vars_copy.exists():
        shutil.copy(vars_src, vars_copy)
    cmd = [
        qemu_exe(),
        "-machine", "q35,vmport=on", "-m", "1024", "-cpu", "max",
        "-accel", "whpx,kernel-irqchip=off", "-accel", "tcg",
        "-drive", f"if=pflash,format=raw,readonly=on,file={code}",
        "-drive", f"if=pflash,format=raw,file={vars_copy}",
        "-drive", f"format=raw,file=fat:rw:{ESP}",
        "-serial", f"file:{BUILD / 'serial.log'}",
        "-qmp", f"tcp:127.0.0.1:{qmp_port},server,nowait",
        "-netdev", "user,id=n0", "-device", "e1000,netdev=n0,romfile=", "-rtc", "base=localtime",
    ]
    if screens > 1:
        cmd += ["-vga", "none", "-device", f"virtio-vga,id=video0,max_outputs={screens},xres=1920,yres=1080"]
        for i in range(screens):
            cmd += ["-device", f"virtio-tablet-pci,display=video0,head={i}"]
    if headless:
        cmd += ["-display", "none"]
    elif screens > 1:
        cmd += ["-display", "sdl"]
    return cmd


def linux_cmd(screens=1, qmp_port=4446):
    img = BUILD / "linux" / "kingolo-linux.img"
    if not img.exists():
        raise SystemExit("build/linux/kingolo-linux.img is missing. Download it from the Releases page and unpack it there, or build it (see README).")
    code, vars_src = firmware()
    vars_copy = BUILD / "vars-linux.fd"
    if not vars_copy.exists():
        shutil.copy(vars_src, vars_copy)
    cmd = [
        qemu_exe(), "-machine", "q35", "-m", "4096", "-smp", "4", "-cpu", "max",
        "-accel", "whpx,kernel-irqchip=off", "-accel", "tcg",
        "-drive", f"if=pflash,format=raw,readonly=on,file={code}",
        "-drive", f"if=pflash,format=raw,file={vars_copy}",
        "-drive", f"if=virtio,format=raw,file={img}",
        "-device", "qemu-xhci", "-device", "usb-kbd",
        "-netdev", "user,id=n0", "-device", "virtio-net-pci,netdev=n0,romfile=",
        "-serial", f"file:{BUILD / 'linux' / 'serial.log'}",
        "-qmp", f"tcp:127.0.0.1:{qmp_port},server,nowait", "-rtc", "base=localtime",
    ]
    if screens > 1:
        cmd += ["-vga", "none", "-device", f"virtio-vga,id=video0,max_outputs={screens},xres=1920,yres=1080"]
        for i in range(screens):
            cmd += ["-device", f"virtio-tablet-pci,display=video0,head={i}"]
        cmd += ["-display", "sdl"]
    else:
        cmd += ["-device", "VGA,xres=1920,yres=1080,vgamem_mb=64", "-device", "usb-tablet"]
    return cmd


class QMP:
    def __init__(self, port=4445, timeout=30):
        deadline = time.time() + timeout
        while True:
            try:
                self.s = socket.create_connection(("127.0.0.1", port), timeout=5)
                break
            except OSError:
                if time.time() > deadline:
                    raise
                time.sleep(0.3)
        self.f = self.s.makefile("rw")
        self.f.readline()
        self.cmd("qmp_capabilities")

    def cmd(self, name, **args):
        self.f.write(json.dumps({"execute": name, "arguments": args}) + "\n")
        self.f.flush()
        while True:
            msg = json.loads(self.f.readline())
            if "return" in msg or "error" in msg:
                return msg


def wait_for_log(text, timeout):
    log = BUILD / "serial.log"
    deadline = time.time() + timeout
    while time.time() < deadline:
        if log.exists() and text in log.read_text(errors="replace"):
            return True
        time.sleep(0.5)
    return False


def main():
    args = sys.argv[1:]
    build()
    if not args:
        return
    try:
        (BUILD / "serial.log").unlink(missing_ok=True)
    except PermissionError:
        pass
    if args[0] == "run":
        n = int(args[args.index("--screens") + 1]) if "--screens" in args else None
        subprocess.Popen(qemu_cmd(headless=False, screens=n))
    elif args[0] == "run-linux":
        n = int(args[args.index("--screens") + 1]) if "--screens" in args else 1
        subprocess.Popen(linux_cmd(n))
    elif args[0] == "headless":
        subprocess.call(qemu_cmd(headless=True))
    elif args[0] == "shot":
        out = Path(args[1] if len(args) > 1 else BUILD / "shot.png").resolve()
        wait = float(args[2]) if len(args) > 2 else 120
        p = subprocess.Popen(qemu_cmd(headless=True))
        try:
            ok = wait_for_log("desktop: ready", wait)
            time.sleep(1.5)
            q = QMP()
            r = q.cmd("screendump", filename=str(out), format="png")
            print("screendump:", r, "ready" if ok else "(desktop never reported ready)")
        finally:
            p.kill()
        print((BUILD / "serial.log").read_text(errors="replace")[-3000:])


if __name__ == "__main__":
    main()
