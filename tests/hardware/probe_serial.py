"""Exclusive serial protocol probe. Run only with the USB web bridge stopped."""

import argparse
import json
import time
from pathlib import Path

import serial


class Probe:
    def __init__(self, port):
        self.port = port
        self.request_id = 0

    def rpc(self, op, **fields):
        self.request_id += 1
        request = {"version": 1, "request_id": self.request_id, "op": op, **fields}
        self.port.write((json.dumps(request) + "\n").encode())
        end = time.monotonic() + 3
        while time.monotonic() < end:
            line = self.port.readline()
            marker = line.find(b"@pedal ")
            if marker >= 0:
                try:
                    reply = json.loads(line[marker + 7 :])
                except ValueError:
                    continue
                if reply.get("version") == 1 and reply.get("request_id") == self.request_id:
                    return reply
        raise RuntimeError(f"No reply to {op}")

    def data(self, op, **fields):
        reply = self.rpc(op, **fields)
        if not reply.get("ok"):
            raise RuntimeError(reply)
        return reply["data"]

    def await_revision(self, revision, boot):
        end = time.monotonic() + 2
        while time.monotonic() < end:
            state = self.data("audio")
            if state["boot_id"] != boot or state["fault"]:
                raise RuntimeError(state)
            if state["applied_revision"] == revision:
                return state
            time.sleep(0.05)
        raise RuntimeError("Revision not applied")


def check(condition, message):
    if not condition:
        raise RuntimeError(message)


