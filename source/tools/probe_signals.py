#!/usr/bin/env python3
"""Read explicit BMW diagnostic signals over wired HSFZ while parked (read-only: only 01, 21 0A and 22 requests)."""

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


COMMON = os.path.join(os.path.dirname(__file__), "..", "native", "src", "common")
# dme_signal_table.h's slot order, and the OBD PID that measures the same thing (for a cross-check).
SLOTS = ("ambient", "boost_abs", "afr", "timing", "iat", "rail", "oil", "coolant", "intercooler_coolant")
OBD_CHECK = {"coolant": ("0105", lambda b: b[0] - 40, "degC"), "iat": ("010f", lambda b: b[0] - 40, "degC"),
             "boost_abs": ("010b", lambda b: b[0], "kPa MAP"), "ambient": ("0133", lambda b: b[0], "kPa baro"),
             "rail": ("0123", lambda b: 10 * (b[0] * 256 + b[1]), "kPa"),
             "timing": ("010e", lambda b: b[0] / 2 - 64, "deg"),
             "afr": ("0124", lambda b: (b[0] * 256 + b[1]) / 32768, "lambda")}
# Candidate EGS temperature reads for a gearbox the tables do not know: (name, request, decoder).
EGS_CANDIDATES = (
    ("DA12 ZF8 default", "22da12", lambda d: (d[0] * 256 + d[1]) - 48 if len(d) == 2 else None),
    ("6000 8HP TU", "226000", lambda d: d[0] - 40 if len(d) == 1 else None),
    ("DE31 M DCT block (word at payload byte 20)", "22de31",
     lambda d: ((d[20] * 256 + d[21]) if len(d) == 38 else None)),
    ("6060 DKG sump oil", "226060", lambda d: int.from_bytes(d, "big", signed=True) if len(d) == 2 else None),
    ("40A0 E-shift DCT", "2240a0", lambda d: int.from_bytes(d, "big", signed=True) / 4 if len(d) == 2 else None),
    ("403D", "22403d", lambda d: d[0] - 40 if len(d) == 1 else None),
    ("210A legacy", "210a", lambda d: d[0] - 55 if len(d) == 1 else None),
)


def number(text):
    return int(text, 16) if text.lower().startswith("0x") else float(text)


def load_tables(directory=COMMON):
    """Parse dme_signal_table.h and egs_signal_table.h: {sgbd: [slot dict or None, ...]} and {sgbd: slot dict}."""
    def slot(group):
        v = [number(x) for x in group.split(",")]
        if len(v) != 9:
            raise ValueError("unexpected slot width in the signal tables")
        return None if not v[0] else dict(width=int(v[1]), signed=bool(v[2]), did=int(v[3]),
                                          mul=v[4], div=v[5], add=v[6], lo=v[7], hi=v[8])
    with open(os.path.join(directory, "dme_signal_table.h")) as file:
        text = re.sub(r"/\*.*?\*/", "", file.read(), flags=re.S)
    dme = {}
    for found in re.finditer(r'\{"([a-z0-9_]+)",\s*\{((?:\s*\{[^{}]*\},?)+)\s*\}\}', text):
        slots = [slot(g) for g in re.findall(r"\{([^{}]*)\}", found[2])]
        dme[found[1]] = slots + [None] * (9 - len(slots))  # a row may stop early; the rest is zero-initialised in C
    with open(os.path.join(directory, "egs_signal_table.h")) as file:
        text = re.sub(r"/\*.*?\*/", "", file.read(), flags=re.S)
    egs = {found[1]: slot(found[2]) for found in re.finditer(r'\{"([a-z0-9_]+)",\s*\{(\d[^{}]*)\}\}', text)}
    return dme, egs


def load_dsc(directory=COMMON):
    """dsc_control_table.h: {index: (sgbd, chassis, verified_write)} for ECU 0x29."""
    with open(os.path.join(directory, "dsc_control_table.h")) as file:
        text = file.read()
    return {int(found[1], 16): (found[2], found[3], found[4] == "1")
            for found in re.finditer(r'\{(0x[0-9A-Fa-f]+),\s*"([^"]+)",\s*"([^"]+)",\s*([01])\}', text)}


