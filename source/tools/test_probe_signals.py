import argparse
import socket
import struct
import threading
import unittest
from unittest.mock import patch

import io
import json
from contextlib import redirect_stdout

import probe_signals
from probe_signals import decode, exchange, load_tables, main, read_request, sgbd_lookup


def frame(control, data):
    return struct.pack(">IH", len(data), control) + data


class ProbeTest(unittest.TestCase):
    def test_reply_filters_and_heartbeat(self):
        client, gateway = socket.socketpair()
        with client, gateway:
            gateway.settimeout(2)
            def respond():
                self.assertEqual(gateway.recv(11), frame(1, bytes.fromhex("f412224300")))
                gateway.sendall(frame(0x12, b""))
                self.assertEqual(gateway.recv(8), frame(0x13, bytes.fromhex("00f4")))
                for value in ("18f46243000000", "12f47f2278", "12f46243000bf8"):
                    gateway.sendall(frame(1, bytes.fromhex(value)))
            thread = threading.Thread(target=respond)
            thread.start()
            result = exchange(client, 0x12, read_request("224300"))
            thread.join(3)
            self.assertFalse(thread.is_alive())
            self.assertEqual(result, {"reply": "62 43 00 0b f8", "data": "0b f8"})

    def test_refuses_actuation_and_decodes_negative_reply(self):
        for text in ("2f0100", "2e430001", "14ffffff", "2243", "01050c", "210b"):
            with self.assertRaises(argparse.ArgumentTypeError):
                read_request(text)
        client, gateway = socket.socketpair()
        with client, gateway:
            gateway.sendall(frame(1, bytes.fromhex("12f47f2231")))
            self.assertEqual(exchange(client, 0x12, read_request("22586f"))["nrc"], "31")

    def test_legacy_fluid_temperature_is_egs_only(self):
        client, gateway = socket.socketpair()
        with client, gateway:
            gateway.settimeout(2)
            gateway.sendall(frame(1, bytes.fromhex("18f4610a53")))
            self.assertEqual(exchange(client, 0x18, read_request("210A")), {"reply": "61 0a 53", "data": "53"})
            self.assertEqual(gateway.recv(10), frame(1, bytes.fromhex("f418210a")))
        with patch("sys.argv", ["probe_signals.py", "--local", "169.254.1.2",
                               "--gateway", "169.254.1.3", "--ecu", "12", "210a"]), \
             patch("probe_signals.socket.create_connection") as connect, \
             patch("sys.stderr"):
            with self.assertRaises(SystemExit) as error:
                main()
            self.assertEqual(error.exception.code, 2)
            connect.assert_not_called()


class LookupTest(unittest.TestCase):
    def test_sgbd_lookup(self):
        self.assertEqual(sgbd_lookup("12", "0f 10 90"), "MSD85L6")
        self.assertEqual(sgbd_lookup("12", "00 00 00 0f 10 90"), "MSD85L6")
        self.assertIsNone(sgbd_lookup("12", "ff ff ff"))


