"""Which ESP32 pin presses which panel button.

This is the only place button GPIO numbers are listed for `temp_buttons`.
A panel's layout and the board's wiring never change, so the number of Temp
buttons decides everything. See docs/PANEL-VARIANTS.md.

The four relays always drive the same RJ45 pins; the panel type decides what
those pins do:

    RJ45 pin   GPIO   1 Temp button   2 Temp buttons
    2          19     Light           Temp Up
    3          21     Jets            Light
    7          22     (unused)        Jets
    8          18     Temp            Temp Down
"""

# temp_buttons -> {pin option: GPIO}
PANEL_LAYOUTS = {
    1: {
        "temp_pin": "GPIO18",
        "light_pin": "GPIO19",
        "jets_pin": "GPIO21",
    },
    2: {
        "temp_up_pin": "GPIO19",
        "temp_down_pin": "GPIO18",
        "light_pin": "GPIO21",
        "jets_pin": "GPIO22",
    },
}
