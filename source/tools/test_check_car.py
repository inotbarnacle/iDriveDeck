"""The car check against a simulated MINI F56. This shows what it asks and says, not that a car answers this way."""
from contextlib import redirect_stdout
import ctypes
from io import StringIO
import json
from pathlib import Path
import socket
import sys
import tempfile
import threading
import unittest
from unittest.mock import patch

import check_car

ROOT = Path(__file__).resolve().parents[1]
sys.path.append(str(ROOT / "entrynav/tests"))
from simulated_car import F56_AUTOMATIC, F56_DOUBLE_CLUTCH, F56_ENGINE, SimulatedCar  # noqa: E402

VIN = b"WMWXR310X0T000000"
WORKSHOP = "31303539"  # digits in the start of the head unit's part list, which names who programmed the car
ENGINE = dict(F56_ENGINE, **{"010d": "00", "0142": "36b0", "22480b": "0800"})
MANUAL = {"22f150": None, "22da12": None}  # no gearbox computer. The check waits four seconds for it
# Parts that real head units named: a first EntryNav in a BMW 318i from 2017 (ulascansenturk/entrynav1-recon on GitHub)
# and an EntryNav2 in a MINI Clubman from 2022 (issue 137 of Jiraiya43/EntryNav2-Android-Auto).
ENTRYNAV = ("01000019f7040303", "070000246e820f01", "0600001aba820b01", "080000245c820b01", "0c0000246a820b03",
            "0500000ded030f25")
ENTRYNAV2 = ("0100005d1d020201", "0200004751ffffff", "06000034ac02a201", "0800003bb802a201", "0500001ef606390a")
# The table in MINI's bulletin SIM 65 02 19, without the numbers for rear seat screens.
BULLETIN = {
    "^EntryNav, the first generation": """116C 116E 1703 1704 1705 1706 19F9 19FA 19FC 274C 274D 274E 274F 2750 2753 2754
        1170 1707 1708 1709 19F7 19F8 19FB 2746 2747 2748 2749 274A 274B 2751 2752 2755""",
    "^Original NBT": "DF5 DF6 DF7 DF8 DFF 1018 1019 101A 1294 1295 1296 18C2 18C3 1A41 1A42 1A43 1A44 1A45",
    "^NBT Evo": """22E3 22E4 22E5 22E6 22E7 22E8 31DC 31DD 31DE 31DF 31E0 31E1 2479 247A 247B 26B9 26BA 26BB 2AB8 2AB9
        2C14 2FC2 2FC3 2FC4 2FC5 3A09 3A0A 3A0B 3A0C 3A0D 3A0E"""}


def part_list(*parts):
    return ("0101" + f"{len(parts):04x}" + "161005" + WORKSHOP * 3 + "".join(parts))


def head_unit(version):
    return {"22f150": "0f1e40", "22f101": part_list("01000022e3010203", "0800002720" + version, "0500000fb1010101")}


def f56(gearbox=F56_AUTOMATIC, **more):
    return {0x12: dict(ENGINE, **more), 0x18: gearbox, 0x29: {"22f150": "0f1c50"}, 0x30: {"22db57": "fffffe0c000003"},
            0x40: {"22f150": "0f1c40", "22d542": "00"}, 0x63: head_unit("072708")}


