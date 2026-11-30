#!/usr/bin/env python3
# SPDX-License-Identifier: GPL-3.0-or-later
"""Windows installer script: packaging/windows/ngplayer.iss.in -> build/win/ngplayer.iss

The file type list comes from fmt_from_name() in src/main.c (every ".ext" there), so a new format
gets its Windows file association without touching the installer. Usage: python3 tools/gen_iss.py [out.iss]
"""
import os
import re
import sys

ROOT = os.path.dirname(os.path.dirname(os.path.abspath(__file__)))
EXTRA = {"tfx"}                                   # TFMX: X.tfx (mdat.X is a name prefix, no extension)


def extensions():
    src = open(os.path.join(ROOT, "src", "main.c"), encoding="utf-8").read()
    body = src[src.index("static int fmt_from_name"):]
    body = body[:body.index("\n}\n")]
    return sorted(set(re.findall(r'"\.([a-z0-9]+)"', body)) | EXTRA)


def registry(ext):
    out = []
    for e in ext:
        out.append(f'Root: HKA; Subkey: "Software\\Classes\\.{e}\\OpenWithProgids"; ValueType: string; ValueName: "ngPlayer.Module"; ValueData: ""; Flags: uninsdeletevalue; Tasks: assoc')
        out.append(f'Root: HKA; Subkey: "Software\\Classes\\.{e}"; ValueType: string; ValueName: ""; ValueData: "ngPlayer.Module"; Flags: uninsdeletevalue; Tasks: assoc')
        out.append(f'Root: HKA; Subkey: "Software\\Classes\\Applications\\ngplayer.exe\\SupportedTypes"; ValueType: string; ValueName: ".{e}"; ValueData: ""; Flags: uninsdeletevalue')
    return "\n".join(out)


def main():
    out = sys.argv[1] if len(sys.argv) > 1 else os.path.join(ROOT, "build", "win", "ngplayer.iss")
    tpl = open(os.path.join(ROOT, "packaging", "windows", "ngplayer.iss.in"), encoding="utf-8").read()
    ext = extensions()
    os.makedirs(os.path.dirname(out), exist_ok=True)
    # Inno Setup reads the script as UTF-8 with a BOM
    with open(out, "w", encoding="utf-8-sig", newline="\r\n") as f:
        ico = os.path.join(ROOT, "packaging", "windows", "ngplayer.ico")
        f.write(tpl.replace("@FILETYPES@", registry(ext)).replace("@ICON@", ico))
    print(f"{out}: {len(ext)} file types")


if __name__ == "__main__":
    main()
