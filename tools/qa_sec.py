#!/usr/bin/env python3
import os, sys
sys.path.insert(0, os.path.dirname(__file__))
from qa import VM, build

vm = VM(sys.argv[1] if len(sys.argv) > 1 else "build/qa-sec")
try:
    vm.click(904, 1037)
    vm.click(576, 330 + 4 * 46)
    vm.shot("01-security")
    vm.click(900, 470); vm.type("hunter22")
    vm.click(900, 520); vm.type("hunter22")
    vm.shot("02-typed")
    vm.key("ret")
    vm.shot("03-saved")
    vm.key("meta_l", "l")
    vm.shot("04-locked")
    vm.type("wrong\n")
    vm.shot("05-wrong")
    vm.type("hunter22\n")
    vm.shot("06-unlocked")
finally:
    vm.close()
log = (build.BUILD / "serial.log").read_text(errors="replace")
print("\n".join(l for l in log.splitlines() if any(k in l for k in ("harden", "wc:", "sensors", "lock", "fault", "panic", "exception"))))
