"""Exercise USB commands, menu actions and simulated power loss against the C implementation."""

import json
import os
import pty
import struct
import subprocess
import sys
import tempfile
import tty
import zlib
from pathlib import Path

sys.path.insert(0, str(Path(__file__).resolve().parents[2] / "tools/mygo"))
import presets  # noqa: E402


class Board:
    def __init__(self, proc):
        self.proc = proc
        self.probe = presets.Probe(self)

    def write(self, data):
        assert len(data) <= 1025
        self.proc.stdin.write(data)
        self.proc.stdin.flush()

    def readline(self):
        line = self.proc.stdout.readline()
        assert line.startswith(b"@pedal ") and len(line) < 8192, line
        return line

    def simulate(self, command):
        self.write((command + "\n").encode())

    def cli(self, *args):
        return presets.execute(self.probe, presets.arguments(["--port", "mock", *args]))

    def request(self, op, status=200, **extra):
        if op not in ("list", "get", "export"):
            state = self.cli("list")
            extra.setdefault("boot_id", state["boot_id"])
            extra.setdefault("revision", state["revision"])
        reply = self.probe.rpc("preset." + op, **extra)
        assert reply.get("status", 200) == status, reply
        assert reply["ok"] == (status == 200)
        return reply.get("data")


def mygo_bank(b):
    files = sorted(Path("presets/mygo").glob("*.json"))
    assert len(files) == 10
    for i, file in enumerate(files, start=11):
        assert b.cli("import", str(file))["id"] == i
    b.simulate("restart")
    for i, file in enumerate(files, start=11):
        saved = json.loads(file.read_text())
        b.cli("load", str(i))
        assert b.cli("list")["current"] == i
        assert b.request("export", id=i)["blob"] == saved["blob"]
        blob = bytes.fromhex(saved["blob"])
        amp = b"laney_vc30_clean"
        if amp in blob:
            # Change Bright to Dark without moving Treble into the legal range.
            raw = bytearray(blob)
            pos = raw.index(amp) + len(amp) + 3
            struct.pack_into("<4f", raw, pos, .5, .25, .5, 0)
            b.request("import", 400, blob=raw.hex(), crc32=zlib.crc32(raw))
    b.cli("load", "1")
    for i in range(20, 10, -1):
        b.cli("delete", str(i))
    assert len(b.cli("list")["presets"]) == 10
    print("PASS ten MYGO imports, reboot, recall, byte-for-byte exports and VC30 checks")


