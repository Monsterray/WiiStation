"""Host test of wii_lab.ask_stop (no Wii): python -m unittest tests/wii_lab_stop_test.py

The lab stop request (Gamecube/lab_net.c, TCP 4301): a listener that answers OK means WiiStation will end the run and
send its results; nothing listening, or another answer, means the caller goes on to wait for HBC as before."""
import pathlib
import socket
import sys
import threading
import unittest

sys.path.insert(0, str(pathlib.Path(__file__).resolve().parents[1] / "scripts"))
import wii_lab  # noqa: E402


def serve(reply):
    srv = socket.socket()
    srv.bind(("127.0.0.1", 0))
    srv.listen(1)
    got = []

    def run():
        c, _ = srv.accept()
        got.append(c.recv(16))
        c.sendall(reply)
        c.close()
        srv.close()
    threading.Thread(target=run, daemon=True).start()
    return srv.getsockname()[1], got


class AskStop(unittest.TestCase):
    def test_ok(self):
        port, got = serve(b"OK\n")
        self.assertTrue(wii_lab.ask_stop("127.0.0.1", port, 2))
        self.assertEqual(got, [b"STOP\n"])

    def test_other_answer(self):
        port, _ = serve(b"ALIVE\n")
        self.assertFalse(wii_lab.ask_stop("127.0.0.1", port, 2))

    def test_nothing_listens(self):
        s = socket.socket()
        s.bind(("127.0.0.1", 0))
        port = s.getsockname()[1]
        s.close()
        self.assertFalse(wii_lab.ask_stop("127.0.0.1", port, 1))


if __name__ == "__main__":
    unittest.main()
