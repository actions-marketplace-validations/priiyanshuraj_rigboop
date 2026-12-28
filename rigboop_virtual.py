"""A six-servo PTY peer. Only the emulator end produces status packets."""
from contextlib import contextmanager
import os
import select
import tempfile
from pathlib import Path
from threading import Event, Thread

import make_demo
from rigboop_serial import inspect

FAULTS = ("offset", "limit", "model", "timeout", "checksum", "status", "wrong-id", "short")


def respond(frame, calibration, fault):
    if (len(frame) != 8 or frame[:2] != b"\xff\xff" or frame[3:5] != b"\x04\x02"
            or sum(frame[2:]) % 256 != 255):
        raise ValueError("Expected an addressed READ frame")
    mid, addr, length = frame[2], frame[5], frame[6]
    m = next(item for item in calibration.values() if item["id"] == mid)
    problem = fault if mid == 3 else None
    if problem == "timeout":
        return b""
    offset = m["homing_offset"] + (7 if problem == "offset" else 0)
    registers = bytearray(67)
    registers[3:5] = (2825 if problem == "model" else 777).to_bytes(2, "little")
    registers[9:11] = m["range_min"].to_bytes(2, "little")
    registers[11:13] = (m["range_max"] - int(problem == "limit")).to_bytes(2, "little")
    registers[31:33] = (abs(offset) | (0x800 if offset < 0 else 0)).to_bytes(2, "little")
    registers[13:16] = bytes([75, 140, 55])
    registers[33] = int(problem == "mode")
    registers[40] = int(problem == "torque")
    ticks = 10 if problem == "position" else 2048 + 17 * (problem == "fixture")
    registers[56:58] = ticks.to_bytes(2, "little")
    registers[62] = 42 if problem == "voltage" else 79
    registers[63] = 80 if problem == "temperature" else 26
    registers[66] = int(problem == "moving")
    payload = registers[addr:addr + length]
    status = bytes([4 if problem == "wrong-id" else mid, len(payload) + 2,
                    1 if problem == "status" else 0]) + payload
    reply = b"\xff\xff" + status + bytes([(~sum(status)) & 255])
    if problem == "short":
        return reply[:-2]
    if problem == "checksum":
        return reply[:-1] + bytes([reply[-1] ^ 1])
    return reply


@contextmanager
def virtual_arm(calibration, fault=None):
    if not hasattr(os, "openpty"):
        raise OSError("Virtual serial demo requires Linux, macOS or WSL")
    master, slave = os.openpty()
    stop = Event()
    packets, errors = [], []

    def serve():
        pending = b""
        try:
            while not stop.is_set():
                if not select.select([master], [], [], 0.025)[0]:
                    continue
                pending += os.read(master, 256)
                while len(pending) >= 8:
                    frame, pending = pending[:8], pending[8:]
                    packets.append(frame)
                    reply = respond(frame, calibration, fault)
                    if reply:
                        os.write(master, reply)
        except Exception as exc:
            errors.append(exc)

    worker = Thread(target=serve, daemon=True)
    worker.start()
    try:
        yield os.ttyname(slave), packets
    finally:
        stop.set()
        worker.join(timeout=1)
        os.close(slave)
        os.close(master)
    if errors:
        raise errors[0]


def demo(args, report, run, read_json):
    with tempfile.TemporaryDirectory() as tmp:
        root = Path(tmp) / "robot"
        make_demo.create(root)
        args.dataset, args.model = str(root), str(root)
        args.rig, args.calibration = str(root / "rig.json"), str(root / "calibration.json")
        args.weights = None
        run(args, report)
        cal = read_json(args.calibration)
        with virtual_arm(cal, args.fault) as (port, packets):
            inspect(port, cal, report, virtual=True)
            report.data["bus"]["read_requests"] = len(packets)
