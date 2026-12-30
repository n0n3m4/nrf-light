# NRF-LIGHT

A battery-powered dimmable BLE light: `firmware/` (Pro Micro nRF52840, Zephyr /
nRF Connect SDK v3.3.0) and `custom_components/nrf_light/` (Home Assistant
integration, installed through HACS). Wiring, behaviour, commands and protocol are
in `README.md`; none of that is repeated here.

- **Always build the UF2.** After every firmware change run `firmware/build.sh`:
  it ends in a fresh `firmware/light.uf2` (`light-debug.uf2` for `debug`), the
  flashable image, which must match the sources. The build must have no warnings.
- **Lineage**: board setup copied from `~/NRF-INTERCOM` and, before it,
  `~/espaper/nrf-port`. "Things that bite" in the latter's `CLAUDE.md` applies
  here too; read it before touching Kconfig or the overlay. Never pass `-d` to
  `build.sh`.
- **The protocol lives in three places**: `firmware/src/main.c`, the tables in
  `README.md` and `custom_components/nrf_light/protocol.py` (with its self-check;
  `firmware/tools/light.py` imports it). Change them together and bump `version`
  in `manifest.json`. The effects' numbers and names are part of it: `effects.c`,
  README and `EFFECTS`. An incompatible advert sets bit 7 of the flags byte.
- **The light owns its state** and saves it to NVS. Home Assistant only follows
  adverts and writes commands, unlike the intercom, whose mode HA owns.
- **PWM on the LDO's enable is deliberate**, and its two calibration values are
  meant to be tuned on the bench, not cleaned up.
- **Last resort**: `main()` stamps `s_healthy` only while advertising or in a live
  session; a `k_timer` reboots when the stamp gets old. Not the hardware watchdog,
  which would probably keep running through the soft reset into the bootloader.
- The integration is tested by the user on their Home Assistant; don't install
  Home Assistant here to test it.
