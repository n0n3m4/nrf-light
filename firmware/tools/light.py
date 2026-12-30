#!/usr/bin/env python3
"""Bench client for the light; the protocol is the integration's protocol.py.

  light.py scan              print every advert, timestamped
  light.py on | off
  light.py level 1-255       turn on at this level
  light.py effect N          turn on with this effect, 0 = none
  light.py cal HZ MIN_ON_US  PWM calibration, saved by the light
  light.py bootloader        reboot into the UF2 bootloader (plug USB in
                             first), then flash.sh as after a double-tap

--address picks one of several lights; otherwise the first one seen is used.

effects:
"""
import argparse
import asyncio
import sys
import time
from pathlib import Path

sys.path.insert(0, str(Path(__file__).resolve().parents[2] / "custom_components/nrf_light"))
import protocol


def payload(cmd: str, args: list[int]) -> bytes:
    match cmd, args:
        case "on", []:
            return protocol.encode_light(True)
        case "off", []:
            return protocol.encode_light(False)
        case "level", [level] if 1 <= level <= 255:
            return protocol.encode_light(True, level)
        case "effect", [effect] if 0 <= effect < len(protocol.EFFECTS):
            return protocol.encode_light(True, effect=effect)
        case "cal", [hz, min_on]:
            return protocol.encode_cal(hz, min_on)
        case "bootloader", []:
            return bytes([protocol.OP_BOOTLOADER])
    raise ValueError(f"bad arguments for {cmd}: {args}")


def state(adv) -> dict | None:
    return protocol.decode(adv.manufacturer_data.get(protocol.COMPANY, b""))


async def scan() -> None:
    from bleak import BleakScanner

    def seen(dev, adv):
        if (s := state(adv)) is not None:
            print(f"{time.monotonic():10.3f} {dev.address} rssi={adv.rssi} {s}", flush=True)

    async with BleakScanner(seen):
        await asyncio.Event().wait()


async def write(data: bytes, address: str | None, timeout: float) -> None:
    from bleak import BleakClient, BleakScanner

    def wanted(dev, adv):
        return state(adv) is not None and address in (None, dev.address)

    dev = await BleakScanner.find_device_by_filter(wanted, timeout)
    if dev is None:
        raise SystemExit("light not found")
    async with BleakClient(dev) as client:
        await client.write_gatt_char(protocol.CTRL, data, response=True)
    print(f"wrote {data.hex()} to {dev.address}")


def main() -> None:
    ap = argparse.ArgumentParser(
        description=__doc__ + "\n".join(f"  {n}  {name}" for n, name in enumerate(protocol.EFFECTS)),
        formatter_class=argparse.RawDescriptionHelpFormatter,
    )
    ap.add_argument("cmd", choices=["scan", "on", "off", "level", "effect", "cal", "bootloader"])
    ap.add_argument("args", nargs="*", type=int)
    ap.add_argument("--address", type=str.upper)
    ap.add_argument("--timeout", type=float, default=15)
    a = ap.parse_args()
    if a.cmd == "scan":
        asyncio.run(scan())
        return
    try:
        data = payload(a.cmd, a.args)
    except ValueError as err:
        ap.error(str(err))
    asyncio.run(write(data, a.address, a.timeout))


if __name__ == "__main__":
    main()
