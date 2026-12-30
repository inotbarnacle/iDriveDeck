"""A whole car behind a loopback HSFZ gateway, for tests that need more than one computer. No car needed.

Each computer answers from a table of request to reply, both hex and without the address bytes. A request it has no
entry for is refused (31), an entry of None is left unanswered, and a number is a refusal with that code. A list of
these is used up one at a time, and its last one stays. A computer the car does not have stays silent, and so does
one while it is in asleep. SimulatedMost is a second way to the same computers."""
import socket
import struct
import threading
import time


def supported(*pids):
    """The four bytes in which a computer lists its standard PIDs, for the block of 32 these are in."""
    return sum(0x80000000 >> ((pid - 1) % 32) for pid in pids).to_bytes(4, "big").hex()


# MINI F56 readings, for engines and gearboxes in f150_table.h. No car has confirmed the DIDs: these tables hold the
# project's own signal research, so the tests cover the software and not the car.
F56_ENGINE = {  # three cylinders, B38: DME_BX8. It has DIDs for lambda, timing and intake air only.
    "22f150": "0f1d20", "225889": "1000", "2259fa": "0c", "22580f": "6e",
    "0100": supported(0x04, 0x05, 0x0B, 0x0C, 0x0D, 0x0E, 0x0F, 0x11, 0x20), "0120": supported(0x23, 0x33, 0x40),
    "0140": supported(0x5C), "0133": "65", "010b": "a1", "0123": "03e8", "0105": "82", "015c": "87",
    "010c": "2ee0", "010d": "50", "0104": "80", "0111": "40", "010e": "92", "010f": "4a"}
F56_AUTOMATIC = {"22f150": "0f1c80", "22403d": "7d"}      # six-speed: GSAW01, 85 C
F56_DOUBLE_CLUTCH = {"22f150": "0f2380", "2240a0": "0154"}  # seven-speed: GSGE01QT, 85 C
BUSY = 0x21


class SimulatedCar:
    def __init__(self, computers, delay=.002):
        self.computers = {computer: {request: list(replies) if isinstance(replies, list) else [replies]
                                     for request, replies in table.items()} for computer, table in computers.items()}
        self.delay = delay
        self.asleep = set()
        self.silent = False  # the gateway takes requests, but no reply comes back
        self.requests = []  # (time, computer, request), over Ethernet
        self.errors = []
        self.listener = socket.create_server(("127.0.0.1", 0))
        self.listener.settimeout(.1)
        self.port = self.listener.getsockname()[1]
        self.stopping = threading.Event()
        self.thread = threading.Thread(target=self.serve, daemon=True)

    def __enter__(self):
        self.thread.start()
        return self

    def __exit__(self, *_):
        self.stopping.set()
        self.thread.join(3)
        self.listener.close()
        assert not self.errors, self.errors

    def asked(self, computer):
        """The requests one computer got, in order."""
        return [request for _, target, request in list(self.requests) if target == computer]

    def unplug(self):
        """From here on nothing listens at port."""
        self.stopping.set()
        self.thread.join(3)
        self.listener.close()

    def answer(self, computer, uds):
        """What that computer replies to a request, or None when it stays silent."""
        if computer not in self.computers or computer in self.asleep:
            return None
        replies = self.computers[computer].get(uds.hex(), [0x31])
        reply = replies.pop(0) if len(replies) > 1 else replies[0]
        if isinstance(reply, int):
            return bytes([0x7F, uds[0], reply])
        return None if reply is None else bytes([uds[0] + 0x40]) + uds[1:] + bytes.fromhex(reply)

    def serve(self):
        while not self.stopping.is_set():
            try:
                connection, _ = self.listener.accept()
            except socket.timeout:
                continue
            with connection:
                connection.setsockopt(socket.IPPROTO_TCP, socket.TCP_NODELAY, 1)
                connection.settimeout(.1)
                try:
                    self.converse(connection)
                except (ConnectionError, EOFError):
                    pass
                except Exception as error:  # reported by __exit__
                    self.errors.append(repr(error))

    def receive(self, connection, size):
        data = b""
        while len(data) < size:
            try:
                part = connection.recv(size - len(data))
            except socket.timeout:
                if self.stopping.is_set():
                    raise EOFError from None
                continue
            if not part:
                raise EOFError
            data += part
        return data

    def converse(self, connection):
        while not self.stopping.is_set():
            size, control = struct.unpack(">IH", self.receive(connection, 6))
            body = self.receive(connection, size)
            if control != 1 or body[0] != 0xF4:
                raise ValueError(f"unexpected frame {control} {body.hex()}")
            computer = body[1]
            self.requests.append((time.monotonic(), computer, body[2:].hex()))
            reply = None if self.silent else self.answer(computer, body[2:])
            if reply is None:
                continue
            time.sleep(self.delay)
            message = bytes([computer, 0xF4]) + reply
            connection.sendall(struct.pack(">IH", len(message), 1) + message)


