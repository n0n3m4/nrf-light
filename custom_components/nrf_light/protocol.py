"""The light's wire protocol.

No Home Assistant imports: ``python protocol.py`` runs the self-check, and
``firmware/tools/light.py`` uses it too. The layout is the one in ``README.md``
and ``firmware/src/main.c``; change all three together.
"""

from __future__ import annotations

import struct
from bisect import bisect

# "LT" in the company ID's place is the magic.
COMPANY = int.from_bytes(b"LT", "little")
CTRL = "ddfa0001-ae0b-483c-a178-3ed5474528a7"
# flags level pwm_hz min_on_us batt_mv
STATE = struct.Struct("<BBHHH")
# Set in the flags byte, it means a layout this code does not know.
FUTURE = 0x80

# An effect's place here is its number on the wire. "off" is Home Assistant's
# EFFECT_OFF.
EFFECTS = (
    "off",
    "Candle, flame model",
    "Fireplace, flame model",
    "Real candle",
    "fireRGB",
    "WLED Candle",
    "Flicker LED chip",
)

OP_LIGHT = 0x01
OP_BOOTLOADER = 0x20
OP_CAL = 0x30
HZ_MIN, HZ_MAX = 100, 2000

# Calibration knob: a resting LiPo's open-circuit voltage at 0, 10 ... 100 %,
# Meshtastic's OCV_ARRAY reversed. Linear between points. Reads low while the
# LEDs load the cell.
BATTERY_OCV_MV = (3100, 3300, 3420, 3530, 3630, 3720, 3800, 3890, 3990, 4050, 4190)


def battery_percent(mv: int) -> int:
    i = bisect(BATTERY_OCV_MV, mv)
    if i == 0:
        return 0
    if i == len(BATTERY_OCV_MV):
        return 100
    lo, hi = BATTERY_OCV_MV[i - 1], BATTERY_OCV_MV[i]
    return round((i - 1 + (mv - lo) / (hi - lo)) * 10)


def decode(mfg: bytes) -> dict | None:
    """Manufacturer data after the company ID, or None if it is not ours."""
    if len(mfg) != STATE.size:
        return None
    flags, level, hz, min_on, mv = STATE.unpack(mfg)
    if flags & FUTURE:
        return None
    return dict(
        on=bool(flags & 1),
        level=level,
        effect=flags >> 1 & 0x0F,
        pwm_hz=hz,
        min_on_us=min_on,
        battery_mv=mv,
    )


def encode_light(on: bool, level: int = 0, effect: int | None = None) -> bytes:
    """Level 1-255; 0 keeps the one the light has, and so does no effect."""
    return bytes([OP_LIGHT, on, level] + ([] if effect is None else [effect]))


def encode_cal(hz: int, min_on_us: int) -> bytes:
    """ValueError for what the firmware would refuse."""
    if not HZ_MIN <= hz <= HZ_MAX:
        raise ValueError(f"PWM frequency must be {HZ_MIN}-{HZ_MAX} Hz")
    if not 0 <= min_on_us * hz < 1_000_000:
        raise ValueError(
            f"Minimum on-time must be shorter than the PWM period ({1_000_000 // hz} µs)"
        )
    return struct.pack("<BHH", OP_CAL, hz, min_on_us)


def _selftest() -> None:
    assert COMPANY == 21580  # manifest.json's manufacturer_id
    mfg = bytes.fromhex("01 80 fa00 3200 ac0f")
    assert decode(mfg) == dict(
        on=True, level=128, effect=0, pwm_hz=250, min_on_us=50, battery_mv=4012)
    assert decode(b"\x0c" + mfg[1:]) == {**decode(mfg), "on": False, "effect": 6}
    assert decode(b"\x00" + mfg[1:])["on"] is False
    assert decode(mfg[:-1]) is None and decode(mfg + b"\0") is None and decode(b"") is None
    assert decode(b"\x81" + mfg[1:]) is None
    assert encode_light(True) == b"\x01\x01\x00"
    assert encode_light(True, 40) == b"\x01\x01\x28"
    assert encode_light(False) == b"\x01\x00\x00"
    assert encode_light(True, effect=EFFECTS.index("Real candle")) == b"\x01\x01\x00\x03"
    assert encode_light(True, 40, 0) == b"\x01\x01\x28\x00"
    assert encode_cal(250, 50) == b"\x30\xfa\x00\x32\x00"
    assert encode_cal(2000, 499) and encode_cal(100, 9999) and encode_cal(100, 0)
    for bad in ((99, 0), (2001, 0), (2000, 500), (100, 10000), (250, -1)):
        try:
            encode_cal(*bad)
        except ValueError:
            continue
        raise AssertionError(bad)
    # Battery % follows the OCV table, clamped at both ends.
    assert [battery_percent(mv) for mv in (0, 3100, 3800, 3845, 4090, 4190, 4400)] == [
        0, 0, 60, 65, 93, 100, 100]
    print("ok")


if __name__ == "__main__":
    _selftest()
