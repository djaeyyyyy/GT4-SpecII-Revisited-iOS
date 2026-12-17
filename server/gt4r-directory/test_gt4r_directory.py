"""The directory's best laps: the cookie, the website's answers passed on, and the limits."""

import http.server
import json
import struct
import threading
import unittest

import gt4r_directory as d

ADDR = ("192.0.2.1", 5000)


class Sock:
    def __init__(self):
        self.sent = []

    def sendto(self, data, addr):
        self.sent.append(data)


class Website(http.server.BaseHTTPRequestHandler):
    answer, got = (200, {"saved": True, "rank": 3}), []

    def do_POST(self):
        Website.got.append((self.headers["X-SpecII-Key"], json.loads(self.rfile.read(int(self.headers["Content-Length"])))))
        body = json.dumps(Website.answer[1]).encode()
        self.send_response(Website.answer[0])
        self.send_header("Content-Length", str(len(body)))
        self.end_headers()
        self.wfile.write(body)

    def log_message(self, *args):
        pass


def lap(ms=61234):
    text = d._string
    return (text("ab" * 16) + text("Racer") + text("gt4:1") + text("tsukuba") + text("car") + struct.pack("<I", ms) + text("0.9.9") +
            text("1.2.3") + bytes((2,)) + struct.pack("<II", ms + 900, ms) + text("cd" * 32) + bytes((3,)))


class BestLaps(unittest.TestCase):
    def setUp(self):
        self.web = http.server.HTTPServer(("127.0.0.1", 0), Website)
        threading.Thread(target=self.web.serve_forever, daemon=True).start()
        d.SCORES_URL, d.SCORES_KEY = f"http://127.0.0.1:{self.web.server_port}/", "k"
        Website.answer, Website.got = (200, {"saved": True, "rank": 3}), []
        self.directory, self.sock = d.Directory(), Sock()

    def tearDown(self):
        self.web.shutdown()
        self.web.server_close()

    def ask(self, body, cookie=None):
        if cookie is None:
            cookie = self.directory._cookie(ADDR, int(d.time.time() // 30))
        self.directory.rate.clear()
        self.directory.handle(self.sock, d.Directory._packet(d.SUBMIT_TIME, cookie, body).ljust(1200, b"\0"), ADDR)
        return self.sock.sent[-1]

    def result(self, packet):
        self.assertEqual(packet[5], d.TIME_RESULT)
        status, rank = struct.unpack("<BH", packet[14:17])
        return status, rank, packet[18:].decode()

    def test_needs_the_cookie(self):
        self.assertEqual(self.ask(lap(), cookie=1)[5], d.CHALLENGE)
        self.assertEqual(Website.got, [])

    def test_passes_the_answers_on(self):
        self.assertEqual(self.result(self.ask(lap())), (d.TIME_SAVED, 3, ""))
        key, entry = Website.got[0]
        self.assertEqual((key, entry["course"], entry["time_ms"], entry["name"]), ("k", "tsukuba", 61234, "Racer"))
        self.assertEqual((entry["ticket"], entry["laps"], entry["signature"], entry["tune"]), ("1.2.3", [62134, 61234], "cd" * 32, 3))
        Website.answer = (200, {"saved": False, "held": True, "rank": 0})
        self.assertEqual(self.result(self.ask(lap())), (d.TIME_HELD, 0, ""))
        Website.answer = (200, {"saved": False, "rank": 2})
        self.assertEqual(self.result(self.ask(lap())), (d.TIME_SLOWER, 2, ""))
        Website.answer = (422, {"error": "no such track"})
        self.assertEqual(self.result(self.ask(lap())), (d.TIME_REFUSED, 0, "no such track"))
        Website.answer = (500, {})
        self.assertEqual(self.result(self.ask(lap()))[0], d.TIME_UNAVAILABLE)

    def test_without_a_key_or_whole_packet(self):
        d.SCORES_KEY = ""
        self.assertEqual(self.result(self.ask(lap()))[0], d.TIME_UNAVAILABLE)
        self.directory.handle(self.sock, d.Directory._packet(d.SUBMIT_TIME, self.directory._cookie(ADDR, int(d.time.time() // 30)), b"\x20ab"), ADDR)
        self.assertEqual(self.sock.sent[-1][5], d.ERROR)
        self.assertEqual(Website.got, [])

    def test_limits_one_address(self):
        kinds = [self.result(self.ask(lap()))[0] for _ in range(d.TIMES_PER_MINUTE + 1)]
        self.assertEqual(kinds, [d.TIME_SAVED] * d.TIMES_PER_MINUTE + [d.TIME_UNAVAILABLE])

    def test_tickets(self):
        cookie = self.directory._cookie(ADDR, int(d.time.time() // 30))
        body = d._string("ab" * 16) + d._string("tsukuba") + d._string("car")
        self.directory.handle(self.sock, d.Directory._packet(d.TICKET_REQUEST, cookie, body).ljust(1200, b"\0"), ADDR)
        packet = self.sock.sent[-1]
        self.assertEqual((packet[5], packet[14]), (d.TICKET, d.TIME_SAVED))
        ms, nonce, mac = packet[16:16 + packet[15]].decode().split(".")
        message = "\n".join(("specii-ticket", ms, nonce, "ab" * 16, "tsukuba", "car")).encode()
        self.assertEqual(mac, d.hmac.new(b"k", message, d.hashlib.sha256).digest()[:16].hex())
        self.assertLess(abs(int(ms) / 1000 - d.time.time()), 5)
        self.assertNotEqual(d.make_ticket("a", "b", "c", 1).split(".")[1], d.make_ticket("a", "b", "c", 1).split(".")[1])
        d.SCORES_KEY = ""
        self.directory.handle(self.sock, d.Directory._packet(d.TICKET_REQUEST, cookie, body).ljust(1200, b"\0"), ADDR)
        self.assertEqual(self.sock.sent[-1][14], d.TIME_UNAVAILABLE)


if __name__ == "__main__":
    unittest.main()
