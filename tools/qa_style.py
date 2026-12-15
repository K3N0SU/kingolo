import sys
import time

import qa

STEPS = [("liquid", "02-liquid"), ("crystal", "05-crystal"), ("classic", "06-classic"), ("minimal", "07-minimal")]


def preset(vm, name):
    vm.key("meta_l", "t")
    time.sleep(1.5)
    vm.type(f'theme("preset", "{name}")\n')
    time.sleep(4)


def main():
    vm = qa.VM(sys.argv[1] if len(sys.argv) > 1 else "build/qa-style")
    try:
        vm.shot("01-kingolo")
        preset(vm, "liquid")
        vm.key("meta_l", "e")
        time.sleep(1.5)
        vm.move(600, 300)
        vm.shot("02-liquid")
        vm.key("meta_l", "i")
        time.sleep(1.5)
        vm.key("meta_l", "up")
        time.sleep(1)
        vm.click(100, 186)
        vm.shot("03-glass-page")
        vm.click(100, 232)
        vm.shot("04-layout-page")
        vm.key("meta_l", "d")
        time.sleep(1)
        vm.move(930, 1037)
        time.sleep(1)
        vm.shot("04b-dock")
        vm.key("meta_l", "d")
        time.sleep(1)
        for name, shot in STEPS[1:]:
            preset(vm, name)
            vm.move(1200, 700)
            vm.shot(shot)
    finally:
        vm.close()


if __name__ == "__main__":
    main()
