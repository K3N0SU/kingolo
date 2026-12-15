import os
import sys
import time
from pathlib import Path

os.environ["KINGOLO_SCREENS"] = "2"
import qa

build = qa.build


class Dual(qa.VM):
    def move_on(self, head, x, y):
        self.q.cmd("input-send-event", device="video0", head=head, events=[
            {"type": "abs", "data": {"axis": "x", "value": int(x * 32767 / 1919)}},
            {"type": "abs", "data": {"axis": "y", "value": int(y * 32767 / 1079)}},
        ])
        time.sleep(0.2)

    def click_on(self, head, x, y, button="left"):
        self.move_on(head, x, y)
        for down in (True, False):
            self.q.cmd("input-send-event", device="video0", head=head, events=[{"type": "btn", "data": {"down": down, "button": button}}])
            time.sleep(0.08)
        time.sleep(0.4)

    def shot_head(self, name, head):
        time.sleep(0.8)
        path = (self.out / f"{name}.png").resolve()
        self.q.cmd("screendump", filename=str(path), format="png", device="video0", head=head)
        print("shot", path.name)


def main():
    out = sys.argv[1] if len(sys.argv) > 1 else "build/qa-dual"
    (build.BUILD / "vars.fd").unlink(missing_ok=True)
    vm = Dual(out)
    try:
        log = (build.BUILD / "serial.log").read_text(errors="replace")
        heads = [l for l in log.splitlines() if l.startswith(("vgpu:", "vinput:", "desktop:", "input:"))]
        print("\n".join(heads))
        vm.shot_head("head0-start", 0)
        vm.shot_head("head1-start", 1)
        vm.move_on(1, 960, 540)
        vm.key("ctrl", "alt", "t")
        time.sleep(1.5)
        vm.type("about\n")
        vm.shot_head("head1-terminal", 1)
        vm.click_on(1, 900, 300)
        vm.key("meta_l", "up")
        vm.shot_head("head1-maximized", 1)
        vm.move_on(0, 960, 540)
        vm.key("meta_l", "e")
        time.sleep(1)
        vm.shot_head("head0-files", 0)
        vm.shot_head("head1-final", 1)
        log = (build.BUILD / "serial.log").read_text(errors="replace")
        print("panics:", log.count("panic"))
    finally:
        vm.close()


if __name__ == "__main__":
    main()
