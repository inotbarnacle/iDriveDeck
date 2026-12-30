#!/usr/bin/env python3
"""Collect local compatibility evidence from an authorized BMW NBT Evo over SSH.

iDriveDeck runs on ID5 and ID6. An NBT Evo with ID4 or an original NBT can be captured too, as evidence for a port.
"""

import argparse
import hashlib
from ipaddress import IPv4Address
import json
from pathlib import Path
import re
import struct
import subprocess

FIRMWARE = re.compile(r"\bNBT(evo)?_([A-Z][0-9]{5}[A-Z])\b", re.I)
DISPLAY = re.compile(rb"resolution:\s*x\s*=\s*([0-9]{2,4}),\s*y\s*=\s*([0-9]{2,4})\b", re.I)
FRAMEWORKS = ("libAppFramework.A.so", "libCoreFramework.A.so")
# ID6 uses the ID5 folder. The original NBT has /opt/hmi/lib. Where an NBT Evo keeps ID4 isn't confirmed.
FRAMEWORK_DIRS = ("/opt/hmi/ID5/lib", "/opt/hmi/ID4/lib", "/opt/hmi/lib")
ELF_MACHINES = {"armle": 40, "x86": 3}
FIRMWARE_FILE = "/opt/sys/etc/nbt_version.txt"
SCREEN = "/opt/sys/bin/LayerManagerControl get screen 0"
# Split-node units (NBT Evo) answer SSH on the Jacinto, not the HMI OMAP. The OMAP
# files are then only reachable over Qnet, and its mount point differs across units.
JACINTO_FIRMWARE_FILE = "/etc/nbt_version.txt"
JACINTO_FRAMEWORK_DIRS = tuple(mount + folder for folder in FRAMEWORK_DIRS for mount in (
    "/net/hu-omap/fs/sda0/repository/istep", "/net/hu-omap/fs/sda0"))
JACINTO_IFCONFIG = "on -f hu-omap /sbin/ifconfig"
HMI_IP = re.compile(rb"\binet (169\.254\.\d{1,3}\.\d{1,3})\b")
JACINTO_SCREEN = ('on -f hu-omap sh -c "export LD_LIBRARY_PATH=/opt/sys/lib:/usr/lib:/lib; '
                  + SCREEN + '"')
STORAGE_PATH = "/var/opt/hmi/data/ID5"
STORAGE = "LC_ALL=C df -kP " + STORAGE_PATH
JACINTO_STORAGE = 'on -f hu-omap sh -c "' + STORAGE + '"'
MAX_STORAGE_OUTPUT = 4096
MAX_STORAGE_KIB = 2**53 - 1  # exact JSON integer interchange, not a QNX capacity limit
LEGACY = (
    "HostKeyAlgorithms=+ssh-rsa",
    "KexAlgorithms=+diffie-hellman-group14-sha1,diffie-hellman-group1-sha1",
    "Ciphers=+aes128-cbc,aes256-cbc,3des-cbc",
    "MACs=+hmac-sha1,hmac-sha1-96",
)


def enet_ip(value):
    try:
        address = IPv4Address(value)
    except ValueError as error:
        raise argparse.ArgumentTypeError(str(error)) from None
    if not address.is_link_local or address.packed[2] in (0, 255):
        raise argparse.ArgumentTypeError("use the head unit's wired 169.254.x.x ENET IP")
    return str(address)


def firmware_name(text):
    match = FIRMWARE.search(text)
    return ("NBTevo_" if match.group(1) else "NBT_") + match.group(2).upper() if match else ""


def ssh_read(head, legacy, command, optional=False):
    args = ["ssh", "-T", "-o", "StrictHostKeyChecking=yes", "-o", "ConnectTimeout=5"]
    if legacy:
        for option in LEGACY:
            args.extend(("-o", option))
    result = subprocess.run([*args, "root@" + head, command], capture_output=True, timeout=60)
    if result.returncode:
        if optional:
            return b""
        detail = result.stderr.decode(errors="replace").strip()
        raise ValueError(f"{command} failed over SSH: {detail or result.returncode}")
    if len(result.stdout) > 4 << 20:
        raise ValueError(f"{command} returned more data than expected")
    return result.stdout


