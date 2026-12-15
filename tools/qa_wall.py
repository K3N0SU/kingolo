#!/usr/bin/env python3
import sys
sys.path.insert(0, __import__("os").path.dirname(__file__))
from qa import VM, build


def term(vm, line):
    vm.type(line + "\n")


def main():
    vm = VM(sys.argv[1] if len(sys.argv) > 1 else "build/qa-wall")
    try:
        vm.key("ctrl", "alt", "t")
        term(vm, 'theme("wallpaper", "/wallpapers/dusk-bokeh.png")')
        vm.key("super")
        vm.key("esc")
        vm.shot("01-png")
        term(vm, 'theme("wallpaper", "/wallpapers/dusk-bokeh-test.jpg")')
        vm.shot("02-jpeg")
        term(vm, 'theme("wall.style", "peak"); theme("wall.forest", false); theme("wall.ring_size", 1.6); theme("wall.sky_low", "#ff7a59"); theme("wall.ring_color", "#ffd166"); theme("wall.snow", 0.4)')
        vm.shot("03-custom-peak")
        term(vm, 'theme("wall.style", "gradient"); theme("wall.grad_a", "#0f172a"); theme("wall.grad_b", "#14b8a6"); theme("wall.grad_angle", 120)')
        vm.shot("04-gradient")
        vm.click(904, 1037)
        vm.click(150, 260)
        vm.shot("05-settings")
    finally:
        vm.close()
    log = (build.BUILD / "serial.log").read_text(errors="replace")
    print("\n".join(l for l in log.splitlines() if "wallpaper" in l or "vfs" in l or "settings" in l or "error" in l.lower()))


if __name__ == "__main__":
    main()
