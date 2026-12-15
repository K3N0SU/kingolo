#!/usr/bin/env python3
import sys
import time
from pathlib import Path

sys.path.insert(0, str(Path(__file__).resolve().parent))
from qa import VM


def launch(vm, name):
    vm.key("ctrl", "k")
    vm.type(name)
    time.sleep(0.3)
    vm.key("ret")
    time.sleep(1.2)


def main():
    out = sys.argv[1] if len(sys.argv) > 1 else "build/tour"
    vm = VM(out)
    try:
        time.sleep(4)
        vm.shot("00-desktop")
        vm.click(1000, 500, button="right")
        vm.shot("01-desktop-menu")
        vm.key("esc")
        vm.key("meta_l")
        vm.shot("02-start-home")
        for i, tab in enumerate(["apps", "files", "settings", "power"]):
            vm.click(1000 - 280 + 16 + 60, 1080 - 54 - 24 - 22 - 560 + 96 + (i + 1) * 48 + 20)
            vm.shot(f"03-start-{tab}")
        vm.key("esc")
        vm.click(1790, 28)
        vm.shot("04-control-center")
        vm.key("esc")
        vm.key("ctrl", "k")
        vm.type("set")
        vm.shot("05-search")
        vm.key("esc")
        for app in ["terminal", "files", "settings", "monitor", "notes", "calculator", "web", "about", "snake"]:
            launch(vm, app)
            vm.shot(f"10-{app}")
            vm.key("meta_l", "up")
            vm.shot(f"11-{app}-max")
            if app == "settings":
                for s in range(8):
                    vm.click(120, 56 + 42 + 16 + s * 46 + 20)
                    vm.shot(f"12-settings-{s}")
            if app == "terminal":
                vm.type("help\n")
                vm.shot("12-terminal-help")
                vm.type("sysinfo\n")
                vm.shot("12-terminal-sysinfo")
            vm.key("alt", "f4")
        launch(vm, "files")
        launch(vm, "notes")
        launch(vm, "terminal")
        vm.key("meta_l", "left")
        vm.shot("20-snap-left")
        vm.ev({"type": "key", "data": {"down": True, "key": {"type": "qcode", "data": "alt"}}})
        vm.key("tab")
        vm.shot("21-alt-tab")
        vm.ev({"type": "key", "data": {"down": False, "key": {"type": "qcode", "data": "alt"}}})
        vm.key("ctrl", "meta_l", "right")
        vm.shot("22-desktop-2")
        vm.key("ctrl", "meta_l", "left")
        vm.key("meta_l", "l")
        vm.shot("23-lock")
    finally:
        vm.close()


if __name__ == "__main__":
    main()
