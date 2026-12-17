#!/usr/bin/env python3
"""Run the real Linux engine/provider and shared registration/trace core."""
from pathlib import Path
import re
import shlex
import subprocess
import tempfile

root = Path(__file__).resolve().parents[2]
makefile = (root / "Makefile").read_text()
sources = [p for m in re.finditer(r"^ZX_(?:CORE|POSIX_HOST)\s*(?::=|\+=)\s*(.+)$", makefile, re.M) for p in m[1].split()]
sources += ["src/zx/execute.c", "modules/host/services.c", "modules/ocr/linux.c", "modules/ocr/core.c", "modules/ocr/geometry.c", "modules/ocr/test-native.c"]
flags = shlex.split(subprocess.check_output(["pkg-config", "--cflags", "--libs", "cairo"], text=True))
with tempfile.TemporaryDirectory(prefix="diary-ocr-native-") as scratch:
    binary = Path(scratch) / "check"
    subprocess.run(["cc", "-std=gnu11", "-O1", "-Isrc", "-Imodules/host", *sources, *flags, "-lm", "-ldl", "-o", str(binary)], cwd=root, check=True)
    result = subprocess.run([str(binary)], cwd=root, text=True, stdout=subprocess.PIPE, check=True)
    # Geometry output can be large; report only the final result.
    print(result.stdout.splitlines()[-1])
