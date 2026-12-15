import sys, time
sys.path.insert(0, "tools")
import qa_linux as ql
from PIL import Image

def title_bar(path):
    im = Image.open(path).convert("RGB"); W, H = im.size; px = im.load()
    for y in range(60, H - 100, 2):
        run = 0
        for x in range(0, W, 2):
            r, g, b = px[x, y]
            if abs(r - 67) < 25 and abs(g - 56) < 25 and abs(b - 202) < 30:
                run += 1
                if run > 40: return x + 120, y
            else: run = 0
    return None

vm = ql.LinuxVM("build/qa-linux-drag")
try:
    assert ql.wait_for("desktop: ready", 240); time.sleep(5)
    vm.key("meta_l", "t"); time.sleep(2)
    vm.type("wine ~/Downloads/hello.exe"); vm.key("ret"); time.sleep(20)
    vm.shot("a"); p = title_bar("build/qa-linux-drag/a.png"); print("title at", p)
    if p:
        vm.move(p[0], p[1]); time.sleep(0.5)
        vm.ev({"type": "btn", "data": {"down": True, "button": "left"}}); time.sleep(1.0)
        for i in range(1, 21):
            vm.move(p[0] + 15 * i, p[1] + 12 * i); time.sleep(0.05)
        time.sleep(0.5)
        vm.ev({"type": "btn", "data": {"down": False, "button": "left"}}); time.sleep(1.5)
        vm.shot("b"); print("title now at", title_bar("build/qa-linux-drag/b.png"))
finally:
    vm.close()