def main():
    parser = argparse.ArgumentParser(description=__doc__)
    parser.add_argument("--port", required=True)
    parser.add_argument("--report", type=Path)
    parser.add_argument("--expect-default", action="store_true")
    args = parser.parse_args()
    device = serial.Serial(
        port=None, baudrate=921600, timeout=0.15, write_timeout=0.5, exclusive=True
    )
    device.dtr = False
    device.rts = False
    device.port = args.port
    device.open()
    try:
        time.sleep(1.5)
        device.reset_input_buffer()
        probe = Probe(device)
        state = probe.data("audio")
        status = probe.data("status")
        print(json.dumps({"audio": state, "status": status}, indent=2))
        check(state["ready"] and not state["fault"], "Device not ready")
        check(status["target_vector_passed"], "Target DSP vector failed")
        boot = state["boot_id"]
        expected = {"input": "left", "input_gain_db": 0, "output_volume_db": -30, "muted": True}
        capabilities = probe.data("capabilities")
        available = [slot["id"] for slot in capabilities["slots"] if slot["available"]]
        has_od2 = "overdrive2" in available
        has_chorus = "chorus" in available
        m6 = available == [
            "noise_gate",
            "compressor",
            "overdrive",
            *(["overdrive2"] if has_od2 else []),
            "amp",
            "cab",
            "eq",
            *(["chorus"] if has_chorus else []),
            "delay",
            "reverb",
        ]
        m5 = (
            available == ["noise_gate", "compressor", "overdrive", "amp", "eq", "delay", "reverb"]
            or m6
        )
        m4 = available == ["noise_gate", "compressor", "overdrive", "eq", "delay", "reverb"] or m5
        m3 = available == ["noise_gate", "compressor", "overdrive", "eq"] or m4
        m2 = available == ["noise_gate", "compressor", "overdrive"] or m3
        m1 = available == ["noise_gate", "compressor"] or m2
        if m1:
            expected.update(
                noise_gate={"enabled": False, "threshold_dbfs": -55, "model": "gate_v1"},
                compressor={"enabled": False, "model": "compressor_v1"},
            )
        if m2:
            expected["overdrive"] = {"enabled": False, "model": "ts9"}
        if m5:
            expected["amp"] = {"enabled": False, "model": "bonder_amp"}
            slots = {slot["id"]: slot["models"] for slot in capabilities["slots"]}
            check(slots["overdrive"] == ["ts9", "ts808", "bb"], "Overdrive models mismatch")
            check(
                slots["amp"]
                in (
                    ["bonder_amp", "fender", "marshall_51", "marshall_35_lut"],
                    [
                        "bonder_amp",
                        "fender",
                        "marshall_51",
                        "marshall_35_lut",
                        "marshall_51_fp16pole",
                        "marshall_35_lut_fp16pole",
                    ],
                ),
                "Amp models mismatch",
            )
        if m6:
            expected["cab"] = {"enabled": False, "model": "fender_1x12"}
            check(
                slots["cab"] == ["fender_1x12", "vox_2x12", "marshall_4x12"], "Cab models mismatch"
            )
        if m3:
            expected["eq"] = {
                "enabled": False,
                "model": "eq_v1",
                "gains_db": dict.fromkeys(("80", "250", "800", "2500", "6000"), 0),
            }
            eq_caps = next(slot for slot in capabilities["slots"] if slot["id"] == "eq")
            check(eq_caps["bands_hz"] == [80, 250, 800, 2500, 6000], "EQ bands mismatch")
            check(
                eq_caps["gain_db"] == {"min": -12, "max": 12, "step": 1, "default": 0},
                "EQ gain range mismatch",
            )
        if has_od2:
            expected["overdrive2"] = dict(enabled=False, model="ts9")
            check(slots["overdrive2"] == slots["overdrive"], "OD2 models mismatch")
        if has_chorus:
            expected["chorus"] = dict(
                enabled=False, model="chorus_v1", rate_mhz=800, depth_pct=40, mix_pct=30
            )
        if m4:
            expected["delay"] = {
                "enabled": False,
                "model": "delay_v1",
                "time_ms": 250,
                "feedback_pct": 25,
                "mix_pct": 20,
            }
            expected["reverb"] = {
                "enabled": False,
                "model": "reverb_v1",
                "decay_ms": 1000,
                "mix_pct": 15,
            }
            for slot_id, fields in (
                (
                    "delay",
                    {
                        "time_ms": (20, 500, 250),
                        "feedback_pct": (0, 80, 25),
                        "mix_pct": (0, 50, 20),
                    },
                ),
                ("reverb", {"decay_ms": (200, 2500, 1000), "mix_pct": (0, 50, 15)}),
            ):
                slot = next(slot for slot in capabilities["slots"] if slot["id"] == slot_id)
                for name, (low, high, default) in fields.items():
                    check(
                        slot[name] == {"min": low, "max": high, "step": 1, "default": default},
                        "Space range mismatch",
                    )
        if args.expect_default:
            check(
                state["active"] == expected and state["applied_revision"] == 0, "Unsafe boot state"
            )
        check(
            [slot["id"] for slot in capabilities["slots"]]
            == [
                "noise_gate",
                "compressor",
                "overdrive",
                *(["overdrive2"] if has_od2 else []),
                "distortion",
                "amp",
                "cab",
                "eq",
                *(["chorus"] if has_chorus else []),
                "delay",
                "reverb",
            ],
            "Wrong fixed slot order",
        )
        check(
            not available or m1,
            "Unexpected effect capabilities",
        )
        bad = probe.rpc("control", boot_id=boot ^ 1, set={"muted": False})
        check(not bad["ok"] and bad["status"] == 409, "Stale boot accepted")
        bad = probe.rpc("control", boot_id=boot, set={"input_gain_db": 2, "muted": False})
        check(not bad["ok"] and bad["status"] == 400, "Invalid partial settings accepted")
        if m1:
            bad = probe.rpc(
                "control", boot_id=boot, set={"noise_gate": {"threshold_dbfs": -81}, "muted": False}
            )
            check(not bad["ok"] and bad["status"] == 400, "Invalid gate patch accepted")
        if m2:
            bad = probe.rpc(
                "control",
                boot_id=boot,
                set={"overdrive": {"enabled": True, "model": "wrong"}, "muted": False},
            )
            check(not bad["ok"] and bad["status"] == 400, "Invalid TS9 patch accepted")
        if m3:
            bad = probe.rpc(
                "control", boot_id=boot, set={"eq": {"gains_db": {"80": 13}}, "muted": False}
            )
            check(not bad["ok"] and bad["status"] == 400, "Invalid EQ patch accepted")
        if m4:
            for patch in (
                {"delay": {"time_ms": 501}},
                {"reverb": {"decay_ms": 199}, "muted": False},
            ):
                bad = probe.rpc("control", boot_id=boot, set=patch)
                check(not bad["ok"] and bad["status"] == 400, "Invalid space patch accepted")
        check(
            probe.data("audio")["accepted_revision"] == state["accepted_revision"],
            "Invalid revision changed",
        )
        device.write(b"X" * 1100 + b"\n")
        check(probe.data("status")["boot_id"] == boot, "Overlong frame recovery failed")
        desired = {"input": "right", "input_gain_db": 6, "output_volume_db": -40, "muted": True}
        if m1:
            desired.update(
                noise_gate={"enabled": True, "threshold_dbfs": -42, "model": "gate_v1"},
                compressor={"enabled": True, "model": "compressor_v1"},
            )
        if m2:
            desired["overdrive"] = {"enabled": True, "model": "ts9"}
        if has_od2:
            desired["overdrive2"] = {"enabled": True, "model": "bb"}
        if has_chorus:
            desired["chorus"] = dict(
                enabled=True, model="chorus_v1", rate_mhz=1200, depth_pct=60, mix_pct=35
            )
        if m5:
            desired["amp"] = {"enabled": False, "model": "fender"}
        if m6:
            desired["cab"] = {"enabled": False, "model": "vox_2x12"}
        if m3:
            desired["eq"] = {
                "enabled": True,
                "model": "eq_v1",
                "gains_db": {"80": 12, "250": -12, "800": 6, "2500": -6, "6000": 12},
            }
        if m4:
            desired["delay"] = {
                "enabled": True,
                "model": "delay_v1",
                "time_ms": 500,
                "feedback_pct": 80,
                "mix_pct": 50,
            }
            desired["reverb"] = {
                "enabled": True,
                "model": "reverb_v1",
                "decay_ms": 2500,
                "mix_pct": 50,
            }
        ack = probe.data("control", boot_id=boot, set=desired)
        changed = probe.await_revision(ack["revision"], boot)
        check(
            changed["active"] == desired and changed["target"] == desired, "Atomic control failed"
        )
        if m3:
            ack = probe.data("control", boot_id=boot, set={"eq": {"gains_db": {"800": -12}}})
            changed = probe.await_revision(ack["revision"], boot)
            desired["eq"]["gains_db"]["800"] = -12
            check(
                changed["active"] == desired and changed["target"] == desired,
                "EQ partial patch failed",
            )
        if m4:
            ack = probe.data(
                "control", boot_id=boot, set={"delay": {"time_ms": 20}, "reverb": {"decay_ms": 200}}
            )
            changed = probe.await_revision(ack["revision"], boot)
            desired["delay"]["time_ms"] = 20
            desired["reverb"]["decay_ms"] = 200
            check(
                changed["active"] == desired and changed["target"] == desired,
                "Space partial patch failed",
            )
        ack = probe.data("control", boot_id=boot, set=expected)
        final = probe.await_revision(ack["revision"], boot)
        check(final["active"] == expected, "Failed to restore safe settings")
        report = {
            "result": "PASS",
            "boot_id": boot,
            "initial": state,
            "status": status,
            "capabilities": capabilities,
            "final": final,
            "tests": [
                "boot",
                "target_vector",
                "slots",
                "stale_boot",
                "atomic_reject",
                "frame_recovery",
                "control",
            ],
        }
        if args.report:
            args.report.parent.mkdir(parents=True, exist_ok=True)
            args.report.write_text(json.dumps(report, indent=2) + "\n")
        print("PASS serial protocol and target DSP")
    finally:
        device.close()


if __name__ == "__main__":
    main()
