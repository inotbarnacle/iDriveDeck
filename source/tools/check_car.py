#!/usr/bin/env python3
"""Show what a parked car gives iDriveDeck: its engine, gearbox and head unit, and the readings it answers.

Connect the computer to the car with an ENET cable and switch the ignition on. With the engine idling, the values are
easier to judge. This only reads: it sends the requests that the apps send, and a few candidates that no app uses yet.
"""
import argparse
from collections import namedtuple
from functools import partial
import json
from pathlib import Path
import re
import socket
import sys
import time

from probe_signals import enet_address, exchange

TABLES = Path(__file__).resolve().parents[1] / "native/src/common"
PORT, IDENTIFICATION_PORT = 6801, 6811
ENGINE, GEARBOX, BRAKES, STEERING, LIGHTS, HEAD_UNIT = 0x12, 0x18, 0x29, 0x30, 0x40, 0x63
KPA_PER_PSI = 6.894757

# A row of the C tables. The apps use the same ones, so a reading looks here as it does on the car's screen.
Slot = namedtuple("Slot", "present width signed did multiply divide add low high")
Tables = namedtuple("Tables", "computers engines gearboxes")
DEFAULT_ENGINE, DEFAULT_GEARBOX = "dme8ff_r", Slot(1, 2, 0, 0xDA12, 1, 1, -48, -48, 180)

# Standard PIDs: size in bytes, the value from the raw number, and its limits, as in bd_decode_obd in gauge_core.c.
PIDS = {0x05: (1, lambda raw: raw - 40, -40, 215), 0x0B: (1, float, 0, 255), 0x0C: (2, lambda raw: raw / 4, 0, 65535),
        0x0D: (1, float, 0, 255), 0x0E: (1, lambda raw: raw / 2 - 64, -64, 63.5),
        0x0F: (1, lambda raw: raw - 40, -40, 215), 0x11: (1, lambda raw: raw / 2.55, 0, 100),
        0x23: (2, lambda raw: raw / 10, 0, 65535), 0x24: (4, lambda raw: (raw >> 16) / 32768, 0, 2),
        0x33: (1, float, 0, 255), 0x42: (2, lambda raw: raw / 1000, 6, 18), 0x5C: (1, lambda raw: raw - 40, -40, 170)}
# Name, unit, place in the engine's table row, PID.
READINGS = (("Ambient pressure", "kPa", 0, 0x33), ("Boost pressure, absolute", "kPa", 1, 0x0B), ("Lambda", "", 2, 0x24),
            ("Ignition timing", "deg", 3, 0x0E), ("Intake air", "C", 4, 0x0F), ("Rail pressure", "bar", 5, 0x23),
            ("Oil pressure", "bar", 6, None), ("Coolant", "C", 7, 0x05), ("Oil temperature", "C", None, 0x5C),
            ("Engine speed", "rpm", None, 0x0C), ("Road speed", "km/h", None, 0x0D), ("Throttle", "%", None, 0x11),
            ("Battery", "V", None, 0x42))
# DIDs that the OBDb community project lists for MINIs. The formula depends on the size of the reply: multiply, add.
CANDIDATES = (("Ambient pressure", "kPa", 0x4201, {2: (1 / 256, 0)}),
              ("Boost pressure, absolute", "kPa", 0x4205, {2: (1 / 128, 0)}),
              ("Rail pressure", "bar", 0x56D7, {2: (1 / 50, 0)}),
              ("Oil pressure", "bar", 0x586F, {2: (1 / 1000, 0)}),
              ("Oil pressure, absolute", "kPa", 0x4436, {2: (1 / 10, 0)}),
              ("Coolant", "C", 0x4300, {1: (.75, -48), 2: (.1, -273.15)}),
              ("Gearbox temperature", "C", 0x4650, {1: (.75, -48)}))
PART_KINDS = {1: "HWEL", 2: "HWAP", 3: "HWFR", 5: "CAFD", 6: "BTLD", 7: "FLSL", 8: "SWFL", 9: "SWFF", 10: "SWPF",
              12: "IBAD"}
