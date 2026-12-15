# Kingolo

A desktop operating system for x86-64 PCs, written from scratch in C. Almost every part of the desktop can be restyled or scripted while it runs. It comes in two editions that share the same desktop code:

- **Kingolo** boots straight from UEFI firmware onto bare metal. The kernel, drivers, network stack and desktop are all its own.
- **Kingolo Linux** runs the same desktop as a Wayland compositor on the Linux kernel, so real Linux apps such as Chromium open as Kingolo windows.

![Kingolo desktop](docs/desktop.png)

## What is in it

**Boot and kernel**
- A single UEFI executable: it reads the GOP framebuffer, the memory map, ACPI tables and any files under `\kingolo\` on the boot drive, then exits boot services and runs on bare metal.
- GDT/IDT, the 8259 PIC, a TSC-calibrated clock, a physical page allocator and a heap.
- Panic and CPU-exception screens with a register dump.

**Drivers**
- PS/2 keyboard and mouse.
- The VMware absolute-pointer protocol, so the cursor tracks the host's in VirtualBox, VMware and QEMU.
- CMOS clock.
- CPU temperature: Intel digital thermal sensor, AMD SMN.
- Intel e1000 network card.

**Networking**
- PCI enumeration and an IPv4 stack: ARP, ICMP, UDP, DHCP, DNS, and a TCP client with retransmission.
- `net`, `ping`, `host` and `fetch` in the terminal.
- **Web**, a reader-style browser for `http://` pages. It shows headings, paragraphs and numbered links you can follow, plus a back button. It has no TLS yet, so `https://` sites don't open.

**Security**
- W^X memory: kernel code is mapped read-only, constants read-only and no-execute, and every page of data and free RAM no-execute. CR0.WP is on, so the kernel itself cannot write to read-only pages.
- The lock screen password is stored as a PBKDF2-HMAC-SHA256 record (20,000 rounds, random salt) and compared in constant time.
- Repeated wrong guesses back off exponentially.
- Salts come from RDSEED/RDRAND, whitened through SHA-256.
- Only the settings file may install a password. A script dropped on the boot drive cannot replace it.

**Graphics**
- A software rasteriser: anti-aliased rounded rectangles, circles, lines, soft shadows, gaussian blur and gradients.
- Text is rendered from Inter glyph atlases baked at build time.
- A damage-tracked compositor draws into a back buffer and copies only what changed.
- The framebuffer is remapped write-combining through the PAT.

**Wallpapers**
- Three procedural styles: a night landscape (mountain, ring, forest, lake reflection), aurora, and gradients.
- Your own photos as PNG, JPEG or BMP. The decoders, including inflate and a baseline JPEG decoder, are part of the kernel.
- Every element of the landscape can be switched off, resized, moved or recoloured.

**Desktop**
- Windows that move, resize, maximise and minimise.
- A dock, a start menu, a control centre, and Ctrl+K search that also evaluates expressions.
- A right-click menu, notifications, and desktop widgets.

**Apps**
- Terminal, Files, Settings, Monitor (including CPU temperature), Notes, Calculator, Web, Snake, About.

**Rook**
- An embedded scripting language with closures, lists, maps and a garbage collector. It is a separate project, vendored here.
- `/config/shell.rk` configures the whole desktop at boot.
- Scripts can set any theme key, pin apps, bind keys, run timers and add widgets.

**Persistence**
- Changes made in Settings are written as a Rook script to a UEFI NVRAM variable and replayed at boot. No disk driver is needed for settings to survive a restart.

## Kingolo Linux

![Chromium and a Linux terminal side by side in Kingolo Linux](docs/linux-desktop.png)

Kingolo Linux puts the Kingolo desktop on top of an Alpine Linux base. The desktop is the same C code as the bare-metal build. Only the layer underneath changes: `linux/src/` replaces the kernel's drivers with Linux services.

- **Compositor** (`linux/src/comp.c`): built on wlroots.
  - Each Wayland app window becomes a Kingolo window. Kingolo draws the title bar, shadow and glass, and the app draws the inside.
  - Apps are asked to use Kingolo's title bars (xdg-decoration). Menus and popups stay inside their window.
  - Clipboard and primary selection work between apps.
