#!/usr/bin/env python3
# SPDX-License-Identifier: GPL-3.0-or-later
"""Microsoft Store manifest: packaging/windows/msix/AppxManifest.xml.in -> <out>/AppxManifest.xml

Same file type list as the Inno Setup installer (tools/gen_iss.py, from fmt_from_name() in src/main.c).
Usage: python3 tools/gen_appx.py <version tag, e.g. v2.7.0> [out.xml]
"""
import os
import re
import sys

sys.path.insert(0, os.path.dirname(os.path.abspath(__file__)))
from gen_iss import ROOT, extensions  # noqa: E402


def store_version(tag):
    """v2.7.0 -> 2.7.0.0 (the Store requires the fourth part to be 0); anything else -> 0.0.0.0"""
    m = re.match(r"v?(\d+)(?:\.(\d+))?(?:\.(\d+))?", tag)
    if not m:
        return "0.0.0.0"
    return ".".join(p or "0" for p in m.groups()) + ".0"


def main():
    tag = sys.argv[1] if len(sys.argv) > 1 else ""
    out = sys.argv[2] if len(sys.argv) > 2 else os.path.join(ROOT, "build", "win", "AppxManifest.xml")
    tpl = open(os.path.join(ROOT, "packaging", "windows", "msix", "AppxManifest.xml.in"), encoding="utf-8").read()
    ext = extensions()
    types = "\n".join(f"              <uap:FileType>.{e}</uap:FileType>" for e in ext)
    os.makedirs(os.path.dirname(os.path.abspath(out)), exist_ok=True)
    with open(out, "w", encoding="utf-8") as f:
        f.write(tpl.replace("@FILETYPES@", types).replace("@VERSION@", store_version(tag)))
    print(f"{out}: version {store_version(tag)}, {len(ext)} file types")


if __name__ == "__main__":
    main()
