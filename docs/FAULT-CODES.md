# Fault codes

**Hot Tub Fault** shows the fault code on the panel and what it means, for example
`LF: Repeated low water flow. Heater is off`. Otherwise it says `No fault`.

The codes are from Balboa's 500Z-Series Operation Guide (P/N 40789), which covers the VS
and GS systems 500Z to 521Z. Follow the guide if one appears.

| Code | Meaning | Resets |
|------|---------|--------|
| `HH` | Heater reached 118F. Spa shut down, stay out of the water | Any button, once the heater has cooled |
| `OH` | Water reached 110F. Spa shut down, stay out of the water | By itself at 107F |
| `SA` | Temperature sensor A is not working. Spa shut down | |
| `Sb` | Temperature sensor B is not working. Spa shut down | |
| `Sn` | The sensors disagree. Temporary if it alternates with the temperature, otherwise the spa has shut down | |
| `HL` | The sensors differ a lot, possibly a water flow problem | |
| `LF` | `HL` five times in 24 hours. The heater is off, the rest keeps running | Any button |
| `dr` | Possibly too little water, poor flow or air in the heater. Spa off for 15 minutes | By itself, or any button |
| `dY` | `dr` three times. Spa shut down | Any button |
| `IC` | Freeze protection is running. Nothing to do | By itself |

## No button presses during a fault

Any button resets some of these faults, so an automation could restart a spa that shut
itself down. While a fault shows, the firmware presses nothing:

- Temperature, Light, Jets and Circulation commands are refused. The log says why, and
  **Hot Tub Last Command Result** shows `spa_fault`. Nothing is saved up for later.
- A temperature change that is already running stops.
- `IC` doesn't stop presses, and neither does `Sn` while it alternates with the temperature.

To clear a fault, check the spa and press a button on its panel.

Codes can flash, or alternate with the temperature. So a fault only ends after a minute
without one on the display, and buttons stay blocked for that minute.

## An alert

```yaml
automation:
  - alias: "Hot tub fault"
    triggers:
      - trigger: state
        entity_id: sensor.hot_tub_fault  # yours may have a longer name
    conditions:
      - condition: template
        value_template: "{{ trigger.to_state.state not in ['No fault', 'unknown', 'unavailable'] }}"
    actions:
      - action: notify.notify
        data:
          title: "Hot tub"
          message: "{{ trigger.to_state.state }}"
```

## Not tested on a real spa

Only `OH` has been seen on a display. The others are worked out from the drawings in the
guide, and tested against a simulated panel. Whether each one is steady, flashes or
alternates isn't known.

The codes and meanings are in `esphome/components/tublemetry_display/fault_codes.h`.