# The read-only DIDs xdrive_control_worker.c uses on ECUs 19 and 29 (and the Park read on 18), with what a reply means.
def lmv_f_series(d):   # lmv_01 STATUS_SOLLMOMENT: byte 3 of the data is the target qualifier
    return {0x20: "AWD (DSC target applied)", 0x28: "RWD (clutch open)", 0x70: "RWD"}.get(d[2], "unrecognised") if len(d) > 2 else None


def lmv_g_series(d):   # DB32: byte 8 of the reply
    return ("RWD" if d[7] & 0xC0 == 0xC0 else "AWD" if d[7] in (0x20, 0x21) else "unrecognised") if len(d) > 7 else None


def park_state(d):     # EGS DA2E: 06 Park engine off, 01 Park engine running, 0A R/N/D (DSC_25 car)
    return {6: "Park, engine off", 1: "Park, engine running", 10: "R/N/D"}.get(d[1], "unrecognised") if len(d) == 2 and d[0] == 0 else None


ECU_READS = {"19": (("4002 LMV target (F-series LMV 0F1480)", "224002", lmv_f_series),
                    ("DB32 transfer case mode (G-series)", "22db32", lmv_g_series)),
             "29": (("DBE1 DSC mode capability", "22dbe1", lambda d: d.hex(" ") if d else None),)}


def decode(spec, data):
    """The worker's bd_decode_scaled: exact width, all-ones is unavailable, signed, scaled, plausibility bounds."""
    if len(data) != spec["width"] or data == b"\xff" * spec["width"]:
        return None
    raw = int.from_bytes(data, "big", signed=spec["signed"])
    value = raw * spec["mul"] / spec["div"] + spec["add"]
    return round(value, 4) if spec["lo"] <= value <= spec["hi"] else None


def read(args, ecu, request):
    """One request on its own connection (a late reply cannot match a later read); a timeout is reported, not raised."""
    result = {"ecu": ecu, "request": request.hex(" ")}
    try:
        with socket.create_connection((args.gateway, 6801), timeout=2, source_address=(args.local, 0)) as connection:
            result.update(exchange(connection, int(ecu, 16), request))
    except TimeoutError as error:
        result["error"] = str(error)
    time.sleep(0.2)
    return result


def emit(**fields):
    print(json.dumps(fields), flush=True)


def identify(args, ecu):
    result = read(args, ecu, read_request("22f150"))
    sgbd = sgbd_lookup(ecu, result["data"].replace(" ", "")) if "data" in result else None
    emit(step="identify", ecu=ecu, reply=result.get("reply"), nrc=result.get("nrc"), error=result.get("error"), sgbd=sgbd)
    return sgbd


def obd_check(args, slot_name):
    pid, convert, unit = OBD_CHECK[slot_name]
    result = read(args, "12", bytes.fromhex(pid))
    data = bytes.fromhex(result["data"].replace(" ", "")) if "data" in result else b""
    try:
        return {"obd": pid, "obd_value": convert(data), "unit": unit} if data else {"obd": pid, "obd_value": None}
    except IndexError:
        return {"obd": pid, "obd_value": None}


def decoded_as_known(candidates, did, data):
    """Every (sgbd/signal) formula we hold for this DID that decodes the reply in range: a hint, not an answer."""
    return {"%s/%s" % key: decode(spec, data) for key, spec in candidates.get(did, {}).items()
            if decode(spec, data) is not None}


