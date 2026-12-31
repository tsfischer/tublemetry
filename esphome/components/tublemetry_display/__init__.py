"""ESPHome external component for Tublemetry VS300FL4 display decoder.

Reads synchronous clock+data GPIO signals from the Balboa VS300FL4
hot tub controller and decodes the 7-segment display stream.

Optionally controls temperature via photorelay button injection.

Registers climate, sensor, and text_sensor platforms.
"""

import esphome.codegen as cg
import esphome.config_validation as cv
from esphome import pins
from esphome.const import CONF_ID
from esphome.core import ID

from .panel_layout import PANEL_LAYOUTS

CODEOWNERS = ["@tublemetry"]
DEPENDENCIES = []
AUTO_LOAD = ["sensor", "text_sensor", "number", "binary_sensor", "switch"]

MULTI_CONF = False

# Namespace and class
tublemetry_display_ns = cg.esphome_ns.namespace("tublemetry_display")
TublemetryDisplay = tublemetry_display_ns.class_(
    "TublemetryDisplay", cg.Component
)
ButtonInjector = tublemetry_display_ns.class_("ButtonInjector")

# Config keys
CONF_CLOCK_PIN = "clock_pin"
CONF_DATA_PIN = "data_pin"
CONF_TEMP_BUTTONS = "temp_buttons"
CONF_TEMP_UP_PIN = "temp_up_pin"
CONF_TEMP_DOWN_PIN = "temp_down_pin"
CONF_TEMP_PIN = "temp_pin"
CONF_LIGHT_PIN = "light_pin"
CONF_JETS_PIN = "jets_pin"
CONF_PRESS_DURATION_MS = "press_duration_ms"
CONF_INTER_PRESS_DELAY_MS = "inter_press_delay_ms"
CONF_VERIFY_TIMEOUT_MS = "verify_timeout_ms"
CONF_COOLDOWN_MS = "cooldown_ms"

# Each has a matching ButtonInjector::set_<name>()
BUTTON_PINS = (
    CONF_TEMP_UP_PIN,
    CONF_TEMP_DOWN_PIN,
    CONF_TEMP_PIN,
    CONF_LIGHT_PIN,
    CONF_JETS_PIN,
)

# Shared injector variable ID (used by climate.py to wire the injector)
INJECTOR_ID = "tublemetry_button_injector"


def apply_panel_layout(config):
    """Turn `temp_buttons` into the pins for that panel."""
    if CONF_TEMP_BUTTONS not in config:
        return config
    for key in (CONF_TEMP_UP_PIN, CONF_TEMP_DOWN_PIN):
        if key in config:
            raise cv.Invalid(
                f"'{key}' cannot be combined with '{CONF_TEMP_BUTTONS}', "
                "which already sets every button pin",
                path=[key],
            )
    config = config.copy()
    for key, gpio in PANEL_LAYOUTS[config[CONF_TEMP_BUTTONS]].items():
        config[key] = pins.gpio_output_pin_schema(gpio)
    return config


CONFIG_SCHEMA = cv.All(
    cv.Schema(
        {
            cv.GenerateID(): cv.declare_id(TublemetryDisplay),
            cv.Required(CONF_CLOCK_PIN): pins.internal_gpio_input_pin_schema,
            cv.Required(CONF_DATA_PIN): pins.internal_gpio_input_pin_schema,
            # Button injection (optional — omit for read-only mode). Either say how
            # many Temp buttons the panel has and get every pin from panel_layout.py...
            cv.Optional(CONF_TEMP_BUTTONS): cv.one_of(*PANEL_LAYOUTS, int=True),
            # ...or list the two Temp pins yourself (no Light or Jets presses)
            cv.Optional(CONF_TEMP_UP_PIN): pins.gpio_output_pin_schema,
            cv.Optional(CONF_TEMP_DOWN_PIN): pins.gpio_output_pin_schema,
            # Timing configuration (optional, sensible defaults)
            cv.Optional(CONF_PRESS_DURATION_MS, default=200): cv.positive_int,
            cv.Optional(CONF_INTER_PRESS_DELAY_MS, default=300): cv.positive_int,
            cv.Optional(CONF_VERIFY_TIMEOUT_MS, default=10000): cv.positive_int,
            cv.Optional(CONF_COOLDOWN_MS, default=1000): cv.positive_int,
        }
    ).extend(cv.COMPONENT_SCHEMA),
    cv.has_none_or_all_keys(CONF_TEMP_UP_PIN, CONF_TEMP_DOWN_PIN),
    apply_panel_layout,
)


async def to_code(config):
    var = cg.new_Pvariable(config[CONF_ID])
    await cg.register_component(var, config)

    clock_pin = await cg.gpio_pin_expression(config[CONF_CLOCK_PIN])
    cg.add(var.set_clock_pin(clock_pin))

    data_pin = await cg.gpio_pin_expression(config[CONF_DATA_PIN])
    cg.add(var.set_data_pin(data_pin))

    if CONF_TEMP_BUTTONS in config:
        # Also decides which status bits mean pump and light
        cg.add(var.set_single_temp_panel(config[CONF_TEMP_BUTTONS] == 1))

    # Button injection (optional)
    button_pins = [key for key in BUTTON_PINS if key in config]
    if button_pins:
        injector_id = ID(INJECTOR_ID, is_declaration=True, type=ButtonInjector)
        injector = cg.new_Pvariable(injector_id)

        for key in button_pins:
            pin = await cg.gpio_pin_expression(config[key])
            cg.add(getattr(injector, f"set_{key}")(pin))

        cg.add(injector.set_press_duration_ms(config[CONF_PRESS_DURATION_MS]))
        cg.add(injector.set_inter_press_delay_ms(config[CONF_INTER_PRESS_DELAY_MS]))
        cg.add(injector.set_verify_timeout_ms(config[CONF_VERIFY_TIMEOUT_MS]))
        cg.add(injector.set_cooldown_ms(config[CONF_COOLDOWN_MS]))

        cg.add(var.set_button_injector(injector))
