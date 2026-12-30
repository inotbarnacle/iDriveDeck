"""BoostDeck and WarmDeck on a MINI F56: its three-cylinder engine, both automatics and the manual gearbox.

The real workers against a simulated car. This proves what they ask and show, not that an F56 answers this way."""
import os
from pathlib import Path
import socket
import struct
import subprocess
import sys
import time
import unittest

from udp_test_socket import telemetry_socket

sys.path.append(str(Path(__file__).resolve().parents[2] / "entrynav/tests"))
from simulated_car import BUSY, F56_AUTOMATIC, F56_DOUBLE_CLUTCH, F56_ENGINE, SimulatedCar  # noqa: E402

BUILD = Path(__file__).resolve().parents[1] / "build"
BOOST, AFR, TIMING, INTAKE, TRANSMISSION, RAIL, OIL_PRESSURE, COOLANT = range(8)
NOT_FITTED = 2 ** 64 - 1
B58_DIDS = {"224201", "224205", "224a49", "2256d7", "22586f", "224300"}


def run(name, car, receiver, *options):
    environment = {key: value for key, value in os.environ.items() if key != "ID6_FAKE_MOST"}
    return subprocess.Popen([str(BUILD / name), "--host", "127.0.0.1", "--port", str(car.port), "--udp-port",
                             str(receiver.getsockname()[1]), *options],
                            stdout=subprocess.DEVNULL, stderr=subprocess.DEVNULL, env=environment)


def stop(process):
    process.terminate()
    process.wait(5)


