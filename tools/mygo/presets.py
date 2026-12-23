"""Manage the MyGO preset bank through USB, with no automatic retries of writes."""

import argparse
import json
import sys
import zlib
from pathlib import Path

import serial

sys.path.insert(0, str(Path(__file__).resolve().parents[2] / "tests/hardware"))
sys.path.insert(0, str(Path(__file__).resolve().parents[1]))
from check_preset import inspect_document  # noqa: E402
from probe_serial import Probe  # noqa: E402

FORMAT = "mygo-preset-v1"


def arguments(argv):
    parser = argparse.ArgumentParser(description=__doc__)
    parser.add_argument("--port", required=True)
    parser.add_argument("--baud", type=int, choices=(115200, 921600), default=115200)
    commands = parser.add_subparsers(dest="command", required=True)
    commands.add_parser("list")
    commands.add_parser("get").add_argument("id", type=int, nargs="?")
    for command in ("load", "save", "rename", "delete", "export", "create", "import"):
        p = commands.add_parser(command)
        if command not in ("create", "import"):
            p.add_argument("id", type=int)
        if command in ("create", "rename"):
            p.add_argument("name")
        if command in ("export", "import"):
            p.add_argument("file", type=Path)
        if command == "load":
            p.add_argument("--discard", action="store_true", help="Drop unsaved changes")
        if command == "import":
            p.add_argument("--replace", dest="id", type=int, help="Overwrite an inactive preset")
    return parser.parse_args(argv)


def execute(probe, args):
    command = args.command
    fields = {
        k: v for k, v in vars(args).items() if k in ("id", "name", "discard") and v is not None
    }
    if command == "import":
        document = json.loads(args.file.read_text(encoding="utf-8"))
        if not isinstance(document, dict) or document.get("format") != FORMAT:
            raise ValueError("Unsupported preset format")
        blob = bytes.fromhex(document["blob"])
        if not 20 <= len(blob) <= 512 or zlib.crc32(blob) != document["crc32"]:
            raise ValueError("Invalid preset size or CRC32")
        missing = inspect_document(document)
        if missing:
            raise ValueError("\n".join(missing))
        fields.update(blob=blob.hex(), crc32=document["crc32"])
    if command not in ("list", "get", "export"):
        state = probe.data("preset.list")
        fields.update(boot_id=state["boot_id"], revision=state["revision"])
    if len(json.dumps(dict(version=1, request_id=2, op="preset." + command, **fields))) > 1024:
        raise ValueError("Preset exceeds the USB frame limit")
    result = probe.data("preset." + command, **fields)
    if command == "export":
        blob, crc = result.pop("blob"), result.pop("crc32")
        if zlib.crc32(bytes.fromhex(blob)) != crc:
            raise ValueError("Device CRC32 mismatch")
        with args.file.open("x", encoding="utf-8") as output:
            json.dump(dict(format=FORMAT, blob=blob, crc32=crc), output, indent=2)
            output.write("\n")
    return result


def main():
    args = arguments(sys.argv[1:])
    port = serial.Serial(None, args.baud, timeout=1, write_timeout=2, exclusive=True)
    port.dtr = port.rts = False
    port.port = args.port
    with port:
        result = execute(Probe(port), args)
        print(json.dumps(result, ensure_ascii=False, indent=2))


if __name__ == "__main__":
    try:
        main()
    except (OSError, KeyError, ValueError, TypeError, RuntimeError) as exc:
        sys.exit(f"Preset operation failed: {exc}")
