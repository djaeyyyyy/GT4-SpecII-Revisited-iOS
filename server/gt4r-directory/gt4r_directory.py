#!/usr/bin/env python3
"""Public lobby directory plus read-only HTTP JSON API for GT4 SpecII Revisited."""

from __future__ import annotations

import hashlib
import hmac
import http.server
import json
import os
import secrets
import socket
import socketserver
import struct
import threading
import time
import urllib.error
import urllib.request
from urllib.parse import parse_qs, quote, urlparse

MAGIC = b"GT4D"
VERSION = 1
PUBLISH, WITHDRAW, BROWSE, ACK, LISTINGS, CHALLENGE, ERROR, SUBMIT_TIME, TIME_RESULT, TICKET_REQUEST, TICKET = range(1, 12)
# A best lap's answer: kept, not faster than the player's own, refused (the text says why), not taken now, or held for the
# website's administrators to look at.
TIME_SAVED, TIME_SLOWER, TIME_REFUSED, TIME_UNAVAILABLE, TIME_HELD = range(1, 6)
PORT = int(os.environ.get("GT4R_DIRECTORY_PORT", "47632"))
HTTP_HOST = os.environ.get("GT4R_API_HOST", "127.0.0.1")
HTTP_PORT = int(os.environ.get("GT4R_API_PORT", "8765"))
ALLOW_ORIGIN = os.environ.get("GT4R_API_ORIGIN", "https://gtmods.site")
TTL = 20.0
PAGE_SIZE = 8
MAX_LOBBIES = 2000
# The website's server on this machine, which keeps the best laps; without the key none are taken.
SCORES_URL = os.environ.get("GT4R_SCORES_URL", "http://127.0.0.1:8090/api/v1/specii/times")
SCORES_KEY = os.environ.get("GT4R_SCORES_KEY", "")
TIMES_PER_MINUTE = 20
TICKETS_PER_MINUTE = 20
MAX_LAPS = 200


def make_ticket(player: str, course: str, car: str, now: float) -> str:
    """A race ticket, asked for at a race's start: "<issued ms>.<nonce>.<mac>", signed with the scores key for this player,
    track and car (the website's SpecIITicket checks it). An upload needs one, used once and older than its laps."""
    ms, nonce = str(int(now * 1000)), secrets.token_hex(16)
    message = "\n".join(("specii-ticket", ms, nonce, player, course, car)).encode()
    return f"{ms}.{nonce}.{hmac.new(SCORES_KEY.encode(), message, hashlib.sha256).digest()[:16].hex()}"


def _string(value: str) -> bytes:
    raw = value.encode("utf-8", "replace")[:255]
    return bytes((len(raw),)) + raw


class Reader:
    def __init__(self, body: bytes):
        self.body, self.pos = body, 0

    def take(self, n: int) -> bytes:
        if n < 0 or self.pos + n > len(self.body):
            raise ValueError("truncated packet")
        out = self.body[self.pos:self.pos+n]
        self.pos += n
        return out

    def u8(self) -> int:
        return self.take(1)[0]

    def u32(self) -> int:
        return struct.unpack("<I", self.take(4))[0]

    def u16(self) -> int:
        return struct.unpack("<H", self.take(2))[0]

    def string(self, maximum: int = 255) -> str:
        n = self.u8()
        if n > maximum:
            raise ValueError("string too long")
        return self.take(n).decode("utf-8", "replace")


def post_time(entry: dict) -> tuple[int, int, str]:
    """Hands a best lap to the website: the answer's kind, the time's place on its track (0: none) and a text."""
    request = urllib.request.Request(SCORES_URL, json.dumps(entry).encode(), method="POST", headers={
        "Content-Type": "application/json", "X-SpecII-Key": SCORES_KEY})
    try:
        with urllib.request.urlopen(request, timeout=3) as response:
            answer = json.load(response)
        if answer.get("held"):
            return TIME_HELD, 0, ""
        return (TIME_SAVED if answer["saved"] else TIME_SLOWER), min(int(answer["rank"]), 65535), ""
    except urllib.error.HTTPError as e:
        if e.code in (400, 422):
            try:
                return TIME_REFUSED, 0, str(json.load(e)["error"])
            except (ValueError, KeyError, TypeError):
                return TIME_REFUSED, 0, "The time was refused"
    except (OSError, ValueError, KeyError, TypeError):
        pass
    return TIME_UNAVAILABLE, 0, "The scoreboard is not available now"


