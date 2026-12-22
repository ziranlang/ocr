#!/usr/bin/env python3
"""Run the real Linux engine/provider and shared registration/trace core."""
from pathlib import Path
import argparse
import os
from datetime import date, timedelta
import re
import shlex
import subprocess
import tempfile

parser = argparse.ArgumentParser()
parser.add_argument("--pdf", type=Path, help="Two-date A5 reading PDF; render and recognize actual pages")
parser.add_argument("--start", type=date.fromisoformat, help="First printed date")
parser.add_argument("--pages", type=int, default=1)
args = parser.parse_args()
if args.pdf and (not args.start or args.pages < 1):
    parser.error("--pdf requires --start and positive --pages")
root = Path(__file__).resolve().parents[2]
makefile = (root / "Makefile").read_text()
sources = [p for m in re.finditer(r"^ZX_(?:CORE|POSIX_HOST)\s*(?::=|\+=)\s*(.+)$", makefile, re.M) for p in m[1].split()]
sources += ["src/zx/execute.c", "modules/host/services.c", "modules/json/host.c", "modules/ocr/linux.c", "modules/ocr/core.c", "modules/ocr/geometry.c", "modules/ocr/test-native.c"]
flags = shlex.split(subprocess.check_output(["pkg-config", "--cflags", "--libs", "cairo"], text=True))
with tempfile.TemporaryDirectory(prefix="diary-ocr-native-") as scratch:
    binary = Path(scratch) / "check"
    subprocess.run(["cc", "-std=gnu11", "-O1", "-Isrc", "-Imodules/host", *sources, *flags, "-lm", "-ldl", "-o", str(binary)], cwd=root, check=True)
    # Use a decimal comma: GTK gives apps the system's locale.
    installed = subprocess.check_output(["locale", "-a"], text=True).split()
    comma = next(name for name in installed if re.fullmatch(r"(de_DE|es_ES|es_PY|fr_FR)\.utf-?8", name, re.I))
    env = {key: value for key, value in os.environ.items() if key != "LC_ALL"} | {"LC_NUMERIC": comma}
    result = subprocess.run([str(binary)], cwd=root, env=env, text=True, stdout=subprocess.PIPE, check=True)
    # Geometry output can be large; report only the final result.
    print(result.stdout.splitlines()[-1])
    result = subprocess.run([str(binary), "--english-spread"], cwd=root, text=True, stdout=subprocess.PIPE, check=True)
    print("Four English date headings on a spread: " + result.stdout.splitlines()[-1])
    if args.pdf:
        subprocess.run(["pdftoppm", "-f", "1", "-l", str(args.pages), "-r", "150", "-gray", str(args.pdf), str(Path(scratch) / "page")], check=True)
        pages = sorted(Path(scratch).glob("page-*.pgm"))
        assert len(pages) == args.pages
        for index, page in enumerate(pages):
            first = args.start + timedelta(days=index * 2)
            result = subprocess.run([str(binary), str(page), first.isoformat(), (first + timedelta(days=1)).isoformat()], cwd=root, text=True, stdout=subprocess.PIPE, check=True)
            print(result.stdout.strip())
