#!/usr/bin/env python3
import sys
sys.path.insert(0, __import__("os").path.dirname(__file__))
from qa import VM, build

vm = VM(sys.argv[1] if len(sys.argv) > 1 else "build/qa-wall")
try:
    vm.shot("06-after-reboot")
    vm.click(904, 1037)
    vm.click(576, 330)
    vm.shot("07-wallpaper-page")
    vm.click(1104, 328)
    vm.shot("08-image-picker")
    vm.click(770, 328)
    vm.shot("09-landscape-controls")
finally:
    vm.close()
log = (build.BUILD / "serial.log").read_text(errors="replace")
print("\n".join(l for l in log.splitlines() if "wallpaper" in l or "vfs" in l or "settings" in l))