def verify(args):
    dme, egs = load_tables()
    dme_sgbd = identify(args, "12")
    row = dme.get((dme_sgbd or "").lower())
    if row:
        emit(step="dme", status="known", sgbd=dme_sgbd,
             note="running this SGBD's own DIDs from dme_signal_table.h; 'value' is our decode, 'obd' the cross-check")
        plan = [(name, spec) for name, spec in zip(SLOTS, row) if spec]
        for name, spec in zip(SLOTS, row):
            if not spec:
                emit(step="dme-did", signal=name, status="no verified DID for this SGBD: BoostDeck uses the PID or leaves it blank")
    else:
        emit(step="dme", status="unknown" if not dme_sgbd else "no-row", sgbd=dme_sgbd,
             note="this SGBD is not in our signal tables yet: BoostDeck would keep the dme8ff_r defaults. Probing the defaults and "
                  "every other DID we know; an answering DID is a candidate only until it is checked against the dash or an OBD value")
        plan = [(name, spec) for name, spec in zip(SLOTS, dme["dme8ff_r"]) if spec]
    candidates = {}
    for sgbd_name, slots in dme.items():
        for name, spec in zip(SLOTS, slots):
            if spec:
                candidates.setdefault(spec["did"], {})[(sgbd_name, name)] = spec
    answered = 0
    for name, spec in plan:
        result = read(args, "12", bytes.fromhex("22%04x" % spec["did"]))
        data = bytes.fromhex(result["data"].replace(" ", "")) if "data" in result else b""
        line = dict(step="dme-did", signal=name, did="%04X" % spec["did"], reply=result.get("reply"),
                    nrc=result.get("nrc"), error=result.get("error"))
        if data:
            answered += 1
            line["value"] = decode(spec, data)
            if line["value"] is None:
                line["status"] = "answered, but the reply does not decode with this row's width/scale"
            if not row:
                line["as_known"] = decoded_as_known(candidates, spec["did"], data)
            if name in OBD_CHECK:
                line.update(obd_check(args, name))
        emit(**line)
    if not row:
        for did in sorted(candidates):
            if did in {spec["did"] for _, spec in plan}:
                continue
            result = read(args, "12", bytes.fromhex("22%04x" % did))
            if "data" in result:
                data = bytes.fromhex(result["data"].replace(" ", ""))
                answered += 1
                emit(step="dme-candidate", did="%04X" % did, reply=result["reply"],
                     as_known=decoded_as_known(candidates, did, data))
    egs_sgbd = identify(args, "18")
    spec = egs.get((egs_sgbd or "").lower())
    if spec:
        emit(step="egs", status="known", sgbd=egs_sgbd, note="reading this SGBD's own transmission-temperature DID")
        result = read(args, "18", bytes.fromhex("22%04x" % spec["did"]))
        data = bytes.fromhex(result["data"].replace(" ", "")) if "data" in result else b""
        emit(step="egs-did", did="%04X" % spec["did"], reply=result.get("reply"), nrc=result.get("nrc"),
             error=result.get("error"), value=decode(spec, data) if data else None)
    else:
        emit(step="egs", status="unknown" if not egs_sgbd else "no-row", sgbd=egs_sgbd,
             note="no override row for this gearbox: BoostDeck reads DA12. Trying every gearbox temperature read we know")
        for label, text, convert in EGS_CANDIDATES:
            result = read(args, "18", bytes.fromhex(text))
            data = bytes.fromhex(result["data"].replace(" ", "")) if "data" in result else b""
            try:
                value = convert(data) if data else None
            except IndexError:
                value = None
            emit(step="egs-candidate", read=label, reply=result.get("reply"), nrc=result.get("nrc"),
                 error=result.get("error"), value_degC=value)
    # An unverified candidate (#130: no gearbox SGBD defines it): read it beside the EGS reads so warm, driven cars can confirm or refute it.
    result = read(args, "12", bytes.fromhex("224650"))
    data = bytes.fromhex(result["data"].replace(" ", "")) if "data" in result else b""
    emit(step="dme-gearbox-candidate", read="DME 4650 (unverified gearbox temperature candidate, raw*0.75-48)",
         reply=result.get("reply"), nrc=result.get("nrc"), error=result.get("error"),
         value_degC=data[0] * 0.75 - 48 if len(data) == 1 else None,
         note="compare with the EGS reads above, ideally warm and after a drive; cold the two always agree")
    result = read(args, "18", bytes.fromhex("22da2e"))
    data = bytes.fromhex(result["data"].replace(" ", "")) if "data" in result else b""
    emit(step="egs-park", read="DA2E Park state", reply=result.get("reply"), nrc=result.get("nrc"),
         error=result.get("error"), meaning=park_state(data) if data else None)
    others = {}
    dsc = load_dsc()
    for ecu in ("19", "29"):
        sgbd = identify(args, ecu)
        others[ecu] = sgbd
        index = None
        if ecu == "29" and sgbd is None:
            emit(step="dsc", status="unknown", note="this DSC index is not in dsc_control_table.h: xDrive Control would refuse it. "
                                                    "Post the identify line so it can be added")
        elif ecu == "29":
            known = [row for row in dsc.values() if row[0].lower() == sgbd.lower()]
            emit(step="dsc", status="known", sgbd=sgbd, chassis=[row[1] for row in known],
                 verified_write=any(row[2] for row in known),
                 note="read-only here; xDrive Control only writes where an SGBD has been verified on a car")
        elif sgbd is None:
            emit(step="lmv", status="unknown", note="this transfer-case index is not in f150_table.h; probing its mode reads anyway")
        else:
            emit(step="lmv", status="known", sgbd=sgbd)
        for label, text, convert in ECU_READS[ecu]:
            result = read(args, ecu, bytes.fromhex(text))
            data = bytes.fromhex(result["data"].replace(" ", "")) if "data" in result else b""
            try:
                meaning = convert(data) if data else None
            except IndexError:
                meaning = None
            emit(step="ecu%s-read" % ecu, read=label, reply=result.get("reply"), nrc=result.get("nrc"),
                 error=result.get("error"), meaning=meaning)
    emit(step="done", dme_sgbd=dme_sgbd, egs_sgbd=egs_sgbd, transfer_case_sgbd=others["19"], dsc_sgbd=others["29"],
         dme_reads_answered=answered,
         next="post these lines on the pull request together with chassis, engine, gearbox and firmware")