# The hardware numbers (HWEL) of the head units, first and last of each series. They are in BMW's bulletin SIB 65 15 19
# and in MINI's SIM 65 02 19, which is for model years 2014 to 2018. EntryNav2 isn't in them.
HARDWARE = (("EntryNav, the first generation. The installer doesn't support it",
             ((0x116C, 0x116C), (0x116E, 0x116E), (0x1170, 0x1170), (0x1703, 0x1709), (0x19F7, 0x19FC),
              (0x2746, 0x2755))),
            ("Original NBT. The installer doesn't support it",
             ((0x0DF5, 0x0DF8), (0x0DFF, 0x0DFF), (0x1018, 0x101A), (0x1294, 0x1296), (0x18C2, 0x18C3),
              (0x1A41, 0x1A45))),
            ("NBT Evo. The installer supports it with ID5 or ID6",
             ((0x22E3, 0x22E8), (0x2479, 0x247B), (0x26B9, 0x26BB), (0x2AB8, 0x2AB9), (0x2C14, 0x2C14),
              (0x2FC2, 0x2FC5), (0x31DC, 0x31E1), (0x3A09, 0x3A0E))))


def load_tables(folder=TABLES):
    def read(name):
        return (folder / name).read_text(encoding="utf-8")

    def slots(text):
        for fields in re.findall(r"\{([^{}]+)\}", text):
            values = [int(value, 16) if value.startswith("0x") else float(value) for value in fields.split(",")]
            yield Slot(*(int(value) for value in values[:4]), *values[4:])

    computers = {(int(ecu, 16), int(index, 16)): (name, model) for ecu, index, name, model in re.findall(
        r'\{0x(\w{2}), 0x(\w{6}), "(\w+)"\}, /\* \w+ (\w+) \*/', read("f150_table.h"))}
    engines = {name: list(slots(row)) for name, row in re.findall(
        r'^    \{"(\w+)", \{(.+)\}\},$', read("dme_signal_table.h"), re.M)}
    gearboxes = {name: next(slots(row)) for name, row in re.findall(
        r'^    \{"(\w+)",\s+(\{.+\})\},$', read("egs_signal_table.h"), re.M)}
    return Tables(computers, engines, gearboxes)


def decode_slot(slot, data):
    """bd_decode_scaled in gauge_core.c. All ones means unavailable."""
    if len(data) != slot.width or data == b"\xff" * slot.width:
        return None
    value = int.from_bytes(data, "big", signed=bool(slot.signed)) * slot.multiply / slot.divide + slot.add
    return value if slot.low <= value <= slot.high else None


def decode_pid(pid, data):
    size, formula, low, high = PIDS[pid]
    if len(data) != size:
        return None
    value = formula(int.from_bytes(data, "big"))
    return value if low <= value <= high else None


def decode_pedal(data):
    """Road Jet's accelerator reading: 8192 is fully down."""
    raw = int.from_bytes(data, "big")
    return raw / 81.92 if len(data) == 2 and raw <= 8192 else None


def decode_steering(data):
    """Road Jet's steering reading: hundredths of a degree, positive to the left. Its last byte is 3 when valid."""
    angle = int.from_bytes(data[:4], "big", signed=True) / 100
    return angle if len(data) == 7 and data[6] == 3 and abs(angle) <= 900 else None


def software_parts(data):
    """The part numbers in a reply to 22 F101, such as SWFL-00002720-007.039.008.

    They end the reply, eight bytes each: the kind, the number, which starts with two zeros, and the version. What comes
    before them is left out. It can name the workshop that programmed the car."""
    parts = []
    while len(data) >= 8 and data[-8] and data[-7:-5] == b"\0\0":
        kind, number, version = data[-8], data[-7:-3], data[-3:]
        name = PART_KINDS.get(kind, f"{kind:02X}")
        parts.insert(0, f"{name}-{number.hex().upper()}-" + ".".join(f"{v:03}" for v in version))
        data = data[:-8]
    return parts


def head_unit_name(parts):
    """SWFL 2720 is the interface of an NBT Evo: version 1 is ID4 and version 7 is ID5 or ID6. See COMPATIBILITY.md.
    BTLD 34AC is the bootloader of EntryNav2. The other head units show by their hardware number."""
    for part in parts:
        if part.startswith("SWFL-00002720-"):
            return {"001": "NBT Evo with ID4. It needs an update to ID5 or ID6 first",
                    "007": "NBT Evo with ID5 or ID6. The installer supports it"}.get(part[14:17], "NBT Evo")
        if part.startswith("BTLD-000034AC-"):
            return "EntryNav2. The installer supports it"
    for number in (int(part[5:13], 16) for part in parts if part.startswith("HWEL-")):
        for name, series in HARDWARE:
            if any(first <= number <= last for first, last in series):
                return name
    return "not recognized. See MINI-F56.md for how to tell from the map name"