def is_library(data, architecture):
    return (len(data) >= 20 and data[:6] == b"\x7fELF\x01\x01"
            and struct.unpack_from("<HH", data, 16) == (3, ELF_MACHINES[architecture]))


def list_folders(framework_dirs):
    """The command that names the HMI folders. It avoids ls, which some units lack."""
    parents = dict.fromkeys(d[:d.index("/opt/hmi/")] + "/opt/hmi/*" for d in framework_dirs)
    return "for d in " + " ".join(parents) + '; do if test -d "$d"; then echo "$d"; fi; done'


def storage_snapshot(data):
    """Read only documented POSIX df -kP counts; discard device/mount names."""
    unavailable = {"path": STORAGE_PATH, "status": "unavailable", "reason": "unrecognized_output"}
    if data == b"":
        return {**unavailable, "reason": "command_unavailable"}
    if not isinstance(data, bytes) or len(data) > MAX_STORAGE_OUTPUT:
        return unavailable
    if any(c not in (9, 10, 13) and not 32 <= c < 127 for c in data):
        return unavailable
    lines = [line.split() for line in data.splitlines() if line.strip()]
    if len(lines) != 2 or lines[0] != [b"Filesystem", b"1024-blocks", b"Used", b"Available",
                                     b"Capacity", b"Mounted", b"on"]:
        return unavailable
    row = lines[1]
    if len(row) != 6 or not row[5].startswith(b"/"):
        return unavailable
    if any(not re.fullmatch(rb"[0-9]{1,16}", value) for value in row[1:4]):
        return unavailable
    total, used, available = (int(value) for value in row[1:4])
    if not 0 < total <= MAX_STORAGE_KIB or used > total or available > total or used + available > total:
        return unavailable
    if not re.fullmatch(rb"[0-9]{1,3}%", row[4]) or int(row[4][:-1]) > 100:
        return unavailable
    return {"path": STORAGE_PATH, "status": "reported", "total_kib": total,
            "used_kib": used, "available_kib": available}


