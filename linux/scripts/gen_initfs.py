#!/usr/bin/env python3
import pathlib, sys
root = pathlib.Path(sys.argv[1]); out = pathlib.Path(sys.argv[2])
lines = ['#include "fs/initfs.h"', ""]; entries = []
for i, p in enumerate(sorted(x for x in (root / "rootfs").rglob("*") if x.is_file() and "wallpapers" not in x.parts)):
    data = p.read_bytes()
    rel = "/" + p.relative_to(root / "rootfs").as_posix()
    if rel == "/config/shell.rk":
        data = data.replace(b'pin("terminal");', b'pin("terminal");\npin("chromium");\npin("foot");').replace(b'pin("snake");\n', b'')
    lines.append(f"static const unsigned char f{i}[] = {{{','.join(map(str, data)) or '0'}}};")
    entries.append(f'    {{"{rel}", f{i}, {len(data)}}},')
lines += ["const InitFile initfs_files[] = {"] + entries + ["    {0, 0, 0},", "};"]
out.parent.mkdir(parents=True, exist_ok=True); out.write_text("\n".join(lines) + "\n")