class Car:
    def __init__(self, gateway, local=None, port=PORT, pause=.1):
        self.address, self.source, self.pause = (gateway, port), (local, 0) if local else None, pause
        self.log = []
        self.answered, self.silent = set(), {}

    def ask(self, computer, request):
        """Sends one request and returns its log entry. A computer that ignores its first two isn't asked again."""
        raw = bytes.fromhex(request)
        if raw[0] not in (0x01, 0x22):
            raise ValueError("only read requests are allowed")
        entry = {"computer": f"{computer:02X}", "request": request}
        if computer not in self.answered and self.silent.get(computer, 0) >= 2:
            return dict(entry, error="no reply")
        self.log.append(entry)
        time.sleep(self.pause)
        try:
            # A separate connection prevents a late response from matching a later read.
            connection = socket.create_connection(self.address, timeout=2, source_address=self.source)
        except OSError as error:
            raise ValueError(f"No connection to the car at {self.address[0]}: {error}") from None
        with connection:
            try:
                entry.update(exchange(connection, computer, raw))
                self.answered.add(computer)
            except (TimeoutError, socket.timeout, ConnectionError):  # a timeout has its own type before Python 3.10
                entry["error"] = "no reply"
                self.silent[computer] = self.silent.get(computer, 0) + 1
        return entry

    def data(self, computer, request):
        """The data bytes of the reply, empty when there is none."""
        return bytes.fromhex(self.ask(computer, request).get("data", ""))

    def value(self, computer, request, decode):
        """What the reply says according to decode, or why there is no value."""
        entry = self.ask(computer, request)
        value = decode(bytes.fromhex(entry["data"])) if "data" in entry else None
        if value is not None:
            return {"request": request, "value": value}
        reason = f"refused ({entry['nrc']})" if "nrc" in entry else entry.get("error", "unusable value")
        return {"request": request, "value": None, "outcome": reason}


def identify(car, tables, computer):
    data = car.data(computer, "22f150")
    if len(data) < 3:
        return {"answered": computer in car.answered}
    index = int.from_bytes(data[-3:], "big")
    name, model = tables.computers.get((computer, index), ("", ""))
    return {"answered": True, "index": f"{index:06X}", "name": name, "model": model}


def listed_pids(car):
    """The standard PIDs the engine says it has. EntryNav2's BoostDeck reads only these."""
    listed = []
    for block in (0x00, 0x20, 0x40):
        bits = int.from_bytes(car.data(ENGINE, f"01{block:02x}"), "big")
        listed += [f"{block + 1 + place:02X}" for place in range(32) if bits >> (31 - place) & 1]
        if not bits & 1:
            break
    return listed


