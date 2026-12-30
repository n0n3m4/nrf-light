"""Turns the light's adverts into state, and writes commands to it.

The light owns its state and keeps it over power cycles, so there is nothing to
sync: adverts say what it is, and the only connections are the CTRL writes.
"""

from __future__ import annotations

import asyncio
import logging

from bleak_retry_connector import BleakClientWithServiceCache, establish_connection
from homeassistant.components import bluetooth
from homeassistant.components.bluetooth.passive_update_coordinator import (
    PassiveBluetoothCoordinatorEntity,
    PassiveBluetoothDataUpdateCoordinator,
)
from homeassistant.core import HomeAssistant, callback
from homeassistant.exceptions import HomeAssistantError
from homeassistant.helpers.device_registry import CONNECTION_BLUETOOTH, DeviceInfo

from . import protocol
from .const import DOMAIN, MANUFACTURER, MODEL

_LOGGER = logging.getLogger(__name__)


class LightCoordinator(PassiveBluetoothDataUpdateCoordinator):
    """The latest state, from an advert or from a write the light confirmed."""

    def __init__(self, hass: HomeAssistant, address: str) -> None:
        super().__init__(
            hass, _LOGGER, address, bluetooth.BluetoothScanningMode.PASSIVE, connectable=True
        )
        self.state: dict | None = None
        self._lock = asyncio.Lock()

    @property
    def device_info(self) -> DeviceInfo:
        return DeviceInfo(
            identifiers={(DOMAIN, self.address)},
            connections={(CONNECTION_BLUETOOTH, self.address)},
            manufacturer=MANUFACTURER,
            model=MODEL,
            name=f"{MANUFACTURER} {self.address}",
        )

    @callback
    def _async_handle_bluetooth_event(
        self,
        service_info: bluetooth.BluetoothServiceInfoBleak,
        change: bluetooth.BluetoothChange,
    ) -> None:
        adv = protocol.decode(service_info.manufacturer_data.get(protocol.COMPANY, b""))
        if adv is None:
            return
        self.state = adv
        super()._async_handle_bluetooth_event(service_info, change)

    async def async_send(self, payload: bytes, **changes) -> None:
        """Write to CTRL; ``changes`` is what the light's state becomes.

        ponytail: one connection per write, in order. If a dragged slider or a
        stepped transition queues up, keep the connection open for a while.
        """
        async with self._lock:
            try:
                await self._write(payload)
            except Exception as err:  # bleak errors are not OSError
                _LOGGER.warning("%s: writing %s failed: %r", self.address, payload.hex(), err)
                raise HomeAssistantError(f"Writing to light {self.address} failed: {err}") from err
            # Shown at once; the next advert confirms it.
            if self.state is not None:
                self.state = {**self.state, **changes}
                self.async_update_listeners()

    async def _write(self, payload: bytes) -> None:
        for _ in range(2):
            device = bluetooth.async_ble_device_from_address(
                self.hass, self.address, connectable=True
            )
            if device is None:
                raise HomeAssistantError("not seen by a connectable Bluetooth scanner")
            client = await establish_connection(BleakClientWithServiceCache, device, self.address)
            try:
                if client.services.get_characteristic(protocol.CTRL) is not None:
                    await client.write_gatt_char(protocol.CTRL, payload, response=True)
                    return
                # Services are cached per address, and the address is the chip's:
                # a board that ran other firmware before still has that one's.
                _LOGGER.debug("%s: no CTRL, clearing the service cache", self.address)
                await client.clear_cache()
            finally:
                await client.disconnect()
        raise HomeAssistantError("it has no CTRL characteristic; is it running this firmware?")


class LightCoordinatorEntity(PassiveBluetoothCoordinatorEntity[LightCoordinator]):
    """One entity of the light's device, named by its translation key."""

    _attr_has_entity_name = True

    def __init__(self, coordinator: LightCoordinator, key: str) -> None:
        super().__init__(coordinator)
        self._key = key
        self._attr_translation_key = key
        self._attr_unique_id = f"{coordinator.address}_{key}"
        self._attr_device_info = coordinator.device_info

    @property
    def field(self):
        """The state field named by the entity's key."""
        return None if self.coordinator.state is None else self.coordinator.state[self._key]
