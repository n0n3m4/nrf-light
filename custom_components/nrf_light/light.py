"""The light itself: on/off and brightness."""

from __future__ import annotations

from typing import Any

from homeassistant.components.light import ATTR_BRIGHTNESS, ColorMode, LightEntity
from homeassistant.core import HomeAssistant
from homeassistant.helpers.entity_platform import AddEntitiesCallback

from . import LightConfigEntry
from .coordinator import LightCoordinatorEntity
from .protocol import encode_light


async def async_setup_entry(
    hass: HomeAssistant,
    entry: LightConfigEntry,
    async_add_entities: AddEntitiesCallback,
) -> None:
    async_add_entities([NrfLight(entry.runtime_data, "level")])


class NrfLight(LightCoordinatorEntity, LightEntity):
    _attr_name = None  # the device's main feature: it goes by the device's name
    _attr_color_mode = ColorMode.BRIGHTNESS
    _attr_supported_color_modes = {ColorMode.BRIGHTNESS}

    @property
    def is_on(self) -> bool | None:
        state = self.coordinator.state
        return None if state is None else state["on"]

    @property
    def brightness(self) -> int | None:
        return self.value

    async def async_turn_on(self, **kwargs: Any) -> None:
        # Without a brightness the light comes back at the level it kept.
        if level := kwargs.get(ATTR_BRIGHTNESS):
            await self.coordinator.async_send(encode_light(True, level), on=True, level=level)
        else:
            await self.coordinator.async_send(encode_light(True), on=True)

    async def async_turn_off(self, **kwargs: Any) -> None:
        await self.coordinator.async_send(encode_light(False), on=False)
