"""BoostDeck and WarmDeck on a MINI F56 with EntryNav2: the three-cylinder engine, both automatics and the manual.

The real workers against a simulated car. This proves what they ask and show, not that an F56 answers this way."""
from pathlib import Path
import socket
import struct
import subprocess
import threading
import time
import unittest

from simulated_car import BUSY, F56_AUTOMATIC, F56_DOUBLE_CLUTCH, F56_ENGINE, SimulatedCar, supported

BUILD = Path(__file__).resolve().parents[1] / "build"
BOOST, AFR, TIMING, INTAKE, TRANSMISSION, RAIL, OIL_PRESSURE, COOLANT = range(8)
NOT_FITTED = 2 ** 64 - 1
WARM_PORT = 42862
B58_DIDS = {"224201", "224205", "224a49", "2256d7", "22586f", "224300"}
EVERYTHING = {BOOST, AFR, TIMING, INTAKE, TRANSMISSION, RAIL, COOLANT}  # there is no oil pressure for this engine


class F56Test(unittest.TestCase):
    def watch(self, command, port, seconds, accept):
        """Every packet the worker sends in that time, or up to the first one accept() is true for."""
        packets = []
        with socket.socket(socket.AF_INET, socket.SOCK_DGRAM) as receiver:
            receiver.bind(("127.0.0.1", port))
            receiver.settimeout(.2)
            process = subprocess.Popen([str(part) for part in command(receiver.getsockname()[1])],
                                       stdout=subprocess.DEVNULL, stderr=subprocess.DEVNULL)
            try:
                end = time.monotonic() + seconds
                while time.monotonic() < end:
                    try:
                        packets.append((time.monotonic(), receiver.recv(1024)))
                    except socket.timeout:
                        continue
                    if accept(packets[-1][1]):
                        break
            finally:
                process.terminate()
                process.wait(5)
        return packets

    def boost(self, car, seconds, until=None):
        """(time, readings shown) for every packet, up to the first one that has all the readings in until."""
        def readings(packet):
            fields = packet.decode().split()
            return {i: float(fields[5 + 2 * i]) for i in range(8) if int(fields[3]) >> i & 1}
        packets = self.watch(lambda port: (BUILD / "boostdeck-collector", "--host", "127.0.0.1", "--port", car.port,
                                           "--udp-port", port, "--session"), 0, seconds,
                             lambda packet: until is not None and until <= set(readings(packet)))
        return [(when, readings(packet)) for when, packet in packets]

    def warm(self, car, accept):
        packets = self.watch(lambda _: (BUILD / "warmdeck-collector", "--host", "127.0.0.1", "--port", car.port),
                             WARM_PORT, 12, lambda packet: accept(struct.unpack("=3Q3d", packet)[:3]))
        frame = struct.unpack("=3Q3d", packets[-1][1])
        self.assertTrue(accept(frame[:3]), "WarmDeck never sent the expected readings")
        return frame

    def test_boostdeck_reads_the_three_cylinder_engine_and_the_automatic(self):
        for gearbox, own in ((F56_AUTOMATIC, "22403d"), (F56_DOUBLE_CLUTCH, "2240a0")):
            with self.subTest(gearbox=gearbox), SimulatedCar({0x12: F56_ENGINE, 0x18: gearbox}) as car:
                _, shown = self.boost(car, 3)[-1]
                self.assertNotIn(OIL_PRESSURE, shown)  # no reading is known for this engine: blank, not a guess
                for signal, value in ((BOOST, 60 * .145037738), (AFR, 14.7), (TIMING, 9), (INTAKE, 34.5),
                                      (TRANSMISSION, 85), (RAIL, 100), (COOLANT, 90)):
                    self.assertAlmostEqual(shown[signal], value, places=4, msg=signal)
                self.assertFalse(set(car.asked(0x12)) & B58_DIDS,
                                 "BMW 3-litre readings must not be asked from this engine")
                self.assertEqual(set(car.asked(0x18)), {"22f150", own})
                for once in ("22f150", "0100", "0120"):
                    self.assertEqual(car.asked(0x12).count(once), 1, once)

    def test_boostdeck_stays_live_with_a_manual_gearbox(self):
        with SimulatedCar({0x12: F56_ENGINE}) as car:
            packets = self.boost(car, 9)
            asked = [when for when, target, _ in car.requests if target == 0x18]
            self.assertEqual(len(asked), 3)  # three tries, and then nothing for ten seconds
            settled = asked[-1] + 1
            times = [when for when, _ in packets if when > settled]
            self.assertGreater(times[-1] - times[0], 2)
            self.assertLess(max(b - a for a, b in zip(times, times[1:])), .3, "the gauges must not pause")
            for when, shown in packets:
                self.assertNotIn(TRANSMISSION, shown)
                if when > settled:
                    self.assertEqual(set(shown), {BOOST, AFR, TIMING, INTAKE, RAIL, COOLANT})

    def test_only_listed_standard_readings_are_asked(self):
        """An engine computer may leave an unknown PID unanswered, and that would hold up every other gauge."""
        engine = dict(F56_ENGINE, **{"0120": supported(0x33), "0123": None})
        with SimulatedCar({0x12: engine, 0x18: F56_AUTOMATIC}) as car:
            _, shown = self.boost(car, 3)[-1]
            self.assertEqual(set(shown), {BOOST, AFR, TIMING, INTAKE, TRANSMISSION, COOLANT})
            self.assertNotIn("0123", car.asked(0x12))

    def test_a_refused_reference_reading_falls_back_to_the_standard_one(self):
        """An engine the table does not know keeps the reference DIDs. One it refuses is not asked again."""
        engine = dict(F56_ENGINE, **{"22f150": "000000", "224201": "6500", "224205": "5080"})
        with SimulatedCar({0x12: engine, 0x18: F56_AUTOMATIC}) as car:
            _, shown = self.boost(car, 4)[-1]
            self.assertAlmostEqual(shown[BOOST], 60 * .145037738, places=4)
            self.assertAlmostEqual(shown[COOLANT], 90)
            self.assertAlmostEqual(shown[RAIL], 100)
            self.assertEqual(car.asked(0x12).count("224300"), 1)
            self.assertNotIn("0133", car.asked(0x12))  # the reference DID answered

    def test_an_engine_that_is_still_asleep_gets_its_own_readings_later(self):
        """Silence says nothing about an engine that is asleep. The reference DIDs may mean something else on it."""
        with SimulatedCar({0x12: F56_ENGINE, 0x18: F56_AUTOMATIC}) as car:
            car.asleep.update((0x12, 0x18))
            wake_up = threading.Timer(6, car.asleep.clear)
            wake_up.start()
            packets = self.boost(car, 14, EVERYTHING)
            wake_up.join()
            self.assertEqual(set(packets[-1][1]), EVERYTHING)
            self.assertAlmostEqual(packets[-1][1][BOOST], 60 * .145037738, places=4)
            self.assertGreater(car.asked(0x12).count("22f150"), 1)
            self.assertFalse(set(car.asked(0x12)) & B58_DIDS)
            self.assertFalse(any(shown for when, shown in packets if when < packets[0][0] + 5))

    def test_a_bad_reply_costs_the_engine_nothing(self):
        lists = {request: F56_ENGINE[request] for request in ("0100", "0120")}
        cases = {"index lost": {"22f150": [None, "0f1d20"]}, "index busy": {"22f150": [BUSY, BUSY, "0f1d20"]},
                 "first list lost": {"0100": [None, lists["0100"]]}, "first list busy": {"0100": [BUSY, lists["0100"]]},
                 "second list lost": {"0120": [None, None, lists["0120"]]},
                 "second list busy": {"0120": [BUSY, BUSY, BUSY, BUSY, lists["0120"]]}}
        for name, changed in cases.items():
            with self.subTest(name), SimulatedCar({0x12: dict(F56_ENGINE, **changed), 0x18: F56_AUTOMATIC}) as car:
                _, shown = self.boost(car, 12, EVERYTHING)[-1]
                self.assertEqual(set(shown), EVERYTHING)
                self.assertAlmostEqual(shown[RAIL], 100)
                self.assertFalse(set(car.asked(0x12)) & B58_DIDS)

    def test_an_engine_that_stays_busy_is_read_and_still_identified(self):
        engine = dict(F56_ENGINE, **{"22f150": [BUSY] * 5 + ["0f1d20"], "224300": 0x31, "224205": 0x31})
        with SimulatedCar({0x12: engine, 0x18: F56_AUTOMATIC}) as car:
            self.boost(car, 9)
            asked = car.asked(0x12)
            identified = len(asked) - asked[::-1].index("22f150")
            self.assertEqual(asked.count("22f150"), 6)
            self.assertTrue(set(asked[:identified]) & B58_DIDS)  # rather than blank gauges for as long as it takes
            self.assertFalse(set(asked[identified:]) & B58_DIDS)
            self.assertIn("2259fa", asked[identified:])

    def test_an_engine_that_ignores_the_index_or_a_list_still_gives_the_rest(self):
        reference = {"224201": "6500", "224205": "5080", "224a49": "0000", "224300": "8a"}
        with SimulatedCar({0x12: dict(F56_ENGINE, **reference, **{"22f150": None}), 0x18: F56_AUTOMATIC}) as car:
            _, shown = self.boost(car, 9, {BOOST, COOLANT, TRANSMISSION})[-1]
            self.assertLessEqual({BOOST, COOLANT, TRANSMISSION}, set(shown))
            self.assertEqual(car.asked(0x12).count("22f150"), 4)
        with SimulatedCar({0x12: dict(F56_ENGINE, **{"0120": None}), 0x18: F56_AUTOMATIC}) as car:
            packets = self.boost(car, 12)
            self.assertEqual(car.asked(0x12).count("0120"), 3)
            self.assertEqual(set(packets[-1][1]), EVERYTHING - {BOOST, RAIL})  # both need a PID of the second list

    def test_warmdeck_reads_both_automatics(self):
        for gearbox in (F56_AUTOMATIC, F56_DOUBLE_CLUTCH):
            with self.subTest(gearbox=gearbox), SimulatedCar({0x12: F56_ENGINE, 0x18: gearbox}) as car:
                frame = self.warm(car, all)
                self.assertEqual(frame[3:], (95, 90, 85))
                self.assertLess(frame[2], NOT_FITTED)
                self.assertEqual(car.asked(0x18).count("22f150"), 1)  # once, although it reconnects every second

    def test_a_gearbox_that_refuses_its_own_row_still_gives_da12(self):
        """Its row in the table may be wrong. Both apps read DA12 on every car before."""
        gearbox = {"22f150": F56_AUTOMATIC["22f150"], "22da12": "008e"}
        with SimulatedCar({0x12: F56_ENGINE, 0x18: gearbox}) as car:
            self.assertEqual(self.warm(car, all)[5], 94)
        with SimulatedCar({0x12: F56_ENGINE, 0x18: gearbox}) as car:
            _, shown = self.boost(car, 9, {TRANSMISSION})[-1]
            self.assertAlmostEqual(shown[TRANSMISSION], 94)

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
                _, shown = self.boost(car, 12, {TRANSMISSION})[-1]
                self.assertEqual(shown[TRANSMISSION], 85)

    def test_warmdeck_reports_a_manual_gearbox_as_not_fitted(self):
        with SimulatedCar({0x12: F56_ENGINE}) as car:
            frame = self.warm(car, lambda sample: sample[2] == NOT_FITTED and sample[0] and sample[1])
            self.assertEqual(frame[3:5], (95, 90))


if __name__ == "__main__":
    unittest.main()