- **Input**: keyboard and mouse come from libinput. Kingolo handles its own shortcuts first, then passes everything else to the focused app.
- **Apps included**: Chromium (full browser, HTTPS, extensions), a real Linux terminal (foot), and Wine for Windows programs, next to Kingolo's own apps.
  - In Kingolo's Terminal, `sh <command>` starts any Linux program and `wine <file.exe>` starts a Windows one.
  - Graphical programs open as Kingolo windows either way.
- **System**: busybox init, udev, seatd, D-Bus, DHCP on every network card.
  - The desktop runs as an ordinary user, not root.
  - Chromium keeps its renderer sandbox.
  - Root login is locked, and dmesg, kernel pointers and ptrace are restricted.
- **Underneath**: CPU temperature comes from hwmon (coretemp, k10temp, zenpower) or a thermal zone. Settings are saved to `~/.config/kingolo`. Your `~/Pictures` show up in the wallpaper picker.
- **Power**: Shutdown and Restart in the Start menu really power off and reboot.

### Windows programs

![A Win32 program built for Windows, running in Kingolo Linux](docs/linux-windows-apps.png)

Windows programs run through Wine 11 and its native Wayland driver, so they open as ordinary Kingolo windows with no X server in between.

- **Windows Apps** in the dock opens Wine's file manager. Double-click any `.exe` to run it; your home folder is drive `Z:`.
- Anything downloaded in Chromium can be run with `wine ~/Downloads/setup.exe`.
- The Wine prefix is created when the image is built, so the first program starts in seconds instead of setting up for a minute.
- Windows programs draw their own title bars. Kingolo leaves its frame off those windows, tints their title bars with the Kingolo accent colour, and moves or resizes the window when you drag the program's own title bar or border.
- Games get raw mouse movement and pointer lock (relative-pointer and pointer-constraints), so mouse-look works.
- `linux/test/hello.c` is a plain Win32 program built with MinGW, shipped as `~/Downloads/hello.exe` to try straight away.

It boots as one UEFI disk image, with a unified kernel image (kernel, initramfs and command line in one EFI file) on the ESP and an ext4 root.

## Keyboard shortcuts

| Keys | Does |
|---|---|
| Win | Start menu |
| Alt+Tab, Alt+Shift+Tab | Window switcher (hold Alt, release to switch) |
| Alt+F4 | Close the window |
| Win+D / Win+M | Show the desktop / minimise everything |
| Win+Left, Win+Right | Snap to the left or right half |
| Win+Up, Win+Down | Maximise / restore, then minimise |
| Win+1 ... Win+9 | Open or switch to the nth pinned app |
| Win+E / Win+I / Win+T | Files / Settings / Terminal |
| Win+S, Win+R, Ctrl+K | Search and run |
| Win+A | Control centre |
| Win+X | Power options |
| Win+L | Lock |
| Ctrl+Shift+Esc | Monitor (task manager) |

Your own shortcuts can be added with `bind()` in `shell.rk`.

## Customising it

Everything in Settings is also a line of Rook. Put this in `kingolo/config/shell.rk` on the boot drive, or type it into the terminal:

```
theme("accent", "#22d3ee");
theme("wallpaper", "/wallpapers/beach.jpg");   // any PNG/JPEG/BMP in kingolo/wallpapers
theme("wall.fit", "cover");                    // cover, contain, stretch
theme("wall.dim", 0.2);

theme("wallpaper", "peak");                    // the built-in landscape
theme("wall.ring_color", "#ffd166");
theme("wall.ring_size", 1.4);
theme("wall.forest", false);
theme("wall.snow", 0.5);
theme("wall.sky_low", "#ff7a59");

bind("ctrl+alt+t", fn() { open("terminal"); });
widget("Uptime", fn() { return uptime(); });
every(60000, fn() { if (hour() >= 21) { theme("night_light", true); } });
```

The `wall.*` keys are:

| Kind | Keys |
| --- | --- |
| On/off switches | `ring`, `ranges`, `mountain`, `forest`, `lake` |
| Colours | `sky_top`, `sky_mid`, `sky_low`, `ring_color`, `glow_color`, `grad_a`, `grad_b`, `grad_c` |
| Numbers | `ring_size`, `ring_x`, `ring_y`, `ring_glow`, `stars`, `clouds`, `horizon`, `mountain_height`, `snow`, `forest_density`, `ripples`, `vignette`, `dim`, `tint`, `grad_angle` |