class SimulatedMost:
    """The head unit's MOST service with a car behind it, for the library in fake_vmost.c."""
    TUNNEL = (0x06, 0xF0, 0x050)
    STATUS = 0xC

    def __init__(self, car, folder, delay=.01):
        self.car = car
        self.delay = delay
        self.events = []    # what each program did, but for its requests
        self.requests = []  # (time, computer, request)
        self.first = []     # for each request, what to do with it instead, until this is used up: see converse()
        self.noise = []     # messages of other programs, sent before each reply: (function block, function, data)
        self.refuse = 0     # this many connections
        self.break_after = None  # this many requests
        self.errors = []
        self.listener = socket.socket(socket.AF_UNIX)
        self.listener.bind(str(folder / "vmost_sockstream"))
        self.listener.listen()
        self.listener.settimeout(.1)
        self.stopping = threading.Event()
        self.threads = [threading.Thread(target=self.serve, daemon=True)]

    def __enter__(self):
        self.threads[0].start()
        return self

    def __exit__(self, *_):
        self.stopping.set()
        for thread in self.threads:
            thread.join(3)
        self.listener.close()
        assert not self.errors, self.errors

    asked = SimulatedCar.asked
    receive = SimulatedCar.receive

    def serve(self):
        while not self.stopping.is_set():
            try:
                connection, _ = self.listener.accept()
            except socket.timeout:
                continue
            self.threads.append(threading.Thread(target=self.talk, args=(connection,), daemon=True))
            self.threads[-1].start()

    def talk(self, connection):
        with connection:
            connection.settimeout(.1)
            if self.refuse:
                self.refuse -= 1
                self.events.append("refused")
                return
            self.events.append("connect")
            self.send(connection, b"\0")
            try:
                self.converse(connection)
            except (ConnectionError, EOFError):
                self.events.append("disconnect")
            except Exception as error:  # reported by __exit__
                self.errors.append(repr(error))

    @staticmethod
    def send(connection, message):
        """The program may be gone already. What it sent before that is still read."""
        try:
            connection.sendall(message)
        except ConnectionError:
            pass

    @staticmethod
    def message(fblock, function, data):
        return struct.pack(">cBBHIH", b"M", fblock, 0xF0, function, SimulatedMost.STATUS, len(data)) + data

    def tunnelled(self, computer, reply):
        header = struct.pack(">BBHHBH", 0xF0, 0x63, 0x7101, 0x0F0B, computer, len(reply))
        return self.message(0x06, 0x050, header + reply)

    def converse(self, connection):
        while not self.stopping.is_set():
            kind, *address, operation, size = struct.unpack(">cBBHIH", self.receive(connection, 11))
            data = self.receive(connection, size)
            if kind != b"M":
                self.events.append(f"{'register' if kind == b'R' else 'deregister'} {address[0]:02x}.{address[1]:02x}")
                continue
            source, target, routine, name, computer, length = struct.unpack(">BBHHBH", data[:9])
            uds = data[9:]
            if (tuple(address), operation, source, target, routine, name, length) != (
                    self.TUNNEL, 0, 0x63, 0xF0, 0x3101, 0x0F0B, len(uds)):
                raise ValueError(f"unexpected message {address} {operation} {data.hex()}")
            self.requests.append((time.monotonic(), computer, uds.hex()))
            if self.break_after is not None and len(self.requests) > self.break_after:
                self.events.append("broke")
                return
            time.sleep(self.delay)
            # A number is the tunnel's own refusal, "pending" the computer's, and None no reply at all.
            instead = self.first.pop(0) if self.first else "reply"
            if callable(instead):
                instead = instead() or "reply"
            if isinstance(instead, int):
                self.send(connection, self.message(0x06, 0x050, bytes([0xF0, 0x63, 0x7F, 0x31, instead])))
                if instead != 0x78:
                    continue
            if instead == "pending":
                self.send(connection, self.tunnelled(computer, bytes([0x7F, uds[0], 0x78])))
            reply = self.car.answer(computer, uds)
            if instead is None or reply is None:
                continue
            for fblock, function, noise in self.noise:
                self.send(connection, self.message(fblock, function, noise))
            if instead in ("pending", 0x78):
                time.sleep(1.2)  # longer than a request waits for its first reply
            self.send(connection, self.tunnelled(computer, reply))