def sweep(args):
    first, last = args.sweep
    if not 0 <= first <= last <= 0xFFFF:
        raise SystemExit("--sweep takes two DIDs, 0000 to FFFF, lowest first")
    emit(step="sweep", ecu=args.ecu, first="%04X" % first, last="%04X" % last,
         note="read-only 22 requests, about 4 per second; only DIDs that answer are listed (NRC 31 is silent)")
    for did in range(first, last + 1):
        result = read(args, args.ecu, bytes.fromhex("22%04x" % did))
        if result.get("nrc") not in ("31", "11", "12") and ("data" in result or "nrc" in result):
            emit(step="sweep-hit", did="%04X" % did, reply=result.get("reply"), nrc=result.get("nrc"))
    emit(step="done")


def main():
    parser = argparse.ArgumentParser(description=__doc__)
    parser.add_argument("--local", required=True, type=enet_address, help="computer's wired ENET IPv4")
    parser.add_argument("--gateway", required=True, type=enet_address, help="diagnostic gateway IPv4")
    parser.add_argument("--ecu", choices=("12", "18", "19", "29"), default="12", help="12 DME, 18 EGS, 19 transfer case, 29 DSC")
    parser.add_argument("--identify", action="store_true", help="read 22 F150 on DME, EGS, transfer case and DSC and name each SGBD")
    parser.add_argument("--verify", action="store_true",
                        help="identify the DME, EGS, transfer case and DSC; run the DIDs our tables hold for each known SGBD (or, for an "
                             "unknown one, every candidate we know) and cross-check against OBD PIDs")
    parser.add_argument("--sweep", nargs=2, metavar=("FIRST", "LAST"), type=lambda v: int(v, 16),
                        help="read every DID from FIRST to LAST (hex) on --ecu and list the ones that answer; about 4 per second")
    parser.add_argument("requests", nargs="*", type=read_request)
    args = parser.parse_args()
    modes = bool(args.requests) + args.identify + args.verify + bool(args.sweep)
    if args.local == args.gateway or len(args.requests) > 12 or modes != 1:
        parser.error("use separate local and gateway IPs and exactly one of --identify, --verify, --sweep or 1-12 explicit requests")
    if args.ecu != "18" and EGS_LEGACY_FLUID_TEMP in args.requests:
        parser.error("210a is only available with --ecu 18 (EGS)")
    jobs = [(ecu, read_request("22f150")) for ecu in ("12", "18", "19", "29")] if args.identify else [(args.ecu, r) for r in args.requests]
    try:
        if args.verify or args.sweep:
            (verify if args.verify else sweep)(args)
            return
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
