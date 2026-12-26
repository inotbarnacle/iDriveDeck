"""SportDeck oil pressure: the real worker against a loopback HSFZ gateway; no car needed.

22 586F is the sensor's absolute pressure (about 1 bar with the engine off). SportDeck must show
gauge pressure: 586F minus ambient, from the DME's 4201 or else the OBD 01 33 barometric PID.
"""
import socket
import struct
import subprocess
import threading
import unittest
from pathlib import Path

from test_transport import exact, frame

BIN = str(Path(__file__).resolve().parents[1] / "build/sport-deck")
SPORT_PORT = 42868
FRAME = struct.Struct("<QII8d7Q")
OIL_PRESS_BIT = 1 << 4


class SportOilTest(unittest.TestCase):
    def run_worker(self, oil_raw, ambient_did=None, baro_pid=None, cycles=6):
        """ambient_did: 4201 raw (kPa x 256) or None to refuse it; baro_pid: 01 33 kPa or None."""
        udp = socket.socket(socket.AF_INET, socket.SOCK_DGRAM)
        udp.bind(("127.0.0.1", SPORT_PORT))
        udp.settimeout(4)
        server = socket.socket(socket.AF_INET, socket.SOCK_STREAM)
        server.bind(("127.0.0.1", 0))
        server.listen(1)
        server.settimeout(4)
        requests, errors = [], []

        def gateway():
            try:
                conn, _ = server.accept()
                with conn:
                    conn.settimeout(3)
                    conn.setsockopt(socket.IPPROTO_TCP, socket.TCP_NODELAY, 1)
                    while True:
                        first = conn.recv(1)
                        if not first:
                            break
                        length, _ = struct.unpack(">IH", first + exact(conn, 5))
                        req = exact(conn, length)
                        requests.append(req.hex())
                        ecu, body = req[1], req[2:]
                        conn.sendall(frame(2, req))  # ack
                        reply = None
                        if body == bytes.fromhex("224201") and ambient_did is not None:
                            reply = body[1:] + struct.pack(">H", ambient_did)
                        elif body == bytes.fromhex("22586f"):
                            reply = body[1:] + struct.pack(">H", oil_raw)
                        elif body == bytes.fromhex("0133") and baro_pid is not None:
                            reply = body[1:] + bytes([baro_pid])
                        if reply is None:
                            result = bytes([ecu, 0xF4, 0x7F, body[0], 0x31])
                        else:
                            result = bytes([ecu, 0xF4, body[0] + 0x40]) + reply
                        conn.sendall(frame(1, result))
            except (EOFError, ConnectionError, socket.timeout):
                pass
            except Exception as exc:  # pragma: no cover - surfaced below
                errors.append(exc)

        t = threading.Thread(target=gateway, daemon=True)
        t.start()
        try:
            result = subprocess.run([BIN, "--host", "127.0.0.1", "--port", str(server.getsockname()[1]),
                                     "--cycles", str(cycles)], capture_output=True, text=True, timeout=15)
            self.assertEqual(result.returncode, 0, result.stderr)
            frames = []
            udp.settimeout(.5)
            try:
                while True:
                    frames.append(FRAME.unpack(udp.recv(512)[:FRAME.size]))
            except socket.timeout:
                pass
            t.join(2)
            if errors:
                raise errors[0]
            self.assertTrue(frames)
            last = frames[-1]
            self.assertTrue(last[1] & OIL_PRESS_BIT, "oil pressure not published")
            return last[3 + 4], requests  # oil_press_bar, after sampled/valid/rpm and 4 doubles
        finally:
            udp.close()
            server.close()

    def test_subtracts_dme_ambient(self):
        # 3.500 bar absolute, ambient 4201 = 100.0 kPa -> 2.500 bar gauge.
        oil, requests = self.run_worker(3500, ambient_did=100 * 256)
        self.assertAlmostEqual(oil, 2.5, places=3)
        self.assertNotIn("f4120133", requests)  # 4201 answered, so no barometric PID

    def test_falls_back_to_barometric_pid(self):
        # 4201 refused (as on DMEs without that DID); 01 33 = 80 kPa (high altitude).
        oil, requests = self.run_worker(3500, baro_pid=80)
        self.assertIn("f4120133", requests)
        self.assertAlmostEqual(oil, 3.5 - 0.80, places=3)

    def test_engine_off_reads_zero(self):
        # About 1 bar absolute at rest (the ~15 psi the gauge used to show) reads 0, never negative.
        oil, _ = self.run_worker(990, ambient_did=int(101.3 * 256))
        self.assertEqual(oil, 0.0)

    def test_standard_atmosphere_when_no_ambient_source(self):
        oil, _ = self.run_worker(3500)
        self.assertAlmostEqual(oil, 3.5 - 1.013, places=3)


if __name__ == "__main__":
    unittest.main()