class VerifyTest(unittest.TestCase):
    def run_verify(self, replies):
        """Run --verify with canned replies {(ecu, request hex): data hex or 'nrc31'}; returns the JSON lines."""
        def fake_read(args, ecu, request):
            key = (ecu, request.hex())
            value = replies.get(key)
            result = {"ecu": ecu, "request": request.hex(" ")}
            if value is None:
                result["error"] = "no matching ECU response"
            elif value == "nrc31":
                result.update(reply="7f 22 31", nrc="31")
            else:
                prefix = bytes((request[0] + 0x40,)) + request[1:]
                result.update(reply=(prefix + bytes.fromhex(value)).hex(" "), data=value)
            return result
        out = io.StringIO()
        with patch("probe_signals.read", fake_read), redirect_stdout(out):
            probe_signals.verify(argparse.Namespace(local="169.254.1.2", gateway="169.254.1.3"))
        return [json.loads(line) for line in out.getvalue().splitlines()]

    def test_tables_parse(self):
        dme, egs = load_tables()
        self.assertGreater(len(dme), 25)
        self.assertEqual(dme["s55"][7]["did"], 0x4300)
        self.assertEqual(len(dme["s55"]), 9)
        self.assertEqual(egs["gszfbce"]["did"], 0x6000)
        self.assertNotIn("gkeb23tu", egs)  # DA12 is car-verified on the 8HP EGSs

    def test_decode_matches_the_worker(self):
        spec = load_tables()[0]["s55"][7]
        self.assertEqual(decode(spec, b"\xae"), 82.5)        # F82 M4 coolant, OBD said 82
        self.assertIsNone(decode(spec, b"\xff"))             # all ones: unavailable
        self.assertIsNone(decode(spec, b"\x00\xae"))         # wrong width

    def test_known_sgbd_runs_its_own_dids_with_an_obd_cross_check(self):
        lines = self.run_verify({("12", "22f150"): "0f1ea0", ("12", "224300"): "ae", ("12", "0105"): "7a",
                                 ("12", "22580f"): "6a", ("12", "22586f"): "0419", ("12", "225889"): "104e",
                                 ("18", "22f150"): "0f14b8", ("18", "22da12"): "0054"})
        self.assertEqual(next(l for l in lines if l["step"] == "dme")["status"], "known")
        coolant = next(l for l in lines if l.get("signal") == "coolant")
        self.assertEqual((coolant["value"], coolant["obd_value"]), (82.5, 82))
        self.assertTrue(any(l.get("signal") == "ambient" and "no verified DID" in l["status"] for l in lines))
        self.assertFalse(any(l["step"] == "dme-candidate" for l in lines))
        self.assertEqual(next(l for l in lines if l["step"] == "egs")["status"], "no-row")  # 8HP EGS keeps DA12
        da12 = next(l for l in lines if l.get("read", "").startswith("DA12"))
        self.assertEqual(da12["value_degC"], 36)
        self.assertEqual(next(l for l in lines if l["step"] == "dme-gearbox-candidate")["value_degC"], None)  # not answered here

    def test_unknown_sgbd_is_reported_and_candidates_are_tried(self):
        lines = self.run_verify({("12", "22f150"): "ffffff", ("12", "224300"): "ae", ("12", "224c5d"): "ea60",
                                 ("18", "22f150"): "ffffff", ("18", "22de31"): "00" * 20 + "0049" + "00" * 16})
        dme = next(l for l in lines if l["step"] == "dme")
        self.assertEqual(dme["status"], "unknown")
        self.assertIsNone(dme["sgbd"])
        default = next(l for l in lines if l["step"] == "dme-did" and l["did"] == "4300")
        self.assertIsNone(default["value"])                   # the dme8ff_r default is 2 bytes: a 1-byte reply does not decode
        self.assertEqual(default["as_known"]["s55/coolant"], 82.5)   # ...but the S55 formula does, as a hint
        self.assertTrue(any(l["step"] == "dme-candidate" and l["did"] == "4C5D" for l in lines))
        self.assertEqual(next(l for l in lines if l["step"] == "egs")["status"], "unknown")
        dct = next(l for l in lines if l.get("read", "").startswith("DE31"))
        self.assertEqual(dct["value_degC"], 73)               # the F82 M4's warm capture
        self.assertEqual(lines[-1]["step"], "done")

    def test_transfer_case_and_dsc_are_identified_and_read(self):
        lines = self.run_verify({("12", "22f150"): "0f1ea0", ("12", "224650"): "a2", ("18", "22f150"): "0f14b8", ("18", "22da2e"): "0006",
                                 ("19", "22f150"): "0f1480", ("19", "224002"): "000020", ("29", "22f150"): "0f1860",
                                 ("29", "22dbe1"): "0102"})
        self.assertEqual(next(l for l in lines if l["step"] == "egs-park")["meaning"], "Park, engine off")
        self.assertEqual(next(l for l in lines if l["step"] == "dme-gearbox-candidate")["value_degC"], 73.5)  # F82 M4, DCT said 73
        lmv = next(l for l in lines if l["step"] == "lmv")
        self.assertEqual((lmv["status"], lmv["sgbd"]), ("known", "LMV_01"))
        self.assertEqual(next(l for l in lines if l["step"] == "ecu19-read" and l["read"].startswith("4002"))["meaning"],
                         "AWD (DSC target applied)")
        dsc = next(l for l in lines if l["step"] == "dsc")
        self.assertEqual((dsc["status"], dsc["sgbd"], dsc["verified_write"]), ("known", "DSC_25", True))
        self.assertEqual(lines[-1]["dsc_sgbd"], "DSC_25")

    def test_unknown_dsc_is_reported(self):
        lines = self.run_verify({("29", "22f150"): "ffffff"})
        self.assertEqual(next(l for l in lines if l["step"] == "dsc")["status"], "unknown")

    def test_modes_are_exclusive_and_sweep_needs_a_range(self):
        for extra in (["--verify", "--identify"], ["--verify", "224300"], ["--sweep", "4000", "4010", "--verify"]):
            with patch("sys.argv", ["probe_signals.py", "--local", "169.254.1.2", "--gateway", "169.254.1.3", *extra]), \
                 patch("sys.stderr"), self.assertRaises(SystemExit) as error:
                main()
            self.assertEqual(error.exception.code, 2)


if __name__ == "__main__":
    unittest.main()
