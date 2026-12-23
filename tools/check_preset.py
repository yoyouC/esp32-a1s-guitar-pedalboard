"""Read-only preflight of MYGO v1 files. Never writes a preset or opens a serial port."""
import argparse
import json
import math
import struct
import sys
import zlib
from pathlib import Path

ROOT = Path(__file__).resolve().parents[1]
catalog = json.loads((ROOT / "docs/controls/catalog.json").read_text())
absent = json.loads((ROOT / "placeholders/models.json").read_text())


def inspect(file):
    return inspect_document(json.loads(file.read_text(encoding="utf-8")))


def inspect_document(obj):
    if not isinstance(obj, dict):
        raise ValueError("Expected an object")
    raw = bytes.fromhex(obj["blob"])
    if (obj["format"] != "mygo-preset-v1" or not 20 <= len(raw) <= 400 or raw[0] != 1
            or zlib.crc32(raw) != obj["crc32"]):
        raise ValueError("Invalid v1 header or CRC32")
    errors = []
    pos = 20
    for slot in catalog["slots"]:
        end = raw.index(0, pos)
        key = raw[pos:end].decode("ascii")
        if end + 3 > len(raw):
            raise ValueError("Incomplete slot header")
        enabled, count = struct.unpack_from("BB", raw, end+1)
        pos = end+3
        if pos + 4*count > len(raw):
            raise ValueError("Incomplete parameter list")
        values = struct.unpack_from(f"<{count}f", raw, pos)
        pos += 4*count
        if enabled not in (0, 1) or not all(map(math.isfinite, values)):
            raise ValueError("Invalid enable flag or value")
        prefix = f"{slot['label']} {key}"
        if key not in slot["modelKeys"]:
            alternate = absent.get(key, {}).get("try_instead")
            state = "开启" if enabled else "旁路"
            hint = f"可试 {alternate}" if alternate else "请另选同类模型"
            errors.append(f"{prefix}（{state}）未提供。{hint}，需自行重新调音。")
            continue
        model = catalog["models"][key]
        controls = model["controls"]
        if len(controls) != count:
            raise ValueError(prefix + " parameter count mismatch")
        for ctl, value in zip(controls, values):
            if (not ctl["min"] <= value <= ctl["max"]
                    or (ctl["type"] in ("integer", "enum") and not value.is_integer())):
                raise ValueError(prefix + " parameter out of range")
        if "regions" in model and not any(
            all(lo <= value <= hi for (lo, hi), value in zip(region, values, strict=True))
            for region in model["regions"]
        ):
            raise ValueError(prefix + " unsupported control combination")
    if pos != len(raw):
        raise ValueError("Unexpected trailing data")
    return errors


if __name__ == "__main__":
    parser = argparse.ArgumentParser(description=__doc__)
    parser.add_argument("files", type=Path, nargs="+")
    bad = False
    for f in parser.parse_args().files:
        try:
            missing = inspect(f)
        except (OSError, TypeError, ValueError, KeyError, struct.error) as e:
            missing = [str(e)]
        print(f.name, *missing or ["型号和参数检查通过"], sep="\n  ")
        bad |= bool(missing)
    sys.exit(int(bad))