class F56Test(unittest.TestCase):
    def boost(self, car, seconds, until=None):
        """Runs BoostDeck as its screen does; returns (time, readings shown) for every packet, up to the first one with
        the reading until."""
        shown = []
        with telemetry_socket() as receiver:
            receiver.settimeout(.2)
            process = run("boost-deck", car, receiver, "--session")
            try:
                end = time.monotonic() + seconds
                while time.monotonic() < end:
                    try:
                        packet = receiver.recv(1024).decode().split()
                    except socket.timeout:
                        continue
                    valid = int(packet[3])
                    shown.append((time.monotonic(), {i: float(packet[5 + 2 * i]) for i in range(8) if valid >> i & 1}))
                    if until in shown[-1][1]:
                        break
            finally:
                stop(process)
        return shown

    def warm(self, car, accept, seconds=12):
        with telemetry_socket() as receiver:
            receiver.settimeout(.2)
            process = run("warmdeck-collector", car, receiver)
            try:
                end = time.monotonic() + seconds
                while time.monotonic() < end:
                    try:
                        frame = struct.unpack("=3Q3d", receiver.recv(128))
                    except socket.timeout:
                        continue
                    if accept(frame[:3]):
                        return frame
            finally:
                stop(process)
        self.fail("WarmDeck never sent the expected readings")

    def test_boostdeck_reads_the_three_cylinder_engine_and_the_automatic(self):
        for gearbox, own, other in ((F56_AUTOMATIC, "22403d", "2240a0"), (F56_DOUBLE_CLUTCH, "2240a0", "22403d")):
            with self.subTest(gearbox=gearbox), SimulatedCar({0x12: F56_ENGINE, 0x18: gearbox}) as car:
                _, shown = self.boost(car, 3)[-1]
                self.assertNotIn(OIL_PRESSURE, shown)  # no reading is known for this engine: blank, not a guess
                for signal, value in ((BOOST, 60 * .145037738), (AFR, 14.7), (TIMING, 9), (INTAKE, 34.5),
                                      (TRANSMISSION, 85), (RAIL, 100), (COOLANT, 90)):
                    self.assertAlmostEqual(shown[signal], value, places=4, msg=signal)
                engine, gearbox_requests = set(car.asked(0x12)), car.asked(0x18)
                self.assertFalse(engine & B58_DIDS, "BMW 3-litre readings must not be asked from this engine")
                self.assertEqual(gearbox_requests[0], "22f150")
                self.assertEqual(set(gearbox_requests), {"22f150", own})
                self.assertNotIn(other, gearbox_requests)

    def test_boostdeck_stays_live_with_a_manual_gearbox(self):
        with SimulatedCar({0x12: F56_ENGINE}) as car:
            packets = self.boost(car, 9)
            asked = [when for when, target, _ in car.requests if target == 0x18]
            self.assertEqual(len(asked), 3)  # three tries, and then nothing for ten seconds
            settled = asked[-1] + 1
            self.assertGreater(packets[-1][0] - settled, 2)
            times = [when for when, _ in packets if when > settled]
            self.assertLess(max(b - a for a, b in zip(times, times[1:])), .3, "the gauges must not pause")
            for when, shown in packets:
                self.assertNotIn(TRANSMISSION, shown)
                if when > settled:
                    self.assertEqual(set(shown), {BOOST, AFR, TIMING, INTAKE, RAIL, COOLANT})

    def test_warmdeck_reads_both_automatics(self):
        for gearbox in (F56_AUTOMATIC, F56_DOUBLE_CLUTCH):
            with self.subTest(gearbox=gearbox), SimulatedCar({0x12: F56_ENGINE, 0x18: gearbox}) as car:
                frame = self.warm(car, all)
                self.assertEqual(frame[3:], (95, 90, 85))
                self.assertLess(frame[2], NOT_FITTED)
                self.assertEqual(car.asked(0x18).count("22f150"), 1)  # once, although it reconnects every second

    def test_warmdeck_reports_a_manual_gearbox_as_not_fitted(self):
        with SimulatedCar({0x12: F56_ENGINE}) as car:
            frame = self.warm(car, lambda sample: sample[2] == NOT_FITTED and sample[0] and sample[1])
            self.assertEqual(frame[3:5], (95, 90))
            self.assertEqual(len(car.asked(0x18)), 3)

    def test_warmdeck_does_not_call_a_sleeping_car_manual(self):
        with SimulatedCar({}) as car:
            seen = []
            with self.assertRaises(AssertionError):
                self.warm(car, lambda sample: seen.append(sample), seconds=6)
            self.assertTrue(seen)
            self.assertTrue(all(sample == (0, 0, 0) for sample in seen), seen)

    def test_a_gearbox_that_refuses_its_own_row_still_gives_da12(self):
        """Its row in the table may be wrong. WarmDeck read DA12 on every car before."""
        gearbox = {"22f150": F56_AUTOMATIC["22f150"], "22da12": "008e"}
        with SimulatedCar({0x12: F56_ENGINE, 0x18: gearbox}) as car:
            self.assertEqual(self.warm(car, all)[5], 94)
            self.assertEqual(car.asked(0x18)[:5], ["22f150", "22403d", "22403d", "22403d", "22da12"])
        with SimulatedCar({0x12: F56_ENGINE, 0x18: gearbox}) as car:
            _, shown = self.boost(car, 9, TRANSMISSION)[-1]
            self.assertAlmostEqual(shown[TRANSMISSION], 94)

    def test_a_gearbox_that_ignores_the_index_still_gives_da12(self):
        gearbox = {"22f150": None, "22da12": "008e"}
        with SimulatedCar({0x12: F56_ENGINE, 0x18: gearbox}) as car:
            self.assertEqual(self.warm(car, all)[5], 94)
        with SimulatedCar({0x12: F56_ENGINE, 0x18: gearbox}) as car:
            _, shown = self.boost(car, 12, TRANSMISSION)[-1]
            self.assertAlmostEqual(shown[TRANSMISSION], 94)
            self.assertEqual(car.asked(0x18).count("22f150"), 3)

    def test_one_bad_reply_never_puts_a_gearbox_on_da12(self):
        """DA12 answers here too, with a value that is wrong for this gearbox. It must never be shown."""
        replies = {"index lost": {"22f150": [None, "0f1c80"]}, "index busy": {"22f150": [BUSY, "0f1c80"]},
                   "reading lost": {"22403d": [None, "7d"]}, "reading refused": {"22403d": [0x31, "7d"]},
                   "no reading yet": {"22403d": ["ff", "ff", "ff", "7d"]}}
        for name, changed in replies.items():
            gearbox = dict(F56_AUTOMATIC, **{"22da12": "008e"}, **changed)
            with self.subTest(name, app="WarmDeck"), SimulatedCar({0x12: F56_ENGINE, 0x18: gearbox}) as car:
                self.assertEqual(self.warm(car, all)[5], 85)
            with self.subTest(name, app="BoostDeck"), SimulatedCar({0x12: F56_ENGINE, 0x18: gearbox}) as car:
                _, shown = self.boost(car, 12, TRANSMISSION)[-1]
                self.assertEqual(shown[TRANSMISSION], 85)


if __name__ == "__main__":
    unittest.main()
