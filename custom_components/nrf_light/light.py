"""The light itself: on/off, brightness and the fire effects."""

from __future__ import annotations

from typing import Any

from homeassistant.components.light import (
    ATTR_BRIGHTNESS,
    ATTR_EFFECT,
    ColorMode,
    LightEntity,
    LightEntityFeature,
)
from homeassistant.core import HomeAssistant
from homeassistant.exceptions import ServiceValidationError
from homeassistant.helpers.entity_platform import AddEntitiesCallback

from . import LightConfigEntry
from .coordinator import LightCoordinatorEntity
from .protocol import EFFECTS, encode_light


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
    _attr_supported_features = LightEntityFeature.EFFECT
    _attr_effect_list = list(EFFECTS)

    @property
    def is_on(self) -> bool | None:
        state = self.coordinator.state
        return None if state is None else state["on"]

    @property
    def brightness(self) -> int | None:
        return self.field

    @property
    def effect(self) -> str | None:
        state = self.coordinator.state
        if state is None or state["effect"] >= len(EFFECTS):  # newer firmware's
            return None
        return EFFECTS[state["effect"]]

    async def async_turn_on(self, **kwargs: Any) -> None:
        # The light keeps the level and effect it is not given.
        changes = {}
        if level := kwargs.get(ATTR_BRIGHTNESS):
            changes["level"] = level
        if (effect := kwargs.get(ATTR_EFFECT)) is not None:
            if effect not in EFFECTS:
                raise ServiceValidationError(f"Unknown effect: {effect}")
            changes["effect"] = EFFECTS.index(effect)
        await self.coordinator.async_send(encode_light(True, **changes), on=True, **changes)

    async def async_turn_off(self, **kwargs: Any) -> None:
        await self.coordinator.async_send(encode_light(False), on=False)
