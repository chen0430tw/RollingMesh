"""Exercise native Winsock executables as separate processes, not mock sockets."""
import argparse
import json
import queue
import re
import socket
import struct
import subprocess
import threading
import time
import unittest
from pathlib import Path

SERVER = None
CLIENT = None
EVIDENCE = None
MAGIC = 0x524D4554


def frame(kind, sequence, payload=b"", version=1, length=None):
    return struct.pack("!IHHII", MAGIC, version, kind, sequence, len(payload) if length is None else length) + payload


def exact(sock, length):
    chunks = bytearray()
    while len(chunks) < length:
        chunk = sock.recv(length - len(chunks))
        if not chunk:
            raise RuntimeError("unexpected EOF")
        chunks.extend(chunk)
    return bytes(chunks)


def receive(sock):
    magic, version, kind, seq, length = struct.unpack("!IHHII", exact(sock, 16))
    if magic != MAGIC or version != 1 or length > 65536:
        raise RuntimeError("invalid native server response")
    return kind, seq, exact(sock, length)


class NativeServer:
    def __init__(self, sessions=1, timeout=2000):
        self.lines, self.events = [], queue.Queue()
        self.process = subprocess.Popen([str(SERVER), "--port=0", f"--sessions={sessions}", f"--timeout-ms={timeout}"],
                                        stdout=subprocess.PIPE, stderr=subprocess.STDOUT, text=True, encoding="utf-8",
                                        creationflags=getattr(subprocess, "CREATE_NO_WINDOW", 0))
        def read():
            try:
                for line in self.process.stdout:
                    self.lines.append(line.rstrip())
                    self.events.put(line)
            finally:
                self.events.put(None)
        self.thread = threading.Thread(target=read, daemon=True)
        self.thread.start()
        first = self.events.get(timeout=5)
        match = re.search(r"LISTEN address=127\.0\.0\.1 port=(\d+)", first or "")
        if not match:
            self.close()
            raise RuntimeError("native listener failed: " + str(first))
        self.port = int(match[1])

    def finish(self, expected=0):
        code = self.process.wait(timeout=8)
        self.thread.join(2)
        if code != expected:
            raise AssertionError(f"server exit={code}, expected={expected}: {self.lines[-5:]}")
        return "\n".join(self.lines)

    def close(self):
        if self.process.poll() is None:
            self.process.terminate()
            self.process.wait(timeout=5)
        self.thread.join(2)
        self.process.stdout.close()


