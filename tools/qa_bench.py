import re
import sys
import time

import qa
build = qa.build


def results(after):
    log = (build.BUILD / "serial.log").read_text(errors="replace")
    return [l.split("bench: ", 1)[1] for l in log[after:].splitlines() if "bench: " in l]


def run_bench(vm, label):
    mark = len((build.BUILD / "serial.log").read_text(errors="replace"))
    vm.type("bench\n")
    deadline = time.time() + 120
    while time.time() < deadline:
        r = results(mark)
        if any(l.startswith("dock") for l in r):
            print(f"[{label}]")
            for l in r:
                print("  " + l)
            return r
        time.sleep(1)
    print(f"[{label}] no result")
    return []


def main():
    vm = qa.VM(sys.argv[1] if len(sys.argv) > 1 else "build/qa-bench")
    try:
        vm.key("meta_l", "e")
        time.sleep(1.5)
        vm.key("meta_l", "i")
        time.sleep(1.5)
        vm.key("ctrl", "alt", "t")
        time.sleep(1.5)
        run_bench(vm, "kingolo")
        vm.type('theme("preset", "liquid")\n')
        time.sleep(3)
        run_bench(vm, "liquid")
        vm.shot("bench")
        vm.type('theme("preset", "kingolo")\n')
        time.sleep(2)
    finally:
        vm.close()


if __name__ == "__main__":
    main()
