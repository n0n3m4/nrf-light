"""PWM calibration, kept by the light: see Calibration in README.md."""

from __future__ import annotations

from homeassistant.components.number import NumberEntity, NumberMode
from homeassistant.const import EntityCategory, UnitOfFrequency, UnitOfTime
from homeassistant.core import HomeAssistant
from homeassistant.exceptions import ServiceValidationError
from homeassistant.helpers.entity_platform import AddEntitiesCallback

from . import LightConfigEntry
from .coordinator import LightCoordinatorEntity
from .protocol import HZ_MAX, HZ_MIN, encode_cal


async def async_setup_entry(
    hass: HomeAssistant,
    entry: LightConfigEntry,
    async_add_entities: AddEntitiesCallback,
) -> None:
    c = entry.runtime_data
    async_add_entities(
        [
            CalibrationNumber(c, "pwm_hz", HZ_MIN, HZ_MAX, UnitOfFrequency.HERTZ),
            CalibrationNumber(c, "min_on_us", 0, 5000, UnitOfTime.MICROSECONDS),
        ]
    )


class CalibrationNumber(LightCoordinatorEntity, NumberEntity):
    """The two go out together, so the other one is sent as advertised."""

    _attr_entity_category = EntityCategory.CONFIG
    _attr_mode = NumberMode.BOX
    _attr_native_step = 1

    def __init__(self, coordinator, key, lo, hi, unit) -> None:
        super().__init__(coordinator, key)
        self._attr_native_min_value = lo
        self._attr_native_max_value = hi
        self._attr_native_unit_of_measurement = unit

    @property
    def native_value(self) -> int | None:
        return self.field

    async def async_set_native_value(self, value: float) -> None:
        state = self.coordinator.state
        if state is None:
            raise ServiceValidationError("The light has not been seen yet")
        cal = {k: state[k] for k in ("pwm_hz", "min_on_us")} | {self._key: int(value)}
        try:
            payload = encode_cal(*cal.values())
        except ValueError as err:
            raise ServiceValidationError(str(err)) from err
        await self.coordinator.async_send(payload, **cal)