def check(car, tables):
    """Asks everything once and returns the report."""
    speed = car.data(ENGINE, "010d")
    if ENGINE not in car.answered:
        speed = car.data(ENGINE, "010d")
        if ENGINE not in car.answered:
            raise ValueError("The engine computer didn't answer. Switch on the ignition and close other diagnostic apps.")
    if any(speed):
        raise ValueError("The car is moving. Park it first.")

    engine = identify(car, tables, ENGINE)
    row = tables.engines.get(engine.get("name", "").lower())
    engine.update(known=bool(row), listed_pids=listed_pids(car))
    slots = row or tables.engines[DEFAULT_ENGINE]
    readings = []
    for name, unit, place, pid in READINGS:
        reading = {"name": name, "unit": unit}
        if place is not None and slots[place].present:
            reading["bmw"] = car.value(ENGINE, f"22{slots[place].did:04x}", partial(decode_slot, slots[place]))
        if pid:
            reading["standard"] = car.value(ENGINE, f"01{pid:02x}", partial(decode_pid, pid))
        readings.append(reading)
    pedal = {"name": "Accelerator pedal", "unit": "%"}
    for source, request, decode in (("bmw", "22480b", decode_pedal), ("bmw", "225814", decode_pedal),
                                    ("standard", "015a", lambda data: data[0] / 2.55 if len(data) == 1 else None)):
        pedal[source] = car.value(ENGINE, request, decode)
        if pedal[source]["value"] is not None:  # like Road Jet, which keeps to the first that works
            break
    steering = car.value(STEERING, "22db57", decode_steering)
    readings += [pedal, {"name": "Steering angle", "unit": "deg", "bmw": steering}]

    gearbox = identify(car, tables, GEARBOX)
    slot = tables.gearboxes.get(gearbox.get("name", "").lower(), DEFAULT_GEARBOX)
    temperature = car.value(GEARBOX, f"22{slot.did:04x}", partial(decode_slot, slot))
    if temperature["value"] is None and slot is not DEFAULT_GEARBOX:  # the apps change to it in the end: egs_state.h
        default = car.value(GEARBOX, f"22{DEFAULT_GEARBOX.did:04x}", partial(decode_slot, DEFAULT_GEARBOX))
        temperature = default if default["value"] is not None else temperature
    gearbox["answered"] = GEARBOX in car.answered
    if gearbox["answered"]:
        readings.append({"name": "Gearbox temperature", "unit": "C", "bmw": temperature})

    used = {reading["bmw"]["request"] for reading in readings if "bmw" in reading}
    candidates = []
    for name, unit, did, formulas in CANDIDATES:
        request = f"22{did:04x}"
        data = car.data(ENGINE, request) if request not in used else b""
        if data:
            multiply, add = formulas.get(len(data), (None, None))
            raw = int.from_bytes(data, "big")
            usable = multiply is not None and raw not in (0, 256 ** len(data) - 1)
            candidates.append({"name": name, "unit": unit, "request": request, "raw": data.hex(),
                               "value": raw * multiply + add if usable else None})

    brakes, lights = identify(car, tables, BRAKES), identify(car, tables, LIGHTS)
    lights["beamer"] = "index" in lights and bool(car.data(LIGHTS, "22d542"))
    head = identify(car, tables, HEAD_UNIT)
    parts = software_parts(car.data(HEAD_UNIT, "22f101"))
    head.update(answered=HEAD_UNIT in car.answered, software=parts, type=head_unit_name(parts))
    for entry in car.log:
        if entry["request"] == "22f101" and "data" in entry:
            # The start of this reply can name the workshop that programmed the car. Keep the part numbers only.
            entry["reply"] = entry["data"] = "see head_unit"
    return {"engine": engine, "gearbox": gearbox, "brakes": brakes, "lights": lights, "head_unit": head,
            "readings": readings, "candidates": candidates, "requests": car.log}


def best(report, name):
    """The value of a reading, whichever request gave it."""
    for reading in report["readings"]:
        if reading["name"] == name:
            for source in ("bmw", "standard"):
                if reading.get(source, {}).get("value") is not None:
                    return reading[source]["value"]
    return None


def summary(report):
    """What the apps can show with these readings."""
    def without(names):
        return [name.lower() for name in names if best(report, name) is None]

    gearbox = ["Gearbox temperature"] * report["gearbox"]["answered"]
    boost, ambient = best(report, "Boost pressure, absolute"), best(report, "Ambient pressure")
    gauges = ["Lambda", "Ignition timing", "Intake air", "Rail pressure", "Oil pressure", "Coolant"] + gearbox
    missing = ["boost"] * (None in (boost, ambient)) + without(gauges)
    total = 1 + len(gauges)
    lines = [f"BoostDeck: {total - len(missing)} of {total} readings available"
             + (", without " + ", ".join(missing) if missing else "")]
    if None not in (boost, ambient):
        lines[0] += f". Boost is {(boost - ambient) / KPA_PER_PSI:.1f} psi"
    for apps, names in (("WarmDeck", ["Oil temperature", "Coolant"] + gearbox),
                        ("ShiftDeck and LaunchDeck", ["Engine speed", "Road speed"]),
                        ("Road Jet", ["Accelerator pedal", "Steering angle"])):
        missing = without(names)
        lines.append(f"{apps}: " + ("no " + " or ".join(missing) if missing else "all readings available"))
    lines.append("BEAMer: " + ("the light module answers" if report["lights"]["beamer"] else "no supported light module"))
    return lines