class CheckCarTest(unittest.TestCase):
    @classmethod
    def setUpClass(cls):
        cls.tables = check_car.load_tables()

    def check(self, computers):
        with SimulatedCar(computers) as car:
            try:
                report = check_car.check(check_car.Car("127.0.0.1", port=car.port, pause=0), self.tables)
            finally:
                self.requests = [(computer, request) for _, computer, request in car.requests]
        return report, check_car.text(report)

    def test_manual_f56(self):
        report, text = self.check(f56(MANUAL))
        self.assertRegex(text, r"Engine +DME_BX8 \(0F1D20\), listed for the F56")
        self.assertIn("no gearbox computer. That is normal with a manual", text)
        self.assertIn("NBT Evo with ID5 or ID6. The installer supports it", text)
        self.assertRegex(text, r"Intake air +34.5 C \[22 580F\] +34 C \[01 0F\]")
        self.assertRegex(text, r"Coolant +- +90 C \[01 05\]")
        self.assertIn("BoostDeck: 6 of 7 readings available, without oil pressure. Boost is 8.7 psi", text)
        self.assertIn("WarmDeck: all readings available", text)
        self.assertRegex(text, r"Accelerator pedal +25 % \[22 480B\]")
        self.assertRegex(text, r"Steering angle +-5 deg \[22 DB57\]")
        self.assertIn("Road Jet: all readings available", text)
        self.assertIn("BEAMer: the light module answers", text)
        self.assertIn("5C", report["engine"]["listed_pids"])
        self.assertTrue(all(request[:2] in ("01", "22") for _, request in self.requests))
        self.assertLess(len(self.requests), 45)
        self.assertEqual([request for computer, request in self.requests if computer == 0x18], ["22f150", "22da12"])

    def test_both_automatics(self):
        for gearbox, name, request in ((F56_AUTOMATIC, "GSAW01", "22 403D"),
                                       (F56_DOUBLE_CLUTCH, "GSGE01QT", "22 40A0")):
            with self.subTest(name):
                _, text = self.check(f56(gearbox))
                self.assertRegex(text, rf"Gearbox +{name} ")
                self.assertRegex(text, rf"Gearbox temperature +85 C \[{request}\]")
                self.assertIn("BoostDeck: 7 of 8 readings available, without oil pressure", text)

    def test_automatic_without_a_temperature(self):
        _, text = self.check(f56({"22f150": "0f1c80"}))
        self.assertIn("refused (31) [22 403D]", text)
        self.assertIn("without oil pressure, gearbox temperature", text)
        self.assertIn("WarmDeck: no gearbox temperature", text)

    def test_automatic_that_only_answers_the_default_request(self):
        _, text = self.check(f56({"22f150": "0f1c80", "22da12": "008e"}))
        self.assertRegex(text, r"Gearbox temperature +94 C \[22 DA12\]")
        self.assertIn("WarmDeck: all readings available", text)

    def test_computers_that_do_not_identify_themselves(self):
        computers = {0x12: {request: reply for request, reply in ENGINE.items() if request != "22f150"},
                     **dict.fromkeys((0x18, 0x29, 0x30, 0x40, 0x63), {})}
        _, text = self.check(computers)
        for name in ("Engine", "Gearbox", "Brakes"):
            self.assertRegex(text, rf"{name} +answers, but doesn't identify itself")
        self.assertRegex(text, r"Head unit +not recognized")
        self.assertIn("BoostDeck: 6 of 8 readings available, without oil pressure, gearbox temperature", text)
        del computers[0x63]
        self.assertRegex(self.check(computers)[1], r"Head unit +no reply")

    def test_road_jet_takes_the_first_pedal_reading_and_needs_a_valid_angle(self):
        computers = f56(**{"22480b": "ffff", "015a": "33"})
        computers[0x30] = {"22db57": "00000064000002"}
        _, text = self.check(computers)
        self.assertRegex(text, r"Accelerator pedal +refused \(31\) \[22 5814\] +20 % \[01 5A\]")
        self.assertRegex(text, r"Steering angle +unusable value \[22 DB57\]")
        self.assertIn("Road Jet: no steering angle", text)

    def test_unlisted_engine_gets_the_reference_requests(self):
        report, text = self.check(f56(**{"22f150": "0f9998", "224300": "0e2f", "22586f": "0708"}))
        self.assertIn("unknown to iDriveDeck (0F9998)", text)
        self.assertRegex(text, r"Coolant +89.96 C \[22 4300\] +90 C \[01 05\]")
        self.assertRegex(text, r"Oil pressure +1.8 bar \[22 586F\]")
        self.assertRegex(text, r"Rail pressure +refused \(31\) \[22 56D7\] +100 bar \[01 23\]")
        self.assertIn("BoostDeck: 8 of 8 readings available", text)
        self.assertEqual(report["candidates"], [])

    def test_candidates_are_kept_apart(self):
        report, text = self.check(f56(**{"224436": "07d0", "224300": "b8", "224650": "00", "224201": "ffff"}))
        used, candidates = text.split("Candidates that no app uses for this engine yet")
        self.assertRegex(candidates, r"Oil pressure, absolute +200 kPa \[22 4436\]")
        self.assertRegex(candidates, r"Coolant +90 C \[22 4300\]")
        self.assertRegex(candidates, r"Gearbox temperature +raw 00 \[22 4650\]")  # zero and all ones mean no value
        self.assertRegex(candidates, r"Ambient pressure +raw ffff \[22 4201\]")
        self.assertNotIn("22 4436", used)
        self.assertIn("without oil pressure", text)
        self.assertEqual(len(report["candidates"]), 4)

    def test_stops_for_a_moving_car(self):
        with self.assertRaisesRegex(ValueError, "Park it first"):
            self.check(f56(**{"010d": "05"}))
        self.assertEqual(self.requests, [(0x12, "010d")])

    def test_engine_off_the_network(self):
        with self.assertRaisesRegex(ValueError, "Switch on the ignition"):
            self.check({0x12: {"010d": None}})
        self.assertEqual(self.requests, [(0x12, "010d")] * 2)

    def test_closed_connection_counts_as_no_reply(self):
        with socket.create_server(("127.0.0.1", 0)) as gateway:
            def close():
                connection, _ = gateway.accept()
                with connection:
                    connection.recv(64)

            thread = threading.Thread(target=close)
            thread.start()
            car = check_car.Car("127.0.0.1", port=gateway.getsockname()[1], pause=0)
            self.assertEqual(car.ask(0x18, "22f150")["error"], "no reply")
            thread.join(3)
        with self.assertRaisesRegex(ValueError, "No connection to the car"):
            car.ask(0x12, "010d")

    def test_only_reads(self):
        car = check_car.Car("127.0.0.1", port=1)
        for request in ("2ed542000100", "310100", "14ffffff", "1003", "3101"):
            with self.assertRaisesRegex(ValueError, "only read requests"):
                car.ask(0x12, request)
        self.assertEqual(car.log, [])

    def test_head_unit_types(self):
        for parts, expected in ((["0800002720013801"], "with ID4. It needs an update"),
                                (["0800002720071e01"], "with ID5 or ID6"), (["0800002720040000"], "^NBT Evo$"),
                                (["0800001234010000"], "not recognized"), ([], "not recognized")):
            names = check_car.software_parts(bytes.fromhex(part_list(*parts)))
            self.assertEqual(len(names), len(parts))
            self.assertRegex(check_car.head_unit_name(names), expected)
        self.assertEqual(check_car.software_parts(bytes.fromhex(part_list("0800002720072708", "ee00000001010203"))),
                         ["SWFL-00002720-007.039.008", "EE-00000001-001.002.003"])
        for broken in ("", "0101", "01010002" + "00" * 8, "0101ffff" + "00" * 40):
            self.assertEqual(check_car.software_parts(bytes.fromhex(broken)), [])

    def test_real_part_lists(self):
        for parts, first, expected in ((ENTRYNAV, "HWEL-000019F7-004.003.003", "^EntryNav, the first generation"),
                                       (ENTRYNAV2, "HWEL-00005D1D-002.002.001", "^EntryNav2. The installer supports")):
            names = check_car.software_parts(bytes.fromhex(part_list(*parts)))
            self.assertEqual((len(names), names[0]), (len(parts), first))
            self.assertRegex(check_car.head_unit_name(names), expected)

    def test_hardware_numbers_are_those_of_the_bulletin(self):
        expected = {int(number, 16): name for name, numbers in BULLETIN.items() for number in numbers.split()}
        self.assertEqual(len(expected), 81)
        names = {number: check_car.head_unit_name([f"HWEL-{number:08X}-001.002.003"]) for number in range(0x10000)}
        self.assertEqual({number for number, name in names.items() if "not recognized" not in name}, set(expected))
        for number, name in expected.items():
            self.assertRegex(names[number], name)

    def test_f56_with_the_first_entrynav(self):
        computers = f56()
        computers[0x63] = {"22f150": "0f1be0", "22f101": part_list(*ENTRYNAV)}
        _, text = self.check(computers)
        self.assertIn("Head unit  EntryNav, the first generation. The installer doesn't support it", text)
        self.assertIn("HWEL-000019F7-004.003.003", text)

    def test_report_leaves_out_who_programmed_the_car(self):
        report, _ = self.check(f56())
        saved = json.dumps(report)
        self.assertNotIn(WORKSHOP, saved.replace(" ", ""))
        self.assertIn("SWFL-00002720-007.039.008", saved)

    def test_finds_the_gateway_among_other_replies(self):
        with socket.socket(socket.AF_INET, socket.SOCK_DGRAM) as gateway:
            gateway.bind(("127.0.0.1", 0))
            gateway.settimeout(3)

            def answer():
                request, peer = gateway.recvfrom(64)
                self.assertEqual(request.hex(), "000000000011")
                for name in (b"DIAGADR63", b"DIAGADR10"):
                    body = name + b"BMWMAC000000000000BMWVIN" + VIN
                    gateway.sendto(len(body).to_bytes(4, "big") + b"\x00\x11" + body, peer)

            thread = threading.Thread(target=answer)
            thread.start()
            found = check_car.find_gateway("127.0.0.1", "127.0.0.1", gateway.getsockname()[1])
            thread.join(3)
            self.assertEqual(found, "127.0.0.1")
            self.assertIsNone(check_car.find_gateway("127.0.0.1", "127.0.0.1", gateway.getsockname()[1]))

    def test_command_saves_a_new_report_only(self):
        connect = check_car.Car
        with SimulatedCar(f56()) as car, tempfile.TemporaryDirectory() as folder, \
                patch("check_car.enet_addresses", return_value=["169.254.1.2", "169.254.10.2"]), \
                patch("check_car.find_gateway", side_effect=lambda local: "169.254.10.3" if "10" in local else None), \
                patch("check_car.Car", side_effect=lambda *_: connect("127.0.0.1", port=car.port, pause=0)) as opened:
            out = Path(folder) / "car.json"
            with patch("sys.argv", ["check_car.py", "--out", str(out)]), redirect_stdout(StringIO()) as shown:
                check_car.main()
            opened.assert_called_once_with("169.254.10.3", "169.254.10.2")
            self.assertIn("BoostDeck: 7 of 8", shown.getvalue())
            self.assertEqual(json.loads(out.read_text())["engine"]["name"], "DME_BX8")
            with patch("sys.argv", ["check_car.py", "--out", str(out)]), patch("sys.stderr"), \
                    self.assertRaises(SystemExit):
                check_car.main()
            opened.assert_called_once()

    def test_every_table_row_is_read(self):
        for name, rows in (("f150_table.h", self.tables.computers), ("dme_signal_table.h", self.tables.engines),
                           ("egs_signal_table.h", self.tables.gearboxes)):
            lines = (check_car.TABLES / name).read_text().splitlines()
            self.assertEqual(len(rows), sum(line.startswith(('    {"', "    {0x")) for line in lines), name)
        self.assertTrue(all(8 <= len(row) <= 9 for row in self.tables.engines.values()))
        self.assertIn(check_car.DEFAULT_ENGINE, self.tables.engines)

    def test_values_match_the_apps(self):
        path = ROOT / "native/build/gauge_core.so"
        if not path.is_file():
            self.skipTest("run make -C native build/gauge_core.so first")
        core, value = ctypes.CDLL(str(path)), ctypes.c_double()
        core.bd_decode_scaled.argtypes = [ctypes.c_uint, ctypes.c_int, ctypes.c_char_p, ctypes.c_size_t] + \
            [ctypes.c_double] * 5 + [ctypes.POINTER(ctypes.c_double)]
        core.bd_decode_obd.argtypes = core.bd_decode_did.argtypes = \
            [ctypes.c_uint, ctypes.c_char_p, ctypes.c_size_t, ctypes.POINTER(ctypes.c_double)]

        def same(accepted, ours, what):
            self.assertEqual(bool(accepted), ours is not None, what)
            if accepted:
                self.assertAlmostEqual(value.value, ours, 6, what)

        def samples(size):
            step = 1 if size == 1 else 251
            return [raw.to_bytes(size, "big") for raw in (*range(0, 256 ** min(size, 2), step), 256 ** size - 1)]

        rows = [slot for row in self.tables.engines.values() for slot in row if slot.present]
        for slot in rows + list(self.tables.gearboxes.values()):
            for data in samples(slot.width):
                same(core.bd_decode_scaled(slot.width, slot.signed, data, len(data), slot.multiply, slot.divide, slot.add,
                                           slot.low, slot.high, value), check_car.decode_slot(slot, data), (slot, data))
        for data in samples(2)[:-1]:  # DA12 has no value for unavailable in the apps
            same(core.bd_decode_did(0xDA12, data, 2, value), check_car.decode_slot(check_car.DEFAULT_GEARBOX, data), data)
        for pid, (size, *_) in check_car.PIDS.items():
            for data in samples(size) + [b"", b"\x40" * 3]:
                if size == 4:
                    data = data[-2:] + data[:-2]
                same(core.bd_decode_obd(pid, data, len(data), value), check_car.decode_pid(pid, data), (hex(pid), data))


if __name__ == "__main__":
    unittest.main()
