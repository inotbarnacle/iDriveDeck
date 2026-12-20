"""Verify app workers on a simulated HSFZ gateway."""
from contextlib import ExitStack
from pathlib import Path
import os
import signal
import socket
import struct
import subprocess
import tempfile
import threading
import time
import unittest

from test_transport import DCT_WARM_STATUS, exact, frame
from udp_test_socket import telemetry_socket

BUILD = Path(__file__).resolve().parents[1] / "build"
BM3_CLEAR = ("2c03f301", ["6c03f301"])


class DriveAppsTest(unittest.TestCase):
    def run_worker(self, worker, args, transactions, env=None, stream="stdout", targets=None,
                   reconnect=False, binary=False):
        errors = []
        with socket.socket() as listener:
            listener.bind(("127.0.0.1", 0))
            listener.listen()
            listener.settimeout(3)

            def gateway():
                try:
                    with ExitStack() as connections:
                        conn = connections.enter_context(listener.accept()[0])
                        conn.settimeout(3)
                        for index, (request, responses) in enumerate(transactions):
                            ecu = targets[index] if targets else "12"
                            if conn is None:
                                conn = connections.enter_context(listener.accept()[0])
                                conn.settimeout(3)
                            try:
                                header = exact(conn, 6)
                            except EOFError:
                                if not reconnect:
                                    raise
                                conn = connections.enter_context(listener.accept()[0])
                                conn.settimeout(3)
                                header = exact(conn, 6)
                            size, control = struct.unpack(">IH", header)
                            self.assertEqual(control, 1)
                            self.assertEqual(exact(conn, size), bytes.fromhex("f4"+ecu+request))
                            if responses is None:
                                conn.close()
                                conn = None
                                continue
                            for response in responses:
                                conn.sendall(frame(1, bytes.fromhex(ecu+"f4"+response)))
                        if conn is not None:
                            if transactions and not transactions[-1][1]:
                                conn.shutdown(socket.SHUT_WR)
                            self.assertEqual(conn.recv(1), b"", "Unexpected repeat or extra command")
                except Exception as error:
                    errors.append(error)

            thread = threading.Thread(target=gateway)
            thread.start()
            result = subprocess.run(
                [BUILD/worker, "--host", "127.0.0.1", *args, "--port", str(listener.getsockname()[1])],
                capture_output=True, text=not binary, check=True, timeout=6, env=env)
            thread.join(4)
            self.assertFalse(thread.is_alive())
            if errors:
                raise errors[0]
            return getattr(result, stream)

    def test_map_two_has_only_one_request_and_requires_matching_echo(self):
        result = self.run_worker("mhd-maps", ["--map", "2"],
                                 [("2f0101", ["7f2f78", "6f0100", "6f0101"])])
        self.assertEqual(result, "Accepted by DME: Map 2\n")

    def test_wrong_echo_does_not_confirm_and_refusal_is_reported(self):
        result = self.run_worker("mhd-maps", ["--map", "1"], [("2f0100", ["6f0101"])])
        self.assertIn("Map result unknown", result)
        result = self.run_worker("mhd-maps", ["--map", "1"], [("2f0100", ["7f2f31"])])
        self.assertIn("refused by DME (NRC 31)", result)

    def test_maps_three_and_four_use_their_own_slot_bytes(self):
        for slot, index in ((1, "00"), (3, "02"), (4, "03")):
            with self.subTest(slot=slot):
                result = self.run_worker("mhd-maps", ["--map", str(slot)],
                                         [("2f01"+index, ["6f01"+index])])
                self.assertEqual(result, f"Accepted by DME: Map {slot}\n")

    def test_read_fault_codes_can_trace_raw_response(self):
        response=[("1902af", ["5902ff0000022300000123"])]
        trace=self.run_worker("engine-codes", ["--codes","--trace"], response, stream="stderr")
        self.assertIn("DME 12 19 02 AF reply: 59 02 FF 00 00 02 23 00 00 01 23",trace)
        result=self.run_worker("engine-codes", ["--codes","--trace"], response)
        self.assertEqual(result,"Engine: 2 codes\n000002  status 23\n000001  status 23\n")

    def test_clear_fault_memory_rechecks_before_restoring_session(self):
        result=self.run_worker("engine-codes", ["--clear"], [
            ("14ffffff", ["7f147f"]), ("1003", ["5003003201f4"]),
            ("14ffffff", ["7f1478", "54"]),
            ("1902af", ["5902ff1234562f"]), ("1001", ["5001003201f4"]),
        ])
        self.assertEqual(result,"Clear accepted; 1 engine code remains\n123456  status 2F\n")

    def test_clear_fault_memory_rechecks_after_busy_without_duplicate_write(self):
        result=self.run_worker("engine-codes", ["--clear"], [
            ("14ffffff", ["7f1421"]), ("14ffffff", ["54"]),
            ("1902af", ["7f1921"]), ("1902af", ["5902ff"]),
        ])
        self.assertEqual(result,"Clear accepted; 0 engine codes remain\n")

    def test_clear_fault_memory_does_not_retry_an_unconfirmed_write(self):
        result=self.run_worker("engine-codes", ["--clear"], [("14ffffff", [])])
        self.assertEqual(result,"Clear unconfirmed. Read engine codes before retrying.\n")

    def test_warmdeck_reads_each_temperature_independently(self):
        with socket.socket(socket.AF_INET,socket.SOCK_DGRAM) as listener:
            listener.bind(("127.0.0.1",42862))
            listener.settimeout(2)
            self.run_worker("warmdeck-collector", ["--cycles","1"], [
                ("015c", ["415c7d"]), ("0105", ["7f0112"]), ("22da12", ["62da120058"]),
            ], targets=["12","12","18"])
            oil, coolant, trans, oil_c, _, trans_c=struct.unpack("=QQQddd", listener.recv(64))
            self.assertGreater(oil,0)
            self.assertEqual(coolant,0)
            self.assertGreaterEqual(trans,oil)
            self.assertEqual((oil_c,trans_c),(85.0,40.0))

    def test_fullscreen_warmdeck_uses_selected_dct_source_and_udp_port(self):
        with telemetry_socket() as listener:
            listener.settimeout(2)
            self.run_worker("warmdeck-collector",
                ["--cycles","1","--dct-temp","--udp-port",str(listener.getsockname()[1])],
                [("015c",["415c7d"]),("0105",["410573"]),("22de31",["62de31"+DCT_WARM_STATUS])],
                targets=["12","12","18"])
            _, _, trans, _, _, trans_c=struct.unpack("=QQQddd",listener.recv(64))
            self.assertGreater(trans,0)
            self.assertEqual(trans_c,73.0)

    def test_shift_worker_decodes_live_rpm_and_speed(self):
        with telemetry_socket() as listener:
            listener.settimeout(2)
            self.run_worker("shift-deck", ["--cycles", "1", "--udp-port", str(listener.getsockname()[1])],
                            [("010c", ["410c61a8"]), ("010d", ["410d64"])])
            sampled_ms, rpm, kph = struct.unpack("=Qii", listener.recv(64))
            self.assertGreater(sampled_ms, 0)
            self.assertEqual((rpm,kph), (6250,100))


    def test_shift_worker_shares_rpm_with_hud(self):
        with socket.socket(socket.AF_INET, socket.SOCK_DGRAM) as hud, \
                socket.socket(socket.AF_INET, socket.SOCK_DGRAM) as display:
            hud.bind(("127.0.0.1", 42970))
            hud.settimeout(2)
            display.bind(("127.0.0.1", 0))
            display.settimeout(2)
            self.run_worker("shift-deck", ["--cycles", "1", "--udp-port", str(display.getsockname()[1])],
                            [("010c", ["410c61a8"]), ("010d", ["410d64"])])
            data, peer = hud.recvfrom(64)
            self.assertEqual(len(data),40)
            magic, rpm_ms, boost_ms, source, flags, rpm, boost = struct.unpack("=QQQIIIi", data)
            self.assertEqual(magic,0x31504d534455484e)
            self.assertGreater(rpm_ms, 0)
            self.assertEqual(boost_ms,0)
            self.assertEqual(peer, ("127.0.0.1", 42972))
            self.assertEqual((source, flags, rpm, boost), (42972, 1, 6250, 0))
            sampled_ms, display_rpm, kph=struct.unpack("=Qii",display.recv(64))
            self.assertEqual((sampled_ms,display_rpm,kph),(rpm_ms,rpm,100))

    def test_dashboard_requests_most_from_hud_before_fallback(self):
        with socket.socket(socket.AF_INET, socket.SOCK_DGRAM) as hud, \
                socket.socket(socket.AF_INET, socket.SOCK_DGRAM) as display:
            hud.bind(("127.0.0.1", 42974))
            hud.settimeout(2)
            display.bind(("127.0.0.1", 0))
            display.settimeout(0.25)
            proc = self.start_most("shift-deck", display.getsockname()[1])
            try:
                self.assertEqual(hud.recv(8), b"\x01")
                with self.assertRaises(socket.timeout):
                    display.recv(64)
                hud.close()
                display.settimeout(6)
                self.assertEqual(struct.unpack("=Qii", display.recv(64))[1], 1726)
            finally:
                codes, errors = self.stop_all([proc])
            self.assertEqual(codes, [0], errors)

    def test_launch_worker_samples_speed_without_an_rpm_query(self):
        with telemetry_socket() as listener:
            listener.settimeout(2)
            self.run_worker("shift-deck",
                ["--speed-only", "--cycles", "1", "--udp-port", str(listener.getsockname()[1])],
                [("010d", ["410d61"])])
            sampled_ms, rpm, speed = struct.unpack("=Qii", listener.recv(64))
            self.assertGreater(sampled_ms, 0)
            self.assertEqual((rpm, speed), (-1, 97))

    def test_bm3_current_map_uses_direct_read_when_dynamic_did_is_unsupported(self):
        marker=bytearray(255)
        marker[:4]=b"BM3_"
        tag=b"~|~___#F4C9L8G05ABCDE\x00"
        marker[84:84+len(tag)]=tag
        result=self.run_worker("bootmod3",["--current-map","0"],[
            BM3_CLEAR,
            ("2c02f30124807ffe5000ff",["7f2c31"]),
            ("2314807ffe50ff",["63"+marker.hex()]),
            ("23145003800601",["6302"]),
        ])
        self.assertEqual(result,"Current map: 3\n")

    def test_bm3_reads_actual_map_after_write_acceptance_or_refusal(self):
        marker=b"BM3_R #011000".ljust(255,b"\x00")
        identify=[BM3_CLEAR,("2c02f30124807ffe5000ff",["6c02f301"]),("22f301",["62f301"+marker.hex()])]
        for write_reply, map_byte, expected in (
            ("7d", "01", "Map 2 verified by DME readback.\n"),
            ("7d", "00", "Map 2 change unconfirmed. Current map: 1.\n"),
            ("7f3d31", "00", "Map 2 change unconfirmed. Current map: 1.\n"),
        ):
            with self.subTest(write_reply=write_reply,map_byte=map_byte):
                result=self.run_worker("bootmod3",["--map","2"],identify+[
                    ("3d14d001d006020101",[write_reply]),("2314d001d00601",["63"+map_byte])
                ])
                self.assertEqual(result,expected)

    def test_bm3_security_refusal_stops_identification(self):
        result=self.run_worker("bootmod3",["--current-map","0"],[
            BM3_CLEAR,
            ("2c02f30124807ffe5000ff",["7f2c33"]),
        ])
        self.assertIn("identification refused (NRC 33)",result)

    def test_bm3_s58_binary_marker_and_invalid_slot(self):
        marker=bytearray(255)
        marker[:4]=b"BM3_"
        tag=b"#F4C9L8R02GGGJM_G87_RWD_USA_\x00"
        marker[101:101+len(tag)]=tag
        result=self.run_worker("bootmod3",["--current-map","0"],[
            BM3_CLEAR,
            ("2c02f30124807ffe5000ff",["6c02f301"]),
            ("22f301",["62f301"+marker.hex()]),
            ("23146003800601",["6304"]),
        ])
        self.assertEqual(result,"Current map unavailable.\n")

    def test_bm3_clears_accumulated_marker_before_trying_the_next_location(self):
        marker=b"BM3_R #011000".ljust(255,b"\x00")
        result=self.run_worker("bootmod3",["--current-map","0"],[
            BM3_CLEAR, ("2c02f30124807ffe5000ff",["6c02f301"]),
            ("22f301",["62f301"+b"BM3_R #UNKNOWN".ljust(255,b"\x00").hex()]),
            BM3_CLEAR, ("2c02f301240977fe4c00ff",["6c02f301"]),
            ("22f301",["62f301"+marker.hex()]),
            ("2314d001d00601",["6301"]),
        ])
        self.assertEqual(result,"Current map: 2\n")

    def test_bm3_fixed_commands_skip_marker_discovery(self):
        for mode,value,request,reply in (
            ("--sound","1","2e5ffd00","6e5ffd"),
            ("--flap","2","2f60fd032328","6f60fd03"),
        ):
            result=self.run_worker("bootmod3",[mode,value],[(request,[reply])])
            self.assertIn("accepted by DME",result)

    def test_s55_flap_uses_worker_specific_retry_after_explicit_rejection(self):
        for worker, value, short, retry, refusals in (
            ("bootmod3", "1", "2f60fd0314fe", "2f60fd03147afaff", ("13", "31")),
            ("bootmod3", "2", "2f60fd032328", "2f60fd03eb85faff", ("13", "31")),
            ("exhaust-flap", "1", "2f60fd0314fe", "2f60fd0319990aff", ("13",)),
            ("exhaust-flap", "2", "2f60fd032328", "2f60fd03e6660aff", ("13",)),
        ):
            for nrc in refusals:
                with self.subTest(worker=worker, value=value, nrc=nrc):
                    result = self.run_worker(worker, ["--flap", value], [
                        (short, ["7f2f" + nrc]), (retry, ["6f60fd03"]),
                    ])
                    self.assertRegex(result, r"accepted by DME|Confirmed:")

    def test_flap_rejection_for_conditions_or_missing_reply_is_never_retried(self):
        for worker in ("bootmod3", "exhaust-flap"):
            for replies in (["7f2f22"], []):
                with self.subTest(worker=worker, replies=replies):
                    self.run_worker(worker, ["--flap", "1"], [("2f60fd0314fe", replies)])

    def test_beamer_stops_above_limit_without_requesting_gear(self):
        result = self.run_worker("beamer", ["0"], [
            ("22f150", ["62f15010203040"]), ("22d542", ["62d54201"]),
            ("010d", ["410d08"]), ("1003", ["5003"]),
            ("010d", ["410d08"]), ("2ed54200080010", ["6ed542"]),
            ("010d", ["410d09"]), ("1001", ["5001"]),
        ], targets=["40", "40", "12", "40", "12", "40", "12", "40"])
        self.assertEqual(result, "S\x01\x00M")

    def test_beamer_without_vehicle_speed_does_not_start_lighting(self):
        result = self.run_worker("beamer", ["0"], [
            ("22f150", ["62f1500f16b0"]), ("22d542", ["62d54201"]),
            ("010d", ["7f0131"]),
        ], targets=["40", "40", "12"])
        self.assertEqual(result, "V")

    def test_road_jet_reads_pedal_and_steering_without_speed_or_gear(self):
        with socket.socket(socket.AF_INET, socket.SOCK_DGRAM) as receiver:
            receiver.bind(("127.0.0.1", 56311))
            receiver.settimeout(1)
            self.run_worker("road-jet", ["--cycles", "4"], [
                ("22480b", ["62480b1000"]), ("22db57", ["62db5700000000000003"]),
                ("22480b", ["7f2231"]), ("225814", ["7f2231"]), ("015a", ["7f0112"]),
                ("22480b", ["7f2231"]), ("225814", ["7f2231"]), ("015a", ["415a00"]),
                ("22db57", ["7f2231"]),
                ("015a", ["415aff"]), ("22db57", ["7f2231"]),
            ], targets=["12", "30", "12", "12", "12", "12", "12", "12", "30", "12", "30"])
            frames = [struct.unpack("=Qiii4x", receiver.recv(32)) for _ in range(4)]
            self.assertEqual([packet[1:] for packet in frames], [(1, 500, 0), (0, 0, 0), (2, 0, 0), (2, 1000, 0)])

    def test_bm3_burble_preset_uses_automatically_identified_rom(self):
        marker=b"BM3_R #011000".ljust(255,b"\x00")
        timing="f0"*24
        result=self.run_worker("bootmod3",["--burbles","2"],[
            BM3_CLEAR,
            ("2c02f30124807ffe5000ff",["7f2c7e"]),
            ("2314807ffe50ff",["63"+marker.hex()]),
            ("3d14d001d11618"+timing,["7d"]),
            ("3d14d001d0990101",["7d"]),
            ("2314d001d11618",["63"+timing]),
            ("2314d001d09901",["6301"]),
        ])
        self.assertEqual(result,"Burble preset 8 verified by DME readback.\n")

    def test_mgflasher_requires_supported_profile_and_gen2_radiator(self):
        with tempfile.TemporaryDirectory() as directory:
            profile=Path(directory)/"mg.txt"
            base=[BUILD/"mgflasher","--host","127.0.0.1","--profile",str(profile)]
            for contents in ("MGF2 2 LE\n","MGF73 GEN1\nextra\n"):
                profile.write_text(contents)
                result=subprocess.run([*base,"--map","2"],capture_output=True,text=True,check=True)
                self.assertIn("Select the DME generation",result.stdout)
            profile.write_text("MGF73 GEN1\n")
            result=subprocess.run([*base,"--radiator","2"],capture_output=True,text=True,check=True)
            self.assertIn("Gen 2 only",result.stdout)

    def test_mgflasher_retries_busy_and_verifies_gen2_antilag(self):
        with tempfile.TemporaryDirectory() as directory:
            profile=Path(directory)/"mg.txt"
            profile.write_text("MGF73 GEN2\n")
            args=["--profile",str(profile),"--antilag","30"]
            result=self.run_worker("mgflasher",args,[
                ("231460107f1a02",["63b80b"]),
                ("2e69481ecf",["7f2e21"]),
                ("2e69481ecf",["7f2e69"]),
                ("231460107f1402",["634869"]),
                ("231460107f1a02",["637017"]),
            ])
            self.assertEqual(result,"Verified: Antilag RPM: 3000 RPM\n")

    def test_mgflasher_gen1_ethanol_readback_and_mismatch(self):
        with tempfile.TemporaryDirectory() as directory:
            profile=Path(directory)/"mg.txt"
            profile.write_text("MGF73 GEN1\n")
            args=["--profile",str(profile),"--ethanol-value","60"]
            current="23145180f5fc02"
            prefix=[(current,["631388"]),("2e694c3cf1",["7f2e69"])]
            self.assertEqual(self.run_worker("mgflasher",args,prefix+[
                ("23145180f5d402",["63694c"]),(current,["632ee0"]),
            ]),"Verified: Ethanol override value: 60.00%\n")
            self.assertIn("checksum",self.run_worker("mgflasher",args,prefix+[
                ("23145180f5d402",["639696"]),
            ]))
            self.assertIn("did not verify",self.run_worker("mgflasher",args,prefix+[
                ("23145180f5d402",["63694c"]),(current,["631388"]),
            ]))
            self.assertIn("No command sent",self.run_worker("mgflasher",args,[
                (current,["7f2331"]),
            ]))

    def test_hybriddeck_sme_obd_and_battery_health_values(self):
        for health, expected_health in (
            ([("226335",["6263355501005e"])],94),
            ([("226335",["7f2231"]),("22dd7b",["62dd7b61"])],97),
            ([("226335",["626335550100ff"]),("22dd7b",["62dd7bff"])],None),
        ):
            with self.subTest(health=health), socket.socket(socket.AF_INET,socket.SOCK_DGRAM) as listener:
                listener.bind(("127.0.0.1",42865))
                listener.settimeout(2)
                self.run_worker("hybriddeck-collector",["--cycles","7"],[
                    ("22ddbc",["62ddbc0280"]),
                    ("22ddb4",["7f2231"]), ("22dd68",["62dd688f20"]),
                    ("22dd69",["62dd69fffff63c"]),
                    ("22dd6c",["62dd6c09c4"]),
                    ("0105",["41057a"]), ("0142",["414236b0"]),
                ]+health,targets=["07","07","07","07","07","12","12"]+["07"]*len(health),
                    reconnect=True)
                for _ in range(7):
                    data=listener.recv(128)
                samples=struct.unpack("=7Q7d",data)
                self.assertTrue(all(samples[:6]))
                for actual, expected in zip(samples[7:13],(64,366.4,-25,25,82,14)):
                    self.assertAlmostEqual(actual,expected)
                if expected_health is None:
                    self.assertEqual(samples[6],0)
                else:
                    self.assertGreater(samples[6],0)
                    self.assertEqual(samples[13],expected_health)

    def test_xdrive_status_identifies_unknown_modules_read_only(self):
        result=self.run_worker("xdrive-control",["--status","0"],[
            ("22f150",["62f1500f2500"]), ("22f150",["62f1500f2180"]),
            ("22f150",["62f1500f2520"])],targets=["29","19","39"])
        self.assertEqual(result,"Unsupported DSC 0F2500. Transfer case 0F2180. VIP 0F2520.\n")

    def test_xdrive_status_returns_mode_without_dsc_control_probe(self):
        result = self.run_worker("xdrive-control", ["--status", "0", "--rhmi"], [
            ("22f150", ["62f1500f1860"]), ("22f150", ["62f1500f1480"]),
            ("224002", ["62400209c4200f"])], targets=["29", "19", "19"], binary=True)
        magic, mode, controller, message = struct.unpack("=II72s4096s", result)
        self.assertEqual((magic, mode), (0x58445232, 2))
        self.assertEqual(controller.rstrip(b"\0"), b"DSC_25 0F1860 / LMV 0F1480")
        self.assertEqual(message.rstrip(b"\0"), b"Transfer case reports AWD.")

    def test_g11_reports_measured_transfer_case_modes_without_enabling_control(self):
        identified = ("22f150", ["62f1500f2100"])
        for reply, message in (
            ("62db320010000200000020", "Read-only profile. Transfer case reports AWD."),
            ("62db32fffe0002000000e8", "Read-only profile. Transfer case reports RWD."),
            ("62db32fff7000200000060", "Transfer case in fallback. Check mode with the engine running."),
        ):
            result = self.run_worker("xdrive-control", ["--status", "0"],
                [identified, ("22f150", ["62f1500f2180"]), ("22db32", [reply])],
                targets=["29", "19", "19"])
            self.assertEqual(result, message + "\n")
        result = self.run_worker("xdrive-control", ["--drive-mode", "0"], [identified], targets=["29"])
        self.assertEqual(result, "Mode changes are unavailable for this DSC.\n")

    def test_dsc10_reports_lmv1480_status(self):
        identified = ("22f150", ["62f1500f1bd0"])
        for qualifier, mode in (("20", "AWD"), ("28", "RWD")):
            result = self.run_worker("xdrive-control", ["--status", "0"],
                [identified, ("22f150", ["62f1500f1480"]),
                 ("224002", ["62400209c4" + qualifier + "0f"])],
                targets=["29", "19", "19"])
            self.assertEqual(result, "Read-only profile. Transfer case reports " + mode + ".\n")
        result = self.run_worker("xdrive-control", ["--status", "0"],
            [identified, ("22f150", ["62f1500f2180"])], targets=["29", "19"])
        self.assertIn("Transfer case 0F2180 detected", result)
        result = self.run_worker("xdrive-control", ["--drive-mode", "0"], [identified], targets=["29"])
        self.assertEqual(result, "Mode changes are unavailable for this DSC.\n")

    def test_xdrive_request_for_current_mode_stops_before_park_reads_or_write(self):
        result = self.run_worker("xdrive-control", ["--drive-mode", "0"], [
            ("22f150", ["62f1500f1860"]), ("22dbe1", ["62dbe100"]),
            ("22f150", ["62f1500f1480"]), ("224002", ["62400209c4280f"])],
            targets=["29", "29", "19", "19"])
        self.assertEqual(result, "Transfer case already reports RWD.\n")

    def test_xdrive_report_distinguishes_missing_inputs_from_current_mode(self):
        current = [("22f150", ["62f1500f1860"]), ("22dbe1", ["62dbe101"]),
                   ("22f150", ["62f1500f1480"]), ("224002", ["62400209c4200f"]),
                   ("22f190", ["62f190" + b"TEST0000000000001".hex()]),
                   ("22f150", ["62f1500f14b8"])]
        park = ("22da27", ["62da27000100000000"])
        rpm = ("010c", ["410c0ae6"])
        for checks, detail in (
            ([("22da27", ["7f2231"])], b"Could not read the gear selector."),
            ([park, ("010c", ["7f0112"])], b"Could not read engine RPM."),
            ([park, rpm, ("010d", ["7f0112"])], b"Could not read vehicle speed."),
        ):
            with self.subTest(message=detail):
                result = self.run_worker("xdrive-control", ["--drive-mode", "0", "--rhmi"],
                    current + checks, targets=["29", "29", "19", "19", "12", "18"] + ["18", "12", "12"][:len(checks)],
                    binary=True, env=dict(os.environ, NBTEVO_OWN_VIN="TEST0000000000001"))
                _, mode, _, message = struct.unpack("=II72s4096s", result)
                self.assertEqual(mode, 2)
                self.assertEqual(message.rstrip(b"\0"), detail)

    def test_xdrive_reads_back_after_lost_acknowledgement_without_resending(self):
        result = self.run_worker("xdrive-control", ["--drive-mode", "0"], [
            ("22f150", ["62f1500f1860"]), ("22dbe1", ["62dbe101"]),
            ("22f150", ["62f1500f1480"]), ("224002", ["62400209c4200f"]),
            ("22f190", ["62f190" + b"TEST0000000000001".hex()]),
            ("22f150", ["62f1500f14b8"]), ("22da27", ["62da27000100000000"]),
            ("010c", ["410c0ae6"]), ("010d", ["410d00"]),
            ("2edbe100", None), ("224002", ["62400209c4280f"])],
            targets=["29", "29", "19", "19", "12", "18", "18", "12", "12", "29", "19"], env=dict(os.environ, NBTEVO_OWN_VIN="TEST0000000000001"))
        self.assertEqual(result, "Transfer case confirms RWD.\n")

    def test_dsc25_switch_requires_park_and_verified_lmv(self):
        ident = [("22f150", ["62f1500f1860"]), ("22dbe1", ["62dbe101"])]
        result = self.run_worker("xdrive-control", ["--drive-mode", "0"],
            ident + [("22f150", ["62f1500f1400"])], targets=["29", "29", "19"])
        self.assertIn("requires a verified LMV", result)

        current = ident + [("22f150", ["62f1500f1480"]), ("224002", ["62400209c4200f"]),
                           ("22f190", ["62f190" + b"TEST0000000000001".hex()])]
        targets = ["29", "29", "19", "19", "12", "18", "18"]
        # Any EGS other than 0F14B8 keeps the DA2E check. 0F14B0 is a placeholder, not a measured index;
        # a refused identification takes the same path.
        for egs in ("62f1500f14b0", "7f2231"):
            # Measured on a DSC_25 car: DA2E byte 2 is 01 in Park with the engine running, 0a in R/N/D,
            # and 06 only in Park with the engine off. 02 is this EGS 0F14B8 car's P, N and D reply.
            for gear in ("0005", "000a", "0006", "0002"):
                result = self.run_worker("xdrive-control", ["--drive-mode", "0"],
                    current + [("22f150", [egs]), ("22da2e", ["62da2e" + gear])], targets=targets, env=dict(os.environ, NBTEVO_OWN_VIN="TEST0000000000001"))
                self.assertIn("confirmed Park", result)

            result = self.run_worker("xdrive-control", ["--drive-mode", "0"],
                current + [("22f150", [egs]), ("22da2e", ["62da2e0001"]), ("010c", ["410c0c80"]),
                           ("010d", ["410d00"]), ("2edbe100", ["6edbe1"]), ("224002", ["62400209c4280f"])],
                targets=targets + ["12", "12", "29", "19"], env=dict(os.environ, NBTEVO_OWN_VIN="TEST0000000000001"))
            self.assertEqual(result, "Transfer case confirms RWD.\n")

    def test_dsc25_egs_0f14b8_confirms_park_from_the_selector_position(self):
        # Measured on an F30 LCI 330i xDrive (EGS 0F14B8, DSC 0F1860, LMV 0F1480), engine running:
        # DA2E is 00 02 in P, N and D and 00 0a in R, so it cannot confirm Park. DA27 byte 2 is
        # 01 in P, 02 in R, 03 in N and 04 in D; the other four bytes stayed 00.
        current = [("22f150", ["62f1500f1860"]), ("22dbe1", ["62dbe101"]), ("22f150", ["62f1500f1480"]),
                   ("224002", ["62400209c4200f"]),
                   ("22f190", ["62f190" + b"TEST0000000000001".hex()]),
                   ("22f150", ["62f1500f14b8"])]
        targets = ["29", "29", "19", "19", "12", "18", "18"]
        # R, N, D, then values and lengths the car never sent, then a refusal. DA2E is not asked.
        for selector in ("62da27000200000000", "62da27000300000000", "62da27000400000000",
                         "62da27000000000000", "62da27010100000000", "62da270001", "62da2700010000000000",
                         "7f2231"):
            result = self.run_worker("xdrive-control", ["--drive-mode", "0"],
                current + [("22da27", [selector])], targets=targets, env=dict(os.environ, NBTEVO_OWN_VIN="TEST0000000000001"))
            self.assertEqual(result, "Needs engine running, stationary, and confirmed Park.\n")

        park = current + [("22da27", ["62da27000100000000"])]
        # Park alone is not enough: the engine has to run and the car has to stand still.
        for checks in ([("010c", ["410c0000"])], [("010c", ["410c0ae6"]), ("010d", ["410d03"])]):
            result = self.run_worker("xdrive-control", ["--drive-mode", "0"],
                park + checks, targets=targets + ["12"] * len(checks), env=dict(os.environ, NBTEVO_OWN_VIN="TEST0000000000001"))
            self.assertEqual(result, "Needs engine running, stationary, and confirmed Park.\n")

        result = self.run_worker("xdrive-control", ["--drive-mode", "0"],
            park + [("010c", ["410c0ae6"]), ("010d", ["410d00"]),
                    ("2edbe100", ["6edbe1"]), ("224002", ["62400209c4280f"])],
            targets=targets + ["12", "12", "29", "19"], env=dict(os.environ, NBTEVO_OWN_VIN="TEST0000000000001"))
        self.assertEqual(result, "Transfer case confirms RWD.\n")

    def test_shift_worker_waits_for_a_busy_gateway(self):
        with socket.socket() as gateway, socket.socket(socket.AF_INET, socket.SOCK_DGRAM) as lock:
            gateway.bind(("127.0.0.1", 0))
            gateway.listen()
            gateway.settimeout(0.2)
            lock.bind(("127.0.0.1", 42861))
            with subprocess.Popen(
                [BUILD/"shift-deck", "--host", "127.0.0.1",
                 "--port", str(gateway.getsockname()[1]), "--cycles", "60"],
                stdout=subprocess.DEVNULL, stderr=subprocess.DEVNULL,
            ) as worker:
                try:
                    with self.assertRaises(socket.timeout):
                        gateway.accept()
                    self.assertIsNone(worker.poll())
                    lock.close()
                    gateway.settimeout(2)
                    conn, _ = gateway.accept()
                    with conn:
                        conn.settimeout(2)
                        length, ctrl = struct.unpack(">IH", exact(conn, 6))
                        self.assertEqual(ctrl, 1)
                        self.assertEqual(exact(conn, length), bytes.fromhex("f412010c"))
                finally:
                    if worker.poll() is None:
                        worker.terminate()

    @staticmethod
    def closed_port():
        with socket.socket() as s:
            s.bind(("127.0.0.1", 0))
            return s.getsockname()[1]

    @staticmethod
    def most_env():
        return dict(os.environ, ID6_FAKE_MOST="up")

    def test_generic_gauges_can_use_most_with_aad_installed(self):
        env = dict(self.most_env(), ID6_FAKE_AAD_INSTALLED="1")
        for name, extra in (("boost-deck", ["--session"]), ("shift-deck", []),
                            ("shift-deck", ["--speed-only"])):
            with self.subTest(worker=name, extra=extra), telemetry_socket() as udp:
                udp.settimeout(2)
                result = subprocess.run(
                    [BUILD/name, *extra, "--transport", "auto", "--cycles", "1",
                     "--udp-port", str(udp.getsockname()[1])],
                    env=env, capture_output=True, text=True, timeout=10)
                self.assertEqual(result.returncode, 0, result.stderr)
                self.assertIn("transport: MOST", result.stderr)
                self.assertTrue(udp.recv(4096))

    def test_shiftdeck_most_fallback(self):
        with telemetry_socket() as udp:
            udp.settimeout(5)
            r = subprocess.run(
                [BUILD/"shift-deck", "--host", "127.0.0.1", "--port", str(self.closed_port()),
                 "--udp-port", str(udp.getsockname()[1]), "--cycles", "120"],
                capture_output=True, text=True, timeout=20, env=self.most_env())
            _, rpm, kph = struct.unpack("=Qii", udp.recv(64))
        self.assertEqual(r.returncode, 0, r.stderr)
        self.assertEqual((rpm, kph), ((0x1A*256+0xF8)//4, 60))
        self.assertIn("transport: MOST", r.stderr)

    def test_shiftdeck_hsfz_never_binds(self):
        with telemetry_socket() as listener:
            listener.settimeout(2)
            err = self.run_worker("shift-deck", ["--cycles", "1", "--udp-port", str(listener.getsockname()[1])],
                                  [("010c", ["410c61a8"]), ("010d", ["410d64"])], env=self.most_env(), stream="stderr")
        self.assertNotIn("FAKE-MOST bind", err)

    def test_mhd_hsfz_never_binds(self):
        err = self.run_worker("mhd-maps", ["--map", "2"], [("2f0101", ["6f0101"])],
                              env=self.most_env(), stream="stderr")
        self.assertNotIn("FAKE-MOST bind", err)

    def start_most(self, worker, udp_port, extra=(), env=None):
        return subprocess.Popen([BUILD/worker, *extra, "--transport", "most", "--udp-port", str(udp_port)],
                                stdout=subprocess.DEVNULL, stderr=subprocess.PIPE, text=True,
                                env=env or self.most_env())

    @staticmethod
    def stop_all(procs):
        for p in procs:
            if p.poll() is None:
                p.send_signal(signal.SIGTERM)
        codes = []
        for p in procs:
            try:
                codes.append(p.wait(5))
            except subprocess.TimeoutExpired:
                p.kill()
                codes.append("hung")
        return codes, [p.communicate()[1] for p in procs]

    def shift_frames(self, udp, seconds):
        count, end = 0, time.monotonic()+seconds
        while time.monotonic() < end:
            try:
                udp.recv(64)
                count += 1
            except socket.timeout:
                pass
        return count

    def test_shiftdeck_keeps_a_fair_share_of_a_slow_tunnel(self):
        env = dict(self.most_env(), ID6_FAKE_MOST_DELAY_MS="80")
        with telemetry_socket() as us, \
                telemetry_socket() as ub:
            for u in (us, ub):
                u.settimeout(0.2)
            shift = self.start_most("shift-deck", us.getsockname()[1], env=env)
            procs = [shift]
            try:
                self.shift_frames(us, 1)
                alone = self.shift_frames(us, 5)
                procs.append(self.start_most("boost-deck", ub.getsockname()[1], ["--session"], env=env))
                self.shift_frames(us, 1)
                shared = self.shift_frames(us, 5)
                self.assertIsNone(procs[1].poll())
            finally:
                codes, errs = self.stop_all(procs)
        self.assertEqual(codes, [0]*len(procs), errs)
        self.assertGreater(alone, 15)
        self.assertGreaterEqual(shared, 0.4*alone, (alone, shared))

    def test_shiftdeck_sigterm_on_most(self):
        with telemetry_socket() as udp:
            udp.settimeout(3)
            proc = self.start_most("shift-deck", udp.getsockname()[1])
            try:
                udp.recv(64)
                start = time.monotonic()
                proc.send_signal(signal.SIGTERM)
                self.assertEqual(proc.wait(5), 0)
                self.assertLess(time.monotonic()-start, 3)
            finally:
                if proc.poll() is None:
                    proc.kill()
                err = proc.communicate()[1]
        self.assertIn("FAKE-MOST exit unregister_target=1 unregister_client=1 free=1", err)

    def test_shiftdeck_and_boostdeck_share_most(self):
        busy = []
        stop = threading.Event()

        def probe():
            while not stop.is_set():
                with socket.socket(socket.AF_INET, socket.SOCK_DGRAM) as s:
                    try:
                        s.bind(("127.0.0.1", 42861))
                    except OSError:
                        busy.append(1)
                time.sleep(0.001)

        with telemetry_socket() as us, \
                telemetry_socket() as ub:
            for u in (us, ub):
                u.settimeout(0.5)
            shift = self.start_most("shift-deck", us.getsockname()[1])
            boost = self.start_most("boost-deck", ub.getsockname()[1], ["--session"])
            prober = threading.Thread(target=probe)
            prober.start()
            shift_ok = boost_ok = 0
            try:
                end = time.monotonic()+5
                while time.monotonic() < end:
                    for u, name in ((us, "s"), (ub, "b")):
                        try:
                            data = u.recv(2048)
                        except socket.timeout:
                            continue
                        if name == "s":
                            shift_ok += struct.unpack("=Qii", data[:16])[1] == 1726
                        else:
                            boost_ok += int(data.decode().split()[3]) != 0
                    self.assertIsNone(shift.poll())
                    self.assertIsNone(boost.poll())
            finally:
                stop.set()
                prober.join()
                for p in (shift, boost):
                    if p.poll() is None:
                        p.send_signal(signal.SIGTERM)
                codes = []
                for p in (shift, boost):
                    try:
                        codes.append(p.wait(3))
                    except subprocess.TimeoutExpired:
                        p.kill()
                        codes.append("hung")
                errs = [p.communicate()[1] for p in (shift, boost)]
            self.assertEqual(codes, [0, 0], errs)
            self.assertGreater(shift_ok, 3)
            self.assertGreater(boost_ok, 3)
            self.assertTrue(busy, "the lease was never seen held")
            for err in errs:
                self.assertNotIn("deadlock", err.lower())


if __name__ == "__main__":
    unittest.main()
