#!/usr/bin/env python3
from pathlib import Path
print("This package keeps Python as reference layer. Use previous TPSR prototypes for visual golden images.")
Path("out").mkdir(exist_ok=True)
Path("out/tpsr_golden_placeholder.txt").write_text("TPSR golden placeholder\n", encoding="utf-8")
