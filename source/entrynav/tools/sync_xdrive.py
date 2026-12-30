#!/usr/bin/env python3
"""Refresh the files that standalone EntryNav2 builds share with the NBT Evo: the xDrive headers, the engine and
gearbox identification and the bytes of the MOST tunnel."""
from pathlib import Path
import sys

ENTRY = Path(__file__).resolve().parents[1]
COMMON = ENTRY.parent / "native/src/common"
PORT = ENTRY / "src/ports"
HEADERS = ("dme_signal_table.h", "dsc_control_table.h", "egs_signal_table.h", "egs_state.h", "f150_table.h",
           "xdrive_control.h", "xdrive_menu.h", "xdrive_report.h", "most/most_proto.h", "most/most_proto.c")

for name in HEADERS:
    data = (COMMON / name).read_bytes()
    packaged = PORT / Path(name).name
    if "--check" in sys.argv:
        if not packaged.is_file() or packaged.read_bytes() != data:
            raise SystemExit(f"EntryNav2 copy is out of date: {name} (run {Path(__file__).name})")
    else:
        packaged.write_bytes(data)
