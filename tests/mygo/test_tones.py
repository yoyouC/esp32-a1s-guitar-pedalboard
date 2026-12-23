"""Lock OD1 and Amp to the original board exports, without any private cab content."""
import hashlib
import json
import struct
from pathlib import Path

expected = json.loads(Path(__file__).with_name("drive_amp_sha256.json").read_text())
files = sorted(Path("presets/mygo").glob("*.json"))
assert len(files) == 10 and set(expected) == {p.stem for p in files}
wires = {}
for file in files:
    blob = bytes.fromhex(json.loads(file.read_text())["blob"])
    slots, pos = [], 20
    for _ in range(10):
        end = blob.index(0, pos)
        key = blob[pos:end].decode("ascii")
        enabled, n = struct.unpack_from("BB", blob, end+1)
        opt = end + 3 + n*4
        slots.append((key, enabled, blob[pos:opt]))
        pos = opt
    assert pos == len(blob)
    od, od2, amp, cab = slots[2:6]
    assert hashlib.sha256(od[2]+amp[2]).hexdigest() == expected[file.stem], file.name
    assert amp[1] and not od2[1] and not cab[1]
    assert od2[0] == ("ehx_soul_food" if file.stem.startswith("Anon-") else "hizumi")
    assert not cab[0].startswith("tf_")
    for key, enabled, _ in (od, amp):
        if enabled:
            wires[key] = wires.get(key, 0)+1
assert wires == {"ehx_soul_food": 3, "hizumi": 3, "laney_vc30_clean": 4,
                 "laney_vc30_drive": 2, "supro": 4}
print("PASS ten original OD1 + Amp identities, flags and FP32 parameters, OD2 and Cab bypass")