def capture(read, entered, *, include_storage=False):
    platform = read("uname -a").decode(errors="replace").split()
    cpu = platform[-1] if len(platform) >= 4 and platform[0] == "QNX" else ""
    architecture = "x86" if cpu.startswith("x86") else cpu
    if architecture not in ELF_MACHINES:
        raise ValueError("expected a QNX head unit: NBT Evo or the original NBT")
    # Which processor did SSH land on? On split-node units it is the Jacinto, and the
    # HMI files live on the OMAP, reachable only over Qnet (/net/hu-omap/...).
    node = platform[1]
    if "jacinto" in node:
        ssh_node, split = "hu-jacinto", True
    elif "omap" in node:
        ssh_node, split = "hu-omap", False
    else:
        ssh_node, split = "unknown", False  # unknown layout: assume the direct HMI paths

    firmware_file = JACINTO_FIRMWARE_FILE if split else FIRMWARE_FILE
    detected = firmware_name(read("cat " + firmware_file, optional=True).decode(errors="replace"))
    if entered and not FIRMWARE.fullmatch(entered):
        raise ValueError("enter the exact NBTevo or NBT firmware code shown on iDrive")
    entered = firmware_name(entered or "")
    if detected and entered and detected != entered:
        raise ValueError("the iDrive firmware code differs from the one reported over SSH")
    if not (detected or entered):
        raise ValueError("firmware code unavailable over SSH. Rerun with --firmware and the exact iDrive code")

    display = DISPLAY.search(read(JACINTO_SCREEN if split else SCREEN, optional=True))
    width, height = (int(value) for value in display.groups()) if display else (0, 0)

    framework_dirs = JACINTO_FRAMEWORK_DIRS if split else FRAMEWORK_DIRS
    framework_dir = next((d for d in framework_dirs
                          if read("cat " + d + "/" + FRAMEWORKS[0], optional=True)), None)
    hmi_folders = []
    if framework_dir is None or "/ID5/" not in framework_dir:
        hmi_folders = read(list_folders(framework_dirs), optional=True).decode(errors="replace").split()
    if framework_dir is None:
        raise ValueError("framework libraries not found" + (" over Qnet" if split else "")
                         + ". HMI folders: " + (", ".join(hmi_folders) or "none reported"))

    # The plugin directory lives on the OMAP. On a split-node unit, installing needs the
    # OMAP's own ENET address (or the Qnet write path); on a direct unit it is the SSH IP.
    hmi_node_ip = None
    if split:
        match = HMI_IP.search(read(JACINTO_IFCONFIG, optional=True))
        hmi_node_ip = match.group(1).decode() if match else None

    frameworks = {}
    for name in FRAMEWORKS:
        data = read("cat " + framework_dir + "/" + name)
        if not is_library(data, architecture):
            raise ValueError(f"{name} is not a little-endian {architecture} ELF32 shared object")
        frameworks[name] = data
    report = {
        "firmware": detected or entered,
        "firmware_source": "ssh" if detected else "manual",
        "os": "QNX",
        "os_release": platform[2],
        "architecture": architecture,
        "ssh_node": ssh_node,
        "hmi_node_ip": hmi_node_ip,
        "framework_dir": framework_dir,
        "display": {"width": width, "height": height} if width and height else None,
        "frameworks": {name: {"sha256": hashlib.sha256(data).hexdigest(), "size_bytes": len(data)}
                       for name, data in frameworks.items()},
    }
    if hmi_folders:
        report["hmi_folders"] = hmi_folders
    if include_storage:
        if ssh_node == "unknown":
            report["storage"] = {"path": STORAGE_PATH, "status": "unavailable",
                                 "reason": "hmi_node_unconfirmed"}
        else:
            # Run df on the HMI node itself. A Jacinto/Qnet filesystem view
            # must not be substituted for the OMAP data filesystem.
            try:
                raw = read(JACINTO_STORAGE if split else STORAGE, optional=True)
            except (OSError, ValueError, subprocess.TimeoutExpired):
                raw = b""
            report["storage"] = storage_snapshot(raw)
    return report, frameworks


def main():
    parser = argparse.ArgumentParser(description=__doc__)
    parser.add_argument("--head", required=True, type=enet_ip, help="head unit SSH IP")
    parser.add_argument("--firmware", help="exact NBTevo or NBT code shown in iDrive if needed")
    parser.add_argument("--out", required=True, type=Path, help="new private output directory")
    parser.add_argument("--include-frameworks", action="store_true", help="also save both framework binaries for private ABI comparison")
    parser.add_argument("--legacy", action="store_true", help="allow legacy SSH algorithms for this ENET connection only")
    parser.add_argument("--storage", action="store_true", help="also read HMI data free-space evidence")
    args = parser.parse_args()
    try:
        if args.out.exists():
            raise ValueError("output directory already exists")
        def read(command, optional=False):
            return ssh_read(args.head, args.legacy, command, optional)
        report, frameworks = capture(read, args.firmware, include_storage=args.storage)
        args.out.mkdir(mode=0o700)
        (args.out / "compatibility.json").write_text(json.dumps(report, indent=2) + "\n", encoding="utf-8")
        if args.include_frameworks:
            for name, data in frameworks.items():
                (args.out / name).write_bytes(data)
        print(f"Saved local compatibility evidence to {args.out}")
    except (OSError, ValueError, subprocess.TimeoutExpired) as error:
        raise SystemExit(str(error)) from None


if __name__ == "__main__":
    main()
