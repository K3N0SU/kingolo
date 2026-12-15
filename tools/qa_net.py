#!/usr/bin/env python3
import os, sys, time
sys.path.insert(0, os.path.dirname(__file__))
from qa import VM, build

vm = VM(sys.argv[1] if len(sys.argv) > 1 else "build/qa-net")
try:
    time.sleep(3)
    vm.key("ctrl", "alt", "t")
    vm.type("net\n")
    vm.type("ping 10.0.2.2\n")
    time.sleep(5)
    vm.type("host example.com\n")
    time.sleep(4)
    vm.shot("01-terminal")
    vm.type("web http://info.cern.ch/hypertext/WWW/TheProject.html\n")
    time.sleep(10)
    vm.shot("02-web")
finally:
    vm.close()
log = (build.BUILD / "serial.log").read_text(errors="replace")
print("\n".join(l for l in log.splitlines() if any(k in l for k in ("net", "e1000", "dhcp", "pci", "fault", "panic", "tcp", "dns"))))
