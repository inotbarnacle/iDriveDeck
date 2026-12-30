"""The workers that may use the head unit's MOST service when the gateway gives nothing, like on a MINI without the ENET
cable. The real workers, with fake_vmost.c for the car's library and a simulated car behind it: this proves what they
ask and do, not that a car answers this way."""
from pathlib import Path
import os
import socket
import struct
import subprocess
import tempfile
import time
import unittest

from simulated_car import BUSY, F56_AUTOMATIC, F56_ENGINE, SimulatedCar, SimulatedMost
from test_f56 import BOOST, COOLANT, EVERYTHING, NOT_FITTED, RAIL, TRANSMISSION, WARM_PORT

BUILD = Path(__file__).resolve().parents[1] / "build"
AUTOMATIC = {0x12: F56_ENGINE, 0x18: F56_AUTOMATIC}
MANUAL = {0x12: F56_ENGINE}
SESSION = ["connect", "register 06.f0", "deregister 06.f0", "disconnect"]
NOTE = "entrynav-apps-most"


class MostTest(unittest.TestCase):
    def setUp(self):
        folder = tempfile.TemporaryDirectory()
        self.addCleanup(folder.cleanup)
        self.folder = Path(folder.name)
        (self.folder / "libvmostclient.so.1").symlink_to(BUILD / "libvmostclient.so.1")

    def start(self, worker, *arguments, **options):
        process = subprocess.Popen([str(BUILD / worker), *map(str, arguments)], stderr=subprocess.DEVNULL, text=True,
                                   env=dict(os.environ, ENTRYNAV_APPS_MOST=str(self.folder)), **options)
        self.addCleanup(process.kill)
        return process

    def stop(self, process, status=0):
        """SIGTERM is how an app stops its worker. It has to let go of MOST in time, too."""
        started = time.monotonic()
        process.terminate()
        self.assertEqual(process.wait(5), status)
        self.assertLess(time.monotonic() - started, 1)

    def watch(self, worker, car, unpack, enough, seconds=12, port=0, arguments=(), status=0):
        """Runs a worker until enough() is true for a packet of its. Returns that packet and how long it took."""
        with socket.socket(socket.AF_INET, socket.SOCK_DGRAM) as receiver:
            receiver.bind(("127.0.0.1", port))
            receiver.settimeout(.2)
            started = time.monotonic()
            process = self.start(worker, "--host", "127.0.0.1", "--port", car.port,
                                 *([] if port else ["--udp-port", receiver.getsockname()[1]]), *arguments)
            shown = None
            while time.monotonic() - started < seconds:
                try:
                    shown = unpack(receiver.recv(1024))
                except socket.timeout:
                    continue
                if enough(shown):
                    took = time.monotonic() - started
                    self.stop(process, status)
                    return shown, took
        self.fail(f"{worker} never got there: {shown}")

    def boost(self, car, enough=lambda shown: EVERYTHING <= set(shown), **options):
        def readings(packet):
            fields = packet.decode().split()
            return {i: float(fields[5 + 2 * i]) for i in range(8) if int(fields[3]) >> i & 1}
        return self.watch("boostdeck-collector", car, readings, enough, arguments=("--session",), **options)

    def assertRight(self, shown):
        for reading, value in ((BOOST, 60 * .145037738), (TRANSMISSION, 85), (RAIL, 100), (COOLANT, 90)):
            self.assertAlmostEqual(shown[reading], value, places=4, msg=reading)

    def test_boostdeck_reads_a_car_without_a_gateway(self):
        with SimulatedCar(AUTOMATIC) as car, SimulatedMost(car, self.folder) as most:
            car.unplug()
            shown, _ = self.boost(car)
            self.assertRight(shown)
            self.assertTrue(all(request[:2] in ("01", "22") for _, _, request in most.requests), "it only reads")
        self.assertEqual(most.events, SESSION)

    def test_a_gateway_that_connects_but_gives_nothing(self):
        with SimulatedCar(AUTOMATIC) as car, SimulatedMost(car, self.folder) as most:
            car.silent = True
            self.assertRight(self.boost(car)[0])
            asked = [request for _, _, request in car.requests]
            self.assertEqual(asked[-1], "0100", "once MOST answers, the gateway gets one more chance")
            self.assertEqual(len(asked), 4)
        self.assertEqual(most.events, SESSION)

    def test_a_gateway_that_answers_is_never_left(self):
        """Not for a gearbox the car lacks either, which looks like silence."""
        for computers in (AUTOMATIC, MANUAL):
            with SimulatedCar(computers) as car, SimulatedMost(car, self.folder) as most:
                started = time.monotonic()
                self.boost(car, lambda shown: time.monotonic() - started > 5 and COOLANT in shown)
            self.assertEqual(most.events, [])
            (self.folder / "vmost_sockstream").unlink()

    def test_with_the_ignition_off_neither_way_is_chosen(self):
        with SimulatedCar(AUTOMATIC) as car, SimulatedMost(car, self.folder) as most:
            car.asleep.update((0x12, 0x18))
            most.first = [None, car.asleep.clear]  # it wakes up for the second look at MOST
            shown, _ = self.boost(car, seconds=20)
            self.assertRight(shown)
            self.assertEqual(most.asked(0x12), ["0100", "0100"])  # MOST answered first, but Ethernet is faster
            self.assertIn("2259fa", car.asked(0x12))
        self.assertEqual(most.events, SESSION * 2)
        self.assertFalse((self.folder / NOTE).exists())

    def test_the_next_worker_gets_there_faster_and_a_gateway_that_is_back_is_used(self):
        with SimulatedCar(AUTOMATIC) as car, SimulatedMost(car, self.folder) as most:
            car.silent = True
            _, first = self.boost(car)
            tries = len(car.requests)
            self.assertTrue((self.folder / NOTE).exists())
            _, second = self.boost(car)
            self.assertLess(second, first - .5)
            self.assertEqual(len(car.requests) - tries, 2)
            car.silent = False
            sessions = len(most.events)
            self.assertRight(self.boost(car)[0])
            self.assertEqual(len(most.events), sessions)
            self.assertFalse((self.folder / NOTE).exists())

    def test_a_busy_tunnel_a_slow_computer_and_messages_of_other_programs(self):
        with SimulatedCar(AUTOMATIC) as car, SimulatedMost(car, self.folder) as most:
            car.unplug()
            most.first = ["reply", BUSY, BUSY, "reply", "pending", 0x78, None]
            most.noise = [(fblock, function, bytes.fromhex(message)) for fblock, function, message in (
                (0x06, 0x050, "f06371010f0b120003622fff"),    # a reading nobody asked for
                (0x06, 0x050, "f06371010f0b29000462403d01"),  # the same one as ours, from another computer
                (0x06, 0x050, "f06371010f0b1200037f1911"),    # another service, refused
                (0x06, 0x050, "f06371010f0b12ffff62"), (0x06, 0x050, "f063"), (0x06, 0x050, ""),  # malformed
                (0x06, 0x051, "f0637f3111"), (0x82, 0x050, "f0637f3111"))]                        # not the tunnel's
            shown, _ = self.boost(car, seconds=20)
            self.assertRight(shown)
            # Each "busy" is one more time the same request.
            self.assertEqual(most.asked(0x12)[:4], ["0100", "22f150", "22f150", "22f150"])
        self.assertEqual(most.events, SESSION)

    def test_a_broken_link_ends_the_worker_for_a_new_one(self):
        for requests in (0, 20):
            with self.subTest(requests), SimulatedCar(AUTOMATIC) as car, SimulatedMost(car, self.folder) as most:
                car.unplug()
                most.break_after = requests
                for worker, arguments in (("boostdeck-collector", ("--session",)), ("warmdeck-collector", ()),
                                          ("shift-deck", ()), ("launch-drive-worker", ())):
                    most.requests.clear()
                    process = self.start(worker, "--host", "127.0.0.1", "--port", car.port, *arguments)
                    self.assertEqual(process.wait(20), 1, worker)  # and not aborted by the library
            self.assertEqual(most.events, ["connect", "register 06.f0", "broke"] * 4)
            (self.folder / "vmost_sockstream").unlink()

    def test_a_service_that_refuses_is_asked_again(self):
        with SimulatedCar(AUTOMATIC) as car, SimulatedMost(car, self.folder) as most:
            car.unplug()
            most.refuse = 1
            self.assertRight(self.boost(car, seconds=20)[0])
        self.assertEqual(most.events, ["refused"] + SESSION)

    def test_without_the_service_or_the_library_it_keeps_trying_the_gateway(self):
        """The car's library never returns when there is no service."""
        for missing in ("service", "library"):
            with self.subTest(missing), SimulatedCar(AUTOMATIC) as car:
                car.silent = True
                if missing == "library":
                    (self.folder / "libvmostclient.so.1").unlink()
                    (self.folder / "vmost_sockstream").unlink(missing_ok=True)
                    service = socket.socket(socket.AF_UNIX)
                    self.addCleanup(service.close)
                    service.bind(str(self.folder / "vmost_sockstream"))
                started = time.monotonic()

                def back(shown):
                    car.silent = time.monotonic() - started < 5
                    return EVERYTHING <= set(shown)
                self.assertRight(self.boost(car, back)[0])

    def test_a_worker_stops_while_it_waits_for_a_reply(self):
        with SimulatedCar(AUTOMATIC) as car, SimulatedMost(car, self.folder) as most:
            car.unplug()

            def asleep(shown):
                if EVERYTHING <= set(shown):
                    car.asleep.update((0x12, 0x18))
                return bool(car.asleep) and time.monotonic() - most.requests[-1][0] < .1
            self.boost(car, asleep)
        self.assertEqual(most.events, SESSION)

    def test_warmdeck_knows_both_gearboxes(self):
        def frame(packet):
            return struct.unpack("=3Q3d", packet)
        for computers in (AUTOMATIC, MANUAL):
            with SimulatedCar(computers) as car, SimulatedMost(car, self.folder) as most:
                car.unplug()
                shown, _ = self.watch("warmdeck-collector", car, frame, lambda shown: all(shown[:3]), port=WARM_PORT,
                                      seconds=20)
                self.assertEqual(shown[2] == NOT_FITTED, 0x18 not in computers)
                self.assertEqual(shown[3:5], (95, 90))
                if 0x18 in computers:
                    self.assertEqual(shown[5], 85)
            self.assertEqual(most.events, SESSION)
            (self.folder / "vmost_sockstream").unlink()

    def test_shiftdeck_and_launchdeck(self):
        def frame(packet):
            return struct.unpack("=Qii", packet)[1:]
        for worker, arguments, expected in (("shift-deck", (), (3000, 80)),
                                            ("launch-drive-worker", ("--speed-only",), (-1, 80))):
            with self.subTest(worker), SimulatedCar(MANUAL) as car, SimulatedMost(car, self.folder) as most:
                car.unplug()
                self.watch(worker, car, frame, lambda shown: shown == expected, arguments=arguments)
            self.assertEqual(most.events, SESSION)
            (self.folder / "vmost_sockstream").unlink()

    def codes(self, car, *arguments):
        process = self.start("engine-codes", "--host", "127.0.0.1", "--port", car.port, *arguments,
                             stdout=subprocess.PIPE)
        output, _ = process.communicate(timeout=20)
        self.assertEqual(process.returncode, 0)
        return output.splitlines()

    def test_engine_fault_codes(self):
        memory = {"1902af": ["ff13a80429", "ff13a80429", "ff"], "14ffffff": [""]}
        found = ["Engine: 1 code", "13A804  status 29"]
        for gateway in ("none", "silent"):
            engine = dict(F56_ENGINE, **memory)
            with self.subTest(gateway), SimulatedCar({0x12: engine}) as car, \
                    SimulatedMost(car, self.folder) as most:
                # A positive reply to a clear or a read of the codes repeats less of the request.
                car.answer = self.fault_memory(car.answer)
                if gateway == "none":
                    car.unplug()
                car.silent = True
                self.assertEqual(self.codes(car, "--codes"), found)
                self.assertEqual(self.codes(car, "--codes"), found)
                self.assertEqual(self.codes(car, "--clear"), ["Engine: 0 codes after clear"])
                self.assertEqual(most.asked(0x12).count("14ffffff"), 1)
                self.assertNotIn("14ffffff", car.asked(0x12))
            self.assertEqual(most.events, SESSION * 3)
            (self.folder / "vmost_sockstream").unlink()
            (self.folder / NOTE).unlink()

    @staticmethod
    def fault_memory(answer):
        def shorter(computer, uds):
            reply = answer(computer, uds)
            if reply and reply[0] == 0x59:
                return reply[:2] + reply[3:]
            return b"\x54" if reply and reply[0] == 0x54 else reply
        return shorter

    def test_the_gateway_tool_tells_whether_most_works(self):
        def tool():
            process = self.start("ena-gateway", "most", stdout=subprocess.PIPE)
            output, _ = process.communicate(timeout=10)
            return process.returncode, output.strip()
        self.assertEqual(tool(), (1, "No connection to this head unit's MOST service"))
        with SimulatedCar(MANUAL) as car, SimulatedMost(car, self.folder) as most:
            self.assertEqual(tool(), (0, "The DME replied to OBD 01 00 over MOST"))
            car.asleep.add(0x12)
            self.assertEqual(tool(), (1, "The DME did not answer over MOST"))
        self.assertEqual(most.events, SESSION * 2)


if __name__ == "__main__":
    unittest.main()
