#!/usr/bin/env python3
import subprocess
import sys
import time
from pathlib import Path

sys.path.insert(0, str(Path(__file__).resolve().parent.parent))
import build

W, H = 1920, 1080
KEYMAP = {" ": "spc", "\n": "ret", ".": "dot", ",": "comma", "/": "slash", "-": "minus", "=": "equal",
          ";": "semicolon", "'": "apostrophe", "[": "bracket_left", "]": "bracket_right", "\t": "tab", "`": "grave_accent", "\\": "backslash"}
SHIFTED = {'"': "apostrophe", "(": "9", ")": "0", "_": "minus", ":": "semicolon", "<": "comma", ">": "dot",
           "!": "1", "#": "3", "~": "grave_accent", "+": "equal", "*": "8", "&": "7", "%": "5", "|": "backslash", "?": "slash", "@": "2", "$": "4", "^": "6", "{": "bracket_left", "}": "bracket_right"}


class VM:
    def __init__(self, out):
        self.out = Path(out)
        self.out.mkdir(parents=True, exist_ok=True)
        build.build()
        (build.BUILD / "serial.log").unlink(missing_ok=True)
        self.p = subprocess.Popen(build.qemu_cmd(headless=True))
        if not build.wait_for_log("desktop: ready", 150):
            raise SystemExit("desktop never came up")
        self.q = build.QMP()
        time.sleep(1)

    def ev(self, *events):
        self.q.cmd("input-send-event", events=list(events))

    def move(self, x, y):
        self.ev({"type": "abs", "data": {"axis": "x", "value": int(x * 32767 / (W - 1))}},
                {"type": "abs", "data": {"axis": "y", "value": int(y * 32767 / (H - 1))}})
        time.sleep(0.15)

    def click(self, x, y, button="left", double=False):
        self.move(x, y)
        for _ in range(2 if double else 1):
            self.ev({"type": "btn", "data": {"down": True, "button": button}})
            time.sleep(0.06)
            self.ev({"type": "btn", "data": {"down": False, "button": button}})
            time.sleep(0.1)
        time.sleep(0.4)

    def drag(self, x0, y0, x1, y1):
        self.move(x0, y0)
        self.ev({"type": "btn", "data": {"down": True, "button": "left"}})
        for i in range(1, 9):
            self.move(x0 + (x1 - x0) * i / 8, y0 + (y1 - y0) * i / 8)
        self.ev({"type": "btn", "data": {"down": False, "button": "left"}})
        time.sleep(0.4)

    def key(self, *names):
        keys = [{"type": "qcode", "data": n} for n in names]
        self.ev(*[{"type": "key", "data": {"down": True, "key": k}} for k in keys])
        time.sleep(0.05)
        self.ev(*[{"type": "key", "data": {"down": False, "key": k}} for k in reversed(keys)])
        time.sleep(0.12)

    def type(self, text):
        for ch in text:
            if ch.isupper():
                self.key("shift", ch.lower())
            elif ch in SHIFTED:
                self.key("shift", SHIFTED[ch])
            else:
                self.key(KEYMAP.get(ch, ch))
        time.sleep(0.3)

    def shot(self, name):
        time.sleep(0.8)
        path = (self.out / f"{name}.png").resolve()
        self.q.cmd("screendump", filename=str(path), format="png")
        print("shot", path.name)

    def close(self):
        self.p.kill()


def main():
    out = sys.argv[1] if len(sys.argv) > 1 else "build/qa"
    vm = VM(out)
    try:
        vm.shot("01-desktop")
        vm.click(736, 1037)
        vm.shot("02-start")
        vm.key("esc")
        vm.click(1760, 28)
        vm.shot("03-control-center")
        vm.key("esc")
        vm.key("ctrl", "k")
        vm.type("=6*7+0.5")
        vm.shot("04-search-eval")
        vm.key("esc")
        vm.key("ctrl", "alt", "t")
        vm.type("sysinfo\n")
        vm.type("run ~/projects/fizzbuzz.rk\n")
        vm.type("let xs = [3, 1, 2]; xs.sort(); print(xs)\n")
        vm.shot("05-terminal")
        vm.click(848, 1037)
        vm.shot("06-files")
        vm.click(904, 1037)
        vm.shot("07-settings")
        vm.key("ctrl", "alt", "p")
        vm.shot("08-palette")
        vm.click(1500, 600, button="right")
        vm.shot("09-context-menu")
        vm.key("esc")
    finally:
        vm.close()
    print((build.BUILD / "serial.log").read_text(errors="replace")[-1500:])


if __name__ == "__main__":
    main()
