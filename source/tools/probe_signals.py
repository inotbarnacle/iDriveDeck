#!/usr/bin/env python3
"""Read explicit BMW diagnostic signals over wired HSFZ while parked."""

import argparse
from ipaddress import IPv4Address
import json
import os
import re
import socket
import struct
import time


EGS_LEGACY_FLUID_TEMP = bytes.fromhex("21 0A")


def enet_address(value):
    address = IPv4Address(value)
    if not address.is_link_local or address.packed[2] in (0, 255):
        raise argparse.ArgumentTypeError("use a usable 169.254.x.x ENET address")
    return str(address)


def read_request(value):
    if value.lower() == "210a":
        return EGS_LEGACY_FLUID_TEMP
    if not re.fullmatch(r"01[0-9a-fA-F]{2}|22[0-9a-fA-F]{4}", value):
        raise argparse.ArgumentTypeError("use an OBD PID (0105), UDS DID (224300), or EGS temperature candidate (210a)")
    return bytes.fromhex(value)


def exact(connection, length, deadline):
    data = bytearray()
    while len(data) < length:
        remaining = deadline - time.monotonic()
        if remaining <= 0:
            raise TimeoutError("no matching ECU response")
        connection.settimeout(remaining)
        part = connection.recv(length - len(data))
        if not part:
            raise ConnectionError("gateway closed the connection")
        data.extend(part)
    return data


def exchange(connection, ecu, request):
    connection.settimeout(2)
    connection.sendall(struct.pack(">IHBB", len(request) + 2, 1, 0xF4, ecu) + request)
    deadline = time.monotonic() + 2
    prefix = bytes((request[0] + 0x40,)) + request[1:]
    while True:
        length, control = struct.unpack(">IH", exact(connection, 6, deadline))
        if length > 8192:
            raise ValueError("oversized HSFZ frame")
        payload = exact(connection, length, deadline)
        if control == 0x12:
            connection.sendall(struct.pack(">IHBB", 2, 0x13, 0, 0xF4))
        if control != 1 or payload[:2] != bytes((ecu, 0xF4)):
            continue
        reply = bytes(payload[2:])
        if reply.startswith(prefix):
            return {"reply": reply.hex(" "), "data": reply[len(prefix):].hex(" ")}
        if len(reply) == 3 and reply[:2] == bytes((0x7F, request[0])) and reply[2] != 0x78:
            return {"reply": reply.hex(" "), "nrc": f"{reply[2]:02X}"}


def sgbd_lookup(ecu, data):
    """Name the SGBD for a 22 F150 reply (last 3 bytes) from f150_table.h; None if unknown."""
    key = (int(ecu, 16), int.from_bytes(bytes.fromhex(data)[-3:], "big"))
    table = os.path.join(os.path.dirname(__file__), "..", "native", "src", "common", "f150_table.h")
    with open(table) as file:
        for found in re.finditer(r'\{(0x[0-9A-Fa-f]+),\s*(0x[0-9A-Fa-f]+),\s*"([^"]+)"\}', file.read()):
            if (int(found[1], 16), int(found[2], 16)) == key:
                return found[3]


def main():
    parser = argparse.ArgumentParser(description=__doc__)
    parser.add_argument("--local", required=True, type=enet_address, help="computer's wired ENET IPv4")
    parser.add_argument("--gateway", required=True, type=enet_address, help="diagnostic gateway IPv4")
    parser.add_argument("--ecu", choices=("12", "18", "19", "29"), default="12", help="12 DME, 18 EGS, 19 transfer case, 29 DSC")
    parser.add_argument("--identify", action="store_true", help="read 22 F150 on DME, EGS, transfer case and DSC and name each SGBD")
    parser.add_argument("requests", nargs="*", type=read_request)
    args = parser.parse_args()
    if args.local == args.gateway or len(args.requests) > 12 or bool(args.requests) == args.identify:
        parser.error("use separate local and gateway IPs and either --identify or 1-12 explicit requests")
    if args.ecu != "18" and EGS_LEGACY_FLUID_TEMP in args.requests:
        parser.error("210a is only available with --ecu 18 (EGS)")
    jobs = [(ecu, read_request("22f150")) for ecu in ("12", "18", "19", "29")] if args.identify else [(args.ecu, r) for r in args.requests]
    try:
        for ecu, request in jobs:
            result = {"ecu": ecu, "request": request.hex(" ")}
            try:
                # A separate connection prevents a late response from matching a later read.
                with socket.create_connection((args.gateway, 6801), timeout=2, source_address=(args.local, 0)) as connection:
                    result.update(exchange(connection, int(ecu, 16), request))
                if args.identify and "data" in result:
                    result["sgbd"] = sgbd_lookup(ecu, result["data"].replace(" ", ""))
            except TimeoutError as error:
                result["error"] = str(error)
            print(json.dumps(result), flush=True)
            time.sleep(0.2)
    except (OSError, ValueError) as error:
        raise SystemExit(str(error)) from None


if __name__ == "__main__":
    main()