def run(b, folder):
    info = b.cli("list")
    assert len(info["presets"]) == 10 and info["current"] == 1 and info["writable"]
    assert len(info["characters"]) == 52 and info["capacity"] == 32
    fixtures = sorted(Path("presets").glob("*.json"))
    assert len(fixtures) == 9
    for file in fixtures:
        saved = json.loads(file.read_text())
        target = next(r for r in info["presets"] if r["name"] == file.stem.replace("-", " "))
        assert b.request("export", id=target["id"])["blob"] == saved["blob"]
        blob = bytes.fromhex(saved["blob"])
        assert zlib.crc32(blob) == saved["crc32"]
        # Reject a missing cabinet even when its stored state is bypassed.
        if file.stem == "Soft-OD":
            assert b"open_1x12" in blob
            bad = blob.replace(b"open_1x12", b"tf_dc30_u87")
            b.request("import", 400, blob=bad.hex(), crc32=zlib.crc32(bad))
            assert len(b.cli("list")["presets"]) == 10
    b.request("save", 403, id=1)
    b.request("rename", 403, id=1, name="迷星叫")
    b.request("delete", 403, id=10)
    b.request("get", 404, id=0)
    b.request("get", 400, id=1.5)
    b.request("get", 400, id=True)
    b.request("load", 400, id=2, discard=1)
    assert info["ascii_name_max"] == 9
    assert all(p["name"].isascii() for p in info["presets"])
    for invalid in ("", " ", " Lead", "Lead ", "0123456789", "A\nB", "A!B", "A音", "迷星A"):
        b.request("create", 400, name=invalid)
    assert b.cli("create", "Palm Mute")["current"] == 11
    b.cli("rename", "11", "A-1")
    assert b.cli("get")["name"] == "A-1"
    record = bytes.fromhex(b.request("export", id=11)["blob"])
    assert record[1:11] == b"A-1" + bytes(7)
    b.simulate("restart")
    assert b.cli("get", "11")["name"] == "A-1"
    b.cli("delete", "11")
    old = record[:1] + "初始化".encode() + record[10:]
    b.request("import", blob=old.hex(), crc32=zlib.crc32(old))
    assert b.cli("get", "11")["name"] == "初始化"
    b.cli("delete", "11")
    b.request("create", 400, name="迷星树")
    b.request("load", 409, boot_id=0, id=2)
    b.request("list", 400, unexpected=2)
    b.write(b'{"request_id":9,"version":1,"op":"preset.get","id":1,"id":2}\n')
    assert json.loads(b.readline()[7:])["status"] == 400
    b.simulate("tuner")
    b.request("load", 409, id=2)
    b.simulate("restart")
    b.request("load", 409, boot_id=info["boot_id"], id=2)
    b.simulate("recall_error")
    b.request("load", 503, id=2)
    assert b.cli("list")["current"] == 1
    b.simulate("recall_error")
    start = b.cli("list")
    b.simulate("toggle")
    b.request("load", 409, id=2, revision=start["revision"], discard=True)
    b.request("load", 409, id=2)
    assert b.cli("get")["dirty"] and not b.cli("get", "1")["slots"][2]["enabled"]
    b.cli("load", "2", "--discard")
    b.simulate("toggle")
    live = b.cli("get")["slots"]
    assert len(live) == 10
    b.request("save", 409, id=3)
    assert not b.cli("save", "2")["dirty"]
    b.simulate("restart")
    assert b.cli("get", "2")["slots"] == live
    b.cli("load", "2")
    assert b.cli("create", "迷星叫")["current"] == 11
    b.simulate("toggle")
    b.cli("rename", "11", "夜行星")
    assert b.cli("get")["dirty"] and b.cli("get", "11")["slots"] == live
    b.simulate("save")
    edited = b.cli("get")["slots"]
    assert edited != live and not b.cli("get")["dirty"]
    b.simulate("restart")
    assert b.cli("get", "11")["slots"] == edited
    assert b.cli("get", "11")["name"] == "夜行星"
    filename = str(folder / "tone.json")
    b.cli("export", "11", filename)
    b.cli("import", filename)
    original = b.request("export", id=11)
    assert b.request("export", id=12)["blob"] == original["blob"]
    b.cli("import", filename, "--replace", "3")
    assert b.cli("get", "3")["slots"] == edited
    blob = bytes.fromhex(original["blob"])
    b.request("import", 400, blob=blob.hex(), crc32=0)
    # Supply a valid CRC even for malformed records to reach the v1 decoder.
    first_flag = blob.index(b"\0", 20) + 1
    for value in (float("nan"), float("inf"), -100.0, -55.5):
        bad = bytearray(blob)
        struct.pack_into("<f", bad, first_flag + 2, value)
        b.request("import", 400, blob=bad.hex(), crc32=zlib.crc32(bad))
    for offset in (first_flag, first_flag + 1):
        bad = bytearray(blob)
        bad[offset] = 255
        b.request("import", 400, blob=bad.hex(), crc32=zlib.crc32(bad))
    for bad in (blob[1:], blob + b"x", blob[:1] + b"?" + blob[2:], blob[:20] + b"?" + blob[21:]):
        b.request("import", 400, blob=bad.hex(), crc32=zlib.crc32(bad))
    b.request("import", 403, id=1, blob=blob.hex(), crc32=original["crc32"])
    b.cli("load", "12")
    b.request("delete", 409, id=12)
    b.request("import", 409, id=12, blob=blob.hex(), crc32=original["crc32"])
    b.cli("rename", "12", "碧波鳴")
    moved = b.cli("delete", "11")
    assert moved["moved_from"] == 12 and moved["current"] == 11
    b.simulate("restart")
    assert b.cli("get", "11")["name"] == "碧波鳴"
    b.cli("delete", "11")
    for i in range(1, 11):
        row = b.request("export", id=i)
        assert b.request("import", blob=row["blob"], crc32=row["crc32"])["id"] == 10 + i
        assert b.request("export", id=i + 10)["blob"] == row["blob"]
    for i in range(21, 33):
        assert b.cli("create", "夜行星")["id"] == i
    b.request("create", 409, name="迷星叫")
    b.simulate("restart")
    assert len(b.cli("list")["presets"]) == 32
    for cut in range(4):
        last = len(b.cli("list")["presets"])
        tail = b.request("export", id=last)["blob"]
        b.simulate(f"fail {cut}")
        b.request("delete", 503, id=11)
        assert not b.cli("list")["writable"]
        b.simulate("restart")
        state = b.cli("list")
        assert state["writable"] and len(state["presets"]) == last - int(cut > 0)
        if cut:
            assert b.request("export", id=11)["blob"] == tail
    before = b.cli("get", "11")
    b.simulate("fail 0")
    b.request("rename", 503, id=11, name="迷星叫")
    assert b.cli("get", "11") == before
    b.simulate("bad")
    b.simulate("restart")
    assert not b.cli("list")["writable"]
    b.request("create", 503, name="迷星叫")


def serial_smoke(binary, folder):
    # The CLI opens the slave by name. No physical serial device is accessed.
    master, slave = pty.openpty()
    try:
        tty.setraw(slave)
        port = os.ttyname(slave)

        def cli(*args):
            out = subprocess.check_output(["./pedal", "preset", "--port", port, *args], timeout=8)
            return json.loads(out)

        with subprocess.Popen([binary], stdin=master, stdout=master) as board:
            try:
                backup = str(folder / "usb.json")
                assert len(cli("list")["presets"]) == 10
                cli("load", "2")
                original = cli("get")["slots"]
                cli("create", "夜行星")
                cli("save", "11")
                cli("rename", "11", "碧波鳴")
                cli("export", "11", backup)
                cli("import", backup)
                restored = cli("get", "12")
                assert restored["name"] == "碧波鳴" and restored["slots"] == original
                cli("delete", "12")
                assert len(cli("list")["presets"]) == 11
            finally:
                board.terminate()
    finally:
        os.close(master)
        os.close(slave)


if __name__ == "__main__":
    if not __debug__:
        sys.exit("Enable Python assertions")
    with (
        tempfile.TemporaryDirectory() as tmp,
        subprocess.Popen([sys.argv[1]], stdin=subprocess.PIPE, stdout=subprocess.PIPE) as process,
    ):
        serial_smoke(sys.argv[1], Path(tmp))
        board = Board(process)
        mygo_bank(board)
        run(board, Path(tmp))
        process.stdin.close()
        assert process.wait(timeout=5) == 0
    print(
        "PASS USB presets, panel interop, 32 slots, v1 round trips, interrupted writes and recovery"
    )