### Glass and layout

![Liquid preset](docs/liquid-glass.png)

Panels and windows can be made of three materials. **Frosted** is a blurred, tinted pane. **Liquid** is clearer glass with a curved rim: near the edge it pulls in the wallpaper from just outside, the way a lens does, splits red and blue slightly apart, and catches light from one direction. **Solid** is plain colour. The renderer is `gfx_liquid` in `kernel/gfx/gfx.c`, about a hundred lines working from the signed distance to the rounded rectangle.

Five presets set everything at once: `kingolo`, `liquid`, `crystal`, `classic` and `minimal`. You can still change every value afterwards:

```
theme("preset", "liquid");
theme("glass.refraction", 0.8);
theme("glass.light", 300);       // where the light comes from, in degrees
theme("buttons", "traffic lights");
theme("dock.magnify", 1.2);
```

| Key | What it does |
| --- | --- |
| `glass` | `frosted`, `liquid` or `solid` |
| `glass.refraction`, `glass.bevel` | how strongly and how wide the rim bends the backdrop |
| `glass.chroma` | colour fringing at the rim |
| `glass.specular`, `glass.light` | rim highlight strength and its direction |
| `glass.frost`, `glass.saturation` | how blurred and how saturated the backdrop is |
| `glass.border`, `shadow` | outline and drop shadow strength |
| `buttons` | `rounded`, `traffic lights` (on the left) or `square` |
| `title` | `left` or `centre` |
| `bar`, `bar.search`, `bar.app` | floating bar or full-width menu bar, search box, the name of the app in front |
| `dock.style`, `dock.magnify`, `dock.indicator` | panel or pill, magnification under the pointer, bar or dot for running apps |

Settings has a page for each group (Glass and Layout) and the presets on its first page. All of these knobs are described once, in a table in `kernel/ui/theme.c`. The Settings controls, `theme()` and the saved settings file are all built from that table, so adding a knob there is the only step.

## Building

You need a MinGW-w64 or other x86-64 GCC, Python 3, and QEMU with OVMF to run it.

```
python build.py          # builds build/esp/EFI/BOOT/BOOTX64.EFI
python build.py run      # boots it in QEMU
python tools/qa.py       # headless boot that clicks through the desktop and saves screenshots
```

To run it on a real PC:
1. Copy the contents of `build/esp` to a FAT32 USB stick.
2. Turn off Secure Boot.
3. Boot from the stick.

Add or change wallpapers and `shell.rk` in the stick's `kingolo` folder; no rebuild is needed.

### Kingolo Linux

You need a Linux machine or WSL2, run as root (it uses a chroot):

```
sh linux/scripts/bootstrap-dev.sh                # Alpine build chroot with wlroots
sh linux/scripts/dev-packages.sh
sh linux/scripts/build-desktop.sh "$PWD"         # compiles the compositor
sh linux/scripts/build-rootfs.sh "$PWD"          # Alpine + Chromium + Kingolo root filesystem
sh linux/scripts/mkimage.sh kingolo-linux.img    # bootable GPT disk image
python tools/qa_linux.py                         # boots it in QEMU and drives it
```

Write `kingolo-linux.img` to a USB stick (Rufus, balenaEtcher or `dd`) and boot from it with Secure Boot off.

## What it is not

The bare-metal edition runs its own apps and Rook scripts only. Kingolo Linux runs Linux programs, and Windows programs through Wine.

- Windows compatibility is Wine's: many programs work, but not all. Programs that need .NET will ask for Wine Mono, which is not preinstalled. Anti-cheat games usually refuse to run.
- macOS apps do not run, and cannot on PC hardware.

The bare-metal edition also lacks:
- TLS
- user processes and a scheduler
- a disk filesystem
- USB and GPU drivers

Kingolo Linux gets all of these from Linux.

Kingolo Linux draws with the CPU (pixman), not the GPU. It is smooth for desktop use, but 3D games (Direct3D through Wine, or native) need the GPU path, which is planned.

## License

MIT. Inter is distributed under the SIL Open Font License (see `tools/`).