class Tests(unittest.TestCase):
    def server(self, **kwargs):
        result = NativeServer(**kwargs)
        self.addCleanup(result.close)
        return result

    def client(self, server, *args, input=None):
        return subprocess.run([str(CLIENT), "--connect=127.0.0.1", f"--port={server.port}",
                               "--timeout-ms=2000", *args], input=input, capture_output=True,
                              text=True, encoding="utf-8", timeout=8,
                              creationflags=getattr(subprocess, "CREATE_NO_WINDOW", 0))

    def connect(self, server):
        peer = socket.create_connection(("127.0.0.1", server.port), timeout=2)
        self.addCleanup(peer.close)
        return peer

    def hello(self, peer):
        peer.sendall(frame(1, 0, b"RME/1"))
        self.assertEqual(receive(peer), (2, 0, b"RME server connected"))

    def goodbye(self, peer, sequence):
        peer.sendall(frame(5, sequence))
        self.assertEqual(receive(peer), (5, sequence, b""))
        peer.shutdown(socket.SHUT_WR)
        self.assertEqual(peer.recv(1), b"")

    def test_native_client_server_unicode_reconnect(self):
        server = self.server(sessions=2)
        clients = []
        for message in ("RME 两端联机你好", "second connection"):
            result = self.client(server, f"--message={message}", "--count=5")
            self.assertEqual(result.returncode, 0, result.stderr + result.stdout)
            self.assertEqual(result.stdout.count("REPLY seq="), 5)
            self.assertIn(message, result.stdout)
            self.assertIn("CLOSED messages=5 graceful=1", result.stdout)
            clients.append(result.stdout)
        log = server.finish()
        self.assertEqual(log.count("graceful=1"), 2)
        if EVIDENCE:
            EVIDENCE.mkdir(parents=True, exist_ok=True)
            (EVIDENCE / "server.log").write_text(log + "\n", encoding="utf-8")
            for i, text in enumerate(clients):
                (EVIDENCE / f"client-{i+1}.log").write_text(text, encoding="utf-8")

    def test_interactive_stdin_and_empty_message(self):
        server = self.server()
        result = self.client(server, "--interactive", input="\nhello\n/quit\n")
        self.assertEqual(result.returncode, 0, result.stderr)
        self.assertIn('seq=1 bytes=0', result.stdout)
        self.assertIn('seq=2 bytes=5', result.stdout)
        server.finish()

    def test_fragmented_header_coalesced_frames_and_max_payload(self):
        server = self.server()
        peer = self.connect(server)
        for byte in frame(1, 0, b"RME/1"):
            peer.sendall(bytes([byte]))
        self.assertEqual(receive(peer), (2, 0, b"RME server connected"))
        # A full-sized binary message and the next frame in one TCP stream write.
        payload = bytes(range(256)) * 256
        peer.sendall(frame(3, 1, payload) + frame(3, 2, b"second"))
        self.assertEqual(receive(peer), (4, 1, payload))
        self.assertEqual(receive(peer), (4, 2, b"second"))
        self.goodbye(peer, 3)
        server.finish()

    def test_truncated_header_is_rejected(self):
        server = self.server()
        peer = self.connect(server)
        peer.sendall(frame(1, 0, b"RME/1")[:7])
        peer.shutdown(socket.SHUT_WR)
        self.assertIn("truncated TCP frame", server.finish(expected=1))

    def test_truncated_payload_is_rejected(self):
        server = self.server()
        peer = self.connect(server)
        peer.sendall(frame(1, 0, b"x", length=100))
        peer.shutdown(socket.SHUT_WR)
        self.assertIn("truncated TCP frame", server.finish(expected=1))

    def test_bad_version_oversize_and_sequence_are_rejected(self):
        for bad, reason in ((frame(1, 0, version=2), "magic/version"),
                            (frame(1, 0, length=65537), "65536"),
                            (frame(1, 1, b"RME/1"), "unexpected protocol response")):
            with self.subTest(reason=reason):
                server = self.server()
                self.connect(server).sendall(bad)
                self.assertIn(reason, server.finish(expected=1))

    def test_peer_disconnect_does_not_break_next_session(self):
        server = self.server(sessions=2)
        peer = self.connect(server)
        self.hello(peer)
        peer.close()
        result = self.client(server, "--message=still alive", "--count=1")
        self.assertEqual(result.returncode, 0, result.stderr)
        log = server.finish(expected=1)  # First session failed; second completed normally.
        self.assertIn("SESSION_ERROR session=1", log)
        self.assertIn("CLOSED session=2 messages=1 graceful=1", log)

    def test_silent_peer_and_listener_timeout(self):
        server = self.server(timeout=150)
        self.connect(server)
        self.assertIn("timed out", server.finish(expected=1))
        listener = self.server(timeout=150)
        self.assertIn("timed out", listener.finish(expected=1))

    def test_refused_connection_reports_winsock_error(self):
        with socket.socket(socket.AF_INET, socket.SOCK_STREAM) as reserved:
            reserved.bind(("127.0.0.1", 0))  # Bound but deliberately not listening.
            # Windows reports this refusal after ~2s on the tested machine;
            # a 500ms application deadline correctly expires before WSAECONNREFUSED.
            result = subprocess.run([str(CLIENT), f"--port={reserved.getsockname()[1]}", "--timeout-ms=4000"],
                                    capture_output=True, text=True, encoding="utf-8", timeout=5,
                                    creationflags=getattr(subprocess, "CREATE_NO_WINDOW", 0))
            self.assertNotEqual(result.returncode, 0)
            self.assertIn("10061", result.stderr)


if __name__ == "__main__":
    parser = argparse.ArgumentParser()
    parser.add_argument("--server", required=True, type=Path)
    parser.add_argument("--client", required=True, type=Path)
    parser.add_argument("--evidence", type=Path)
    args, rest = parser.parse_known_args()
    SERVER, CLIENT, EVIDENCE = args.server.resolve(), args.client.resolve(), args.evidence
    unittest.main(argv=[__file__, *rest])