def text(report):
    def computer(entry):
        if "index" not in entry:
            return "answers, but doesn't identify itself" if entry["answered"] else "no reply"
        if not entry["name"]:
            return f"unknown to iDriveDeck ({entry['index']})"
        return f"{entry['name']} ({entry['index']}), listed for the {entry['model']}"

    def amount(value, unit):
        return f"{value:.4g} {unit}".strip()

    def cell(source, unit):
        if source is None:
            return "-"
        shown = source.get("outcome") or amount(source["value"], unit)
        return f"{shown} [{source['request'][:2]} {source['request'][2:].upper()}]"

    gearbox, head = report["gearbox"], report["head_unit"]
    lines = ["Engine     " + computer(report["engine"]),
             "Gearbox    " + (computer(gearbox) if gearbox["answered"]
                              else "no gearbox computer. That is normal with a manual"),
             "Brakes     " + computer(report["brakes"]),
             "Head unit  " + (head["type"] if head["answered"] else "no reply")]
    details = [f"index {head['index']}"] if "index" in head else []
    details += [part for part in head["software"] if part.startswith(("HWEL", "BTLD", "SWFL-00002720"))]
    lines += [" " * 11 + detail for detail in details]
    lines += ["", f"{'Reading':<26}{'BMW request':<28}Standard request"]
    for reading in report["readings"]:
        lines.append(f"{reading['name']:<26}{cell(reading.get('bmw'), reading['unit']):<28}"
                     + cell(reading.get("standard"), reading["unit"]))
    if report["candidates"]:
        lines += ["", "Candidates that no app uses for this engine yet. Compare them with a trusted readout first:"]
    for candidate in report["candidates"]:
        value, request = candidate["value"], candidate["request"]
        shown = f"raw {candidate['raw']}" if value is None else amount(value, candidate["unit"])
        lines.append(f"{candidate['name']:<26}{shown} [22 {request[2:].upper()}]")
    return "\n".join(lines + [""] + summary(report))


def enet_addresses():
    """This computer's addresses that can be on the ENET cable. Connecting a UDP socket sends nothing."""
    found = []
    with socket.socket(socket.AF_INET, socket.SOCK_DGRAM) as probe:
        try:
            probe.connect(("169.254.255.254", IDENTIFICATION_PORT))
            found.append(probe.getsockname()[0])
        except OSError:
            pass
    try:
        found += socket.gethostbyname_ex(socket.gethostname())[2]  # all adapters, on Windows
    except OSError:
        pass
    usable = []
    for address in dict.fromkeys(found):
        try:
            usable.append(enet_address(address))
        except argparse.ArgumentTypeError:
            pass
    return usable


def find_gateway(local, broadcast="169.254.255.255", port=IDENTIFICATION_PORT):
    """The car's diagnostic address on this adapter, or None. The reply contains the VIN, which is ignored."""
    with socket.socket(socket.AF_INET, socket.SOCK_DGRAM) as search:
        search.setsockopt(socket.SOL_SOCKET, socket.SO_BROADCAST, 1)
        search.bind((local, 0))
        search.sendto(bytes.fromhex("000000000011"), (broadcast, port))
        end = time.monotonic() + 2
        while time.monotonic() < end:
            search.settimeout(max(end - time.monotonic(), .01))
            try:
                reply, (address, _) = search.recvfrom(4096)
            except (TimeoutError, socket.timeout):
                break
            if reply[4:6] == b"\x00\x11" and b"DIAGADR10" in reply:
                return address
    return None


def main():
    parser = argparse.ArgumentParser(description=__doc__, formatter_class=argparse.RawDescriptionHelpFormatter)
    parser.add_argument("--local", type=enet_address, help="computer's wired ENET IPv4, found by itself if left out")
    parser.add_argument("--gateway", type=enet_address, help="diagnostic gateway IPv4, found by itself if left out")
    parser.add_argument("--out", type=Path, help="also save the full report as this new JSON file")
    args = parser.parse_args()
    if args.out and args.out.exists():
        parser.error(f"{args.out} already exists")
    try:
        local, gateway = args.local, args.gateway
        if not gateway:
            adapters = [local] if local else enet_addresses()
            if not adapters:
                raise ValueError("No 169.254.x.x network adapter found. Check the ENET cable.")
            for local in adapters:
                gateway = find_gateway(local)
                if gateway:
                    break
            else:
                raise ValueError("No car answered. Switch on the ignition, or give --gateway if you know its address.")
        report = check(Car(gateway, local), load_tables())
        if args.out:
            args.out.write_text(json.dumps(report, indent=2) + "\n", encoding="utf-8")
        print(text(report))
        if args.out:
            print(f"\nSaved {args.out}. It has no VIN.")
    except (OSError, ValueError) as error:
        sys.exit(str(error))


if __name__ == "__main__":
    main()
