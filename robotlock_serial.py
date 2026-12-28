"""Read-only Feetech STS3215 checks and passive USB adapter discovery."""
import os
from pathlib import Path

import serial
from serial.tools import list_ports

JOINTS = ("shoulder_pan", "shoulder_lift", "elbow_flex", "wrist_flex", "wrist_roll", "gripper")
# USB bridge IDs identify possible adapters only. They cannot identify an arm.
BRIDGES = {(0x1A86, 0x7523), (0x1A86, 0x55D3), (0x1A86, 0x55D4),
           (0x10C4, 0xEA60), (0x0403, 0x6001)}
MODEL = 777
READS = {(3, 2), (9, 4), (31, 2)}


def adapters():
    return sorted(p.device for p in list_ports.comports()
                  if (p.vid, p.pid) in BRIDGES)


def local_calibrations():
    hf = Path(os.environ.get("HF_HOME", Path(os.environ.get("XDG_CACHE_HOME", "~/.cache"))
                             / "huggingface")).expanduser()
    home = Path(os.environ.get("HF_LEROBOT_HOME", hf / "lerobot")).expanduser()
    root = Path(os.environ.get("HF_LEROBOT_CALIBRATION", home / "calibration")).expanduser()
    return sorted(p for name in ("so_follower", "so101_follower")
                  for p in (root / "robots" / name).glob("*.json") if p.is_file())


def select_port(requested):
    if requested:
        return requested
    ports = adapters()
    if len(ports) != 1:
        raise ValueError(f"Found {len(ports)} possible adapters. Run robotlock discover "
                         "and specify --port DEVICE for the follower.")
    return ports[0]


def validate(cal):
    if set(cal) != set(JOINTS):
        raise ValueError("Expected a six-motor SO-101 follower calibration")
    for i, name in enumerate(JOINTS, 1):
        m = cal[name]
        keys = ("id", "drive_mode", "range_min", "range_max", "homing_offset")
        if not isinstance(m, dict) or any(type(m.get(k)) is not int for k in keys):
            raise ValueError(f"Missing or invalid calibration fields on {name}")
        if m["id"] != i or not 0 <= m["range_min"] < m["range_max"] <= 4095:
            raise ValueError(f"Expected standard ID {i} and ordered 12-bit limits on {name}")
        if not -2047 <= m["homing_offset"] <= 2047 or m["drive_mode"] not in (0, 1):
            raise ValueError(f"Invalid offset or drive mode on {name}")


def read_register(bus, motor, address, size):
    # Fixed-length, individually addressed READ packets only. No broadcast or writes.
    if motor not in range(1, 7) or (address, size) not in READS:
        raise ValueError("Unsupported register read")
    body = bytes([motor, 4, 2, address, size])
    request = b"\xff\xff" + body + bytes([255 - (sum(body) & 255)])
    if bus.write(request) != len(request):
        raise OSError("Short serial write")
    frame = bus.read(size + 6)
    if len(frame) != size + 6:
        raise OSError(f"Incomplete response on ID {motor} at register {address}")
    if frame[:4] != bytes([255, 255, motor, size + 2]) or sum(frame[2:]) % 256 != 255:
        raise OSError(f"Invalid reply header or checksum on ID {motor}")
    if frame[4]:
        raise OSError(f"Servo ID {motor} returned status 0x{frame[4]:02x}")
    return frame[5:-1]


def inspect(port, calibration, report, virtual=False):
    validate(calibration)
    options = dict(baudrate=1_000_000, timeout=0.35, write_timeout=0.35)
    if os.name == "posix":
        options["exclusive"] = True
    readings = {}
    report.data["bus"] = {"source": "virtual" if virtual else "serial", "motors": readings}
    with serial.Serial(port=None, **options) as bus:
        bus.dtr = False
        bus.rts = False
        bus.port = port
        bus.open()
        for name in JOINTS:
            ref = calibration[name]
            mid = ref["id"]
            model = int.from_bytes(read_register(bus, mid, 3, 2), "little")
            if model != MODEL:
                report.fail("serial.model", f"{name} ID {mid} expected STS3215 (777), found {model}")
                return
            limits = read_register(bus, mid, 9, 4)
            raw = int.from_bytes(read_register(bus, mid, 31, 2), "little")
            if raw > 4095:
                raise OSError(f"Unexpected offset encoding on ID {mid}")
            values = {"range_min": int.from_bytes(limits[:2], "little"),
                      "range_max": int.from_bytes(limits[2:], "little"),
                      "homing_offset": -(raw & 2047) if raw & 2048 else raw}
            readings[name] = dict(id=mid, model=model, **values)
            for field, observed in values.items():
                report.compare("serial." + field, name, ref[field], observed)
    report.data["checks"].append("virtual_calibration" if virtual else "live_calibration")
