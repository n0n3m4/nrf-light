"""The BLE light integration."""

from __future__ import annotations

from homeassistant.config_entries import ConfigEntry
from homeassistant.const import CONF_ADDRESS, Platform
from homeassistant.core import HomeAssistant

from .coordinator import LightCoordinator

PLATFORMS = [Platform.LIGHT, Platform.NUMBER, Platform.SENSOR]

type LightConfigEntry = ConfigEntry[LightCoordinator]


async def async_setup_entry(hass: HomeAssistant, entry: LightConfigEntry) -> bool:
    coordinator = LightCoordinator(hass, entry.data[CONF_ADDRESS])
    entry.runtime_data = coordinator
    await hass.config_entries.async_forward_entry_setups(entry, PLATFORMS)
    # After the platforms, so the entities are there for the first advert.
    entry.async_on_unload(coordinator.async_start())
    return True


async def async_unload_entry(hass: HomeAssistant, entry: LightConfigEntry) -> bool:
    return await hass.config_entries.async_unload_platforms(entry, PLATFORMS)
