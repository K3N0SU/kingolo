import os
import sys
import time

os.environ["KINGOLO_SCREENS"] = "2"
import qa_linux


def shot(vm, name, head):
    time.sleep(1)
    path = (vm.out / f"{name}.png").resolve()
    vm.q.cmd("screendump", filename=str(path), format="png", device="video0", head=head)
    print("shot", path.name)


vm = qa_linux.LinuxVM(sys.argv[1] if len(sys.argv) > 1 else "build/qa-linux-dual")
try:
    log = qa_linux.LOG.read_text(errors="replace")
    print("\n".join(l for l in log.splitlines() if l.startswith(("display:", "desktop:"))))
    shot(vm, "head0", 0)
    shot(vm, "head1", 1)
    vm.key("ctrl", "k")
    vm.type("foot")
    vm.key("ret")
    time.sleep(6)
    vm.type("sysctl kernel.kptr_restrict kernel.unprivileged_bpf_disabled fs.protected_regular; ls /proc | grep -c '^[0-9]'; id; mpv --version | head -1; git --version; vulkaninfo --summary 2>/dev/null | grep -m1 apiVersion; flatpak remotes\n")
    time.sleep(4)
    shot(vm, "head0-foot", 0)
finally:
    vm.p.kill()