class Directory:
    def __init__(self):
        self.lock = threading.RLock()
        self.rows: dict[tuple[str, str], dict] = {}
        self.secret = secrets.token_bytes(32)
        self.rate: dict[str, tuple[float, int]] = {}
        self.times_rate: dict[str, tuple[float, int]] = {}
        self.tickets_rate: dict[str, tuple[float, int]] = {}
        self.posting = threading.BoundedSemaphore(4)  # best laps on their way to the website at once

    @staticmethod
    def _host(addr) -> str:
        return addr[0]

    def _cookie(self, addr, bucket: int) -> int:
        payload = (self._host(addr) + ":" + str(addr[1]) + ":" + str(bucket)).encode()
        return int.from_bytes(hmac.new(self.secret, payload, hashlib.sha256).digest()[:8], "little")

    def _valid_cookie(self, addr, cookie: int) -> bool:
        bucket = int(time.time() // 30)
        return any(hmac.compare_digest(struct.pack("<Q", cookie), struct.pack("<Q", self._cookie(addr, b)))
                   for b in (bucket, bucket - 1))

    @staticmethod
    def _packet(kind: int, cookie: int, body: bytes = b"") -> bytes:
        return MAGIC + bytes((VERSION, kind)) + struct.pack("<Q", cookie) + body

    def _reply(self, sock, addr, kind: int, cookie: int, body: bytes = b""):
        sock.sendto(self._packet(kind, cookie, body), addr)

    def _limited(self, addr) -> bool:
        key = self._host(addr)
        now = time.monotonic()
        then, count = self.rate.get(key, (now, 0))
        if now - then >= 1:
            then, count = now, 0
        count += 1
        self.rate[key] = (then, count)
        if len(self.rate) > 8192:
            self.rate = {k: v for k, v in self.rate.items() if now - v[0] < 60}
        return count > 30

    def _counted(self, table: str, limit: int, addr) -> bool:
        """Counts one more from the address in a minute's table; true when the minute already had `limit`."""
        key, now = self._host(addr), time.monotonic()
        with self.lock:
            rows = getattr(self, table)
            then, count = rows.get(key, (now, 0))
            if now - then >= 60:
                then, count = now, 0
            rows[key] = (then, count + 1)
            if len(rows) > 8192:
                setattr(self, table, {k: v for k, v in rows.items() if now - v[0] < 60})
        return count >= limit

    def _times_limited(self, addr) -> bool:
        return self._counted("times_rate", TIMES_PER_MINUTE, addr)

    def _submit_time(self, r: Reader, addr) -> tuple[int, int, str]:
        entry = {"player": r.string(32), "name": r.string(16),  # (as signed: the website trims it)
                 "disc": r.string(80), "course": r.string(40),
                 "car": r.string(64), "time_ms": r.u32(), "version": r.string(40), "ticket": r.string(100)}
        count = r.u8()
        if count > MAX_LAPS:
            raise ValueError("too many laps")
        entry["laps"] = [r.u32() for _ in range(count)]
        entry["signature"] = r.string(64)
        entry["tune"] = r.u8()
        if not SCORES_KEY:
            return TIME_UNAVAILABLE, 0, "The scoreboard is not available now"
        if self._times_limited(addr):
            return TIME_UNAVAILABLE, 0, "Too many times sent: try again in a minute"
        if not self.posting.acquire(blocking=False):
            return TIME_UNAVAILABLE, 0, "The scoreboard is busy: try again"
        try:
            return post_time(entry)
        finally:
            self.posting.release()

    def handle(self, sock, data: bytes, addr):
        if len(data) < 14 or data[:4] != MAGIC or data[4] != VERSION:
            return
        kind = data[5]
        cookie = struct.unpack("<Q", data[6:14])[0]
        if kind not in (PUBLISH, WITHDRAW, BROWSE, SUBMIT_TIME, TICKET_REQUEST):
            return
        if self._limited(addr):
            return
        if not self._valid_cookie(addr, cookie):
            challenge = self._cookie(addr, int(time.time() // 30))
            self._reply(sock, addr, CHALLENGE, challenge, bytes((kind,)))
            return
        try:
            r = Reader(data[14:])
            if kind == PUBLISH:
                relay = r.string(96).strip().lower()
                code = r.string(16).strip().upper()
                name = r.string(32).strip()
                disc = r.string(80).strip()
                track = r.string(80).strip()
                track_name = r.string(96).strip()
                count = r.u8()
                if count < 1 or count > 16:
                    raise ValueError("invalid player count")
                players = []
                for _ in range(count):
                    players.append({"name": r.string(32).strip(), "position": r.u8(), "lap": r.u8()})
                limit = r.u8()
                racing = bool(r.u8())
                if not relay or len(code) < 4 or len(code) > 16 or not disc or not 2 <= limit <= 16:
                    raise ValueError("invalid lobby")
                key = (relay, code)
                now = time.time()
                with self.lock:
                    old = self.rows.get(key)
                    if old and now - old["updated"] < TTL and old["owner"] != self._host(addr):
                        self._reply(sock, addr, ERROR, cookie, _string("Lobby code is already listed"))
                        return
                    self.rows[key] = {
                        "relay": relay, "code": code, "name": name or "Lobby", "disc": disc,
                        "track": track, "track_name": track_name, "players": players,
                        "player_limit": limit, "racing": racing, "owner": self._host(addr), "updated": now,
                    }
                    if len(self.rows) > MAX_LOBBIES:
                        oldest = min(self.rows, key=lambda k: self.rows[k]["updated"])
                        self.rows.pop(oldest, None)
                self._reply(sock, addr, ACK, cookie)
            elif kind == TICKET_REQUEST:
                player, course, car = r.string(32), r.string(40), r.string(64)
                if not SCORES_KEY or self._counted("tickets_rate", TICKETS_PER_MINUTE, addr):
                    self._reply(sock, addr, TICKET, cookie, bytes((TIME_UNAVAILABLE,)) + _string(""))
                else:
                    self._reply(sock, addr, TICKET, cookie, bytes((TIME_SAVED,)) + _string(make_ticket(player, course, car, time.time())))
            elif kind == SUBMIT_TIME:
                status, rank, text = self._submit_time(r, addr)
                self._reply(sock, addr, TIME_RESULT, cookie, struct.pack("<BH", status, rank) + _string(text[:120]))
            elif kind == WITHDRAW:
                relay, code = r.string(96).strip().lower(), r.string(16).strip().upper()
                with self.lock:
                    old = self.rows.get((relay, code))
                    if old and old["owner"] == self._host(addr):
                        self.rows.pop((relay, code), None)
                self._reply(sock, addr, ACK, cookie)
            else:
                relay, disc, offset = r.string(96).strip().lower(), r.string(80).strip(), r.u16()
                with self.lock:
                    now = time.time()
                    self.rows = {k: v for k, v in self.rows.items() if now - v["updated"] < TTL}
                    rows = [v for v in self.rows.values() if (not relay or v["relay"] == relay) and
                            (not disc or v["disc"] == disc)]
                rows.sort(key=lambda x: (x["racing"], x["name"].casefold(), x["code"]))
                total = len(rows)
                page = rows[offset:offset + PAGE_SIZE]
                body = bytearray(struct.pack("<HHB", min(total, 65535), min(offset, 65535), len(page)))
                actual = 0
                for row in page:
                    encoded = (_string(row["relay"][:64]) + _string(row["code"][:16]) + _string(row["name"][:32]) +
                               _string(row["track"][:40]) + _string(row["track_name"][:50]) +
                               bytes((len(row["players"]), row["player_limit"], int(row["racing"]))))
                    # Keep UDP replies below the game's 1400-byte receive buffer.
                    if len(body) + len(encoded) + 14 > 1300:
                        break
                    body += encoded
                    actual += 1
                body[4] = actual
                self._reply(sock, addr, LISTINGS, cookie, bytes(body))
        except (ValueError, IndexError, struct.error):
            self._reply(sock, addr, ERROR, cookie, _string("Invalid directory request"))

    def snapshot(self, query: dict) -> dict:
        relay = query.get("relay", [""])[0].strip().lower()
        disc = query.get("disc", [""])[0].strip()
        try:
            offset = max(0, int(query.get("offset", ["0"])[0]))
            limit = min(PAGE_SIZE, max(1, int(query.get("limit", [str(PAGE_SIZE)])[0])))
        except ValueError:
            offset, limit = 0, PAGE_SIZE
        with self.lock:
            now = time.time()
            self.rows = {k: v for k, v in self.rows.items() if now - v["updated"] < TTL}
            rows = [dict(v) for v in self.rows.values() if (not relay or v["relay"] == relay) and
                    (not disc or v["disc"] == disc)]
        rows.sort(key=lambda x: (x["racing"], x["name"].casefold(), x["code"]))
        total = len(rows)
        public = [{k: v for k, v in row.items() if k not in ("owner", "updated", "players")} | {
            "players": [{"name": p["name"], "position": p["position"] or None, "lap": p["lap"] or None}
                        for p in row["players"]],
            "player_count": len(row["players"]), "game": "GT4 SpecII Revisited",
            "join_link": "gt4specii://join/" + row["code"] + "?server=" + quote(row["relay"], safe="")}
                  for row in rows[offset:offset+limit]]
        return {"game": "GT4 SpecII Revisited", "lobby_count": total,
                "player_count": sum(len(row["players"]) for row in rows),
                "offset": offset, "limit": limit, "lobbies": public}


directory = Directory()


class UdpServer(socketserver.ThreadingMixIn, socketserver.UDPServer):
    allow_reuse_address = True
    daemon_threads = True
    address_family = socket.AF_INET6

    def server_bind(self):
        if self.address_family == socket.AF_INET6:
            self.socket.setsockopt(socket.IPPROTO_IPV6, socket.IPV6_V6ONLY, 0)
        super().server_bind()

    def __init__(self, address, handler):
        super().__init__(address, handler)


class UdpHandler(socketserver.BaseRequestHandler):
    def handle(self):
        data, sock = self.request
        directory.handle(sock, data, self.client_address)


class HttpHandler(http.server.BaseHTTPRequestHandler):
    server_version = "GT4RDirectory/1"

    def log_message(self, fmt, *args):
        return

    def do_OPTIONS(self):
        self.send_response(204)
        self.send_header("Access-Control-Allow-Origin", ALLOW_ORIGIN)
        self.send_header("Access-Control-Allow-Methods", "GET, OPTIONS")
        self.send_header("Access-Control-Allow-Headers", "Content-Type")
        self.send_header("Access-Control-Max-Age", "600")
        self.end_headers()

    def do_GET(self):
        parsed = urlparse(self.path)
        if parsed.path == "/healthz":
            payload = {"ok": True, "service": "gt4r-directory"}
        elif parsed.path in ("/api/v1/lobbies", "/api/v1/stats"):
            payload = directory.snapshot(parse_qs(parsed.query))
            if parsed.path.endswith("/stats"):
                payload = {k: payload[k] for k in ("game", "lobby_count", "player_count")}
        else:
            self.send_error(404)
            return
        body = json.dumps(payload, ensure_ascii=False, separators=(",", ":")).encode()
        self.send_response(200)
        self.send_header("Content-Type", "application/json; charset=utf-8")
        self.send_header("Content-Length", str(len(body)))
        self.send_header("Cache-Control", "no-store")
        self.send_header("Access-Control-Allow-Origin", ALLOW_ORIGIN)
        self.end_headers()
        self.wfile.write(body)


def main():
    try:
        udp = UdpServer(("::", PORT), UdpHandler)
    except OSError:
        UdpServer.address_family = socket.AF_INET
        udp = UdpServer(("0.0.0.0", PORT), UdpHandler)
    threading.Thread(target=udp.serve_forever, daemon=True).start()
    server = http.server.ThreadingHTTPServer((HTTP_HOST, HTTP_PORT), HttpHandler)
    print(f"directory UDP :{PORT}; website API http://{HTTP_HOST}:{HTTP_PORT}/api/v1/stats", flush=True)
    try:
        server.serve_forever()
    finally:
        server.shutdown()
        udp.shutdown()
        udp.server_close()


if __name__ == "__main__":
    main()
