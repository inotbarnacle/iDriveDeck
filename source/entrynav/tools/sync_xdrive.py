#!/usr/bin/env python3
"""Refresh the shared xDrive headers for standalone EntryNav2 builds."""
from pathlib import Path
import sys

ENTRY = Path(__file__).resolve().parents[1]
COMMON = ENTRY.parent / "native/src/common"
PORT = ENTRY / "src/ports"
HEADERS = ("dsc_control_table.h", "xdrive_control.h", "xdrive_menu.h", "xdrive_report.h")

for name in HEADERS:
    data = (COMMON / name).read_bytes()
    packaged = PORT / name
    if "--check" in sys.argv:
        if not packaged.is_file() or packaged.read_bytes() != data:
            raise SystemExit(f"EntryNav2 xDrive header is out of date: {name}")
    else:
        packaged.write_bytes(data)
