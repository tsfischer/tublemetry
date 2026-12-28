"""Switch platform for Tublemetry display decoder.

On/off control of the light and the pump. The logic is in panel_switch.h.
"""

import esphome.codegen as cg
import esphome.config_validation as cv
import esphome.final_validate as fv
from esphome.components import switch

from . import CONF_TEMP_BUTTONS, TublemetryDisplay, tublemetry_display_ns

CONF_TUBLEMETRY_ID = "tublemetry_id"
CONF_LIGHT = "light"
CONF_CIRCULATION = "circulation"

PanelSwitch = tublemetry_display_ns.class_("PanelSwitch", switch.Switch)


def panel_switch_schema(icon):
    # The panel says what the state is, so there is nothing to restore or invert
    return switch.switch_schema(
        PanelSwitch,
        icon=icon,
        block_inverted=True,
        default_restore_mode="DISABLED",
    )


CONFIG_SCHEMA = cv.Schema(
    {
        cv.Required(CONF_TUBLEMETRY_ID): cv.use_id(TublemetryDisplay),
        cv.Optional(CONF_LIGHT): panel_switch_schema("mdi:lightbulb"),
        cv.Optional(CONF_CIRCULATION): panel_switch_schema("mdi:pump"),
    }
)


def _needs_buttons(config):
    hub = fv.full_config.get().get("tublemetry_display", {})
    if CONF_TEMP_BUTTONS not in hub:
        raise cv.Invalid(
            f"These switches need '{CONF_TEMP_BUTTONS}' under 'tublemetry_display', "
            "which sets the Light and Jets pins"
        )
    return config


FINAL_VALIDATE_SCHEMA = _needs_buttons


async def to_code(config):
    parent = await cg.get_variable(config[CONF_TUBLEMETRY_ID])

    if conf := config.get(CONF_LIGHT):
        cg.add(parent.set_light_switch(await switch.new_switch(conf)))

    if conf := config.get(CONF_CIRCULATION):
        cg.add(parent.set_circulation_switch(await switch.new_switch(conf)))
