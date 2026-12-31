# Light and Circulation Switches

How the two Home Assistant switches behave, and why.

> **Status:** used on one spa, a VS500Z with a 3-button panel. The light worked both
> ways, and Circulation behaved as described below while heating and filtering. Turning
> the pump on and off outside those times has only been tested against a simulated panel.
> See [what was tested](#tested-on-a-real-spa).

## The entities

| Entity | What it does |
|--------|--------------|
| **Hot Tub Light** (switch) | Turns the light on or off |
| **Hot Tub Circulation** (switch) | Runs the pump on low, or turns it off |
| **Hot Tub Jets Button** | One press of Jets. Use it for high speed |
| **Hot Tub Light Button** | One press of Light |
| **Hot Tub Light**, **Hot Tub Pump**, **Hot Tub Heater** (sensors) | What the panel reports |

> **Check the sensors first.** Which status bits mean light and pump differs between
> spas. Before using these switches, make sure **Hot Tub Light** and **Hot Tub Pump**
> match your panel. See [Status bits](PANEL-VARIANTS.md#status-bits-light-and-pump).

## The switches show what the spa is doing

A switch changes only when the panel reports a change, whoever caused it: Home
Assistant, someone at the panel, or the spa itself. So **Circulation turns on by
itself while the spa heats or filters**, and off again afterwards.

The panel data has one pump bit, on or off. It doesn't say who started the pump, or
whether it is on low or high. This means:

- An automation triggered by Circulation turning on also runs when the spa heats
  or filters.
- Its history shows total pump run time, not only the times you turned it on.
- On means "running", at either speed.

After you tap a switch, Home Assistant may show the old state until the spa responds.

## What each request does

Jets steps the pump through low, high and off.

| You ask for | The pump is | What happens |
|-------------|-------------|--------------|
| On | Off | One press: low speed |
| On | Running | Nothing, at either speed |
| Off | On high | One press |
| Off | On low | Two presses, with about 2 to 3 seconds of high in between |
| Off | Running, heater on | Nothing. The switch stays on |
| Off | Running for a filter cycle | Two presses: high, then back to low. The switch stays on |

- **Off while heating:** the spa doesn't allow low speed to be turned off then, so
  pressing Jets would only switch it to high. If it is already on high, use the Jets
  button to bring it down to low.
- **Off while filtering:** nothing on the panel says that it is filtering, so the
  firmware has to try. It stops after two presses.
- **On while the spa is running the pump:** the pump stops when the spa is done, not
  after the usual time limit. Pressing Jets to "claim" it would switch it to high.

The **light** needs one press either way, and none if it is already right.

After each press the firmware waits 2 seconds, then checks. If the result is still
wrong it writes a warning to the log. It doesn't press again beyond the numbers above,
because an extra press could leave the pump on high.

## There is no timer

The spa has its own time limits, the same as when you press Jets at the panel. The
guide gives **4 hours for low** and **15 minutes for high**. The switch turns off
when the pump does. For a shorter limit, use a Home Assistant automation.

## Waiting for the panel

Pressing Light or Jets just after Temp changes a mode on the spa, so the switches wait
for the display to stop flashing, as the buttons do. See
[What the firmware does](PANEL-VARIANTS.md#what-the-firmware-does).

- They wait out the firmware's own temperature changes. They give up after 30 seconds
  if someone keeps using the panel or the display can't be read.
- If the light or pump reaches the state you asked for while a press is waiting, the
  press is cancelled.
- If you change your mind before anything has been pressed, nothing is pressed. If
  you change it halfway through turning the pump off, that finishes first.

**Known limit:** if someone starts using the panel between the two "off" presses and
keeps at it for 30 seconds, the pump stays on high until its own time limit. The same
can happen if the spa misses one of the two presses.

## Setup

```yaml
switch:
  - platform: tublemetry_display
    tublemetry_id: hot_tub_display
    light:
      name: "Hot Tub Light"
    circulation:
      name: "Hot Tub Circulation"
```

Both are optional and need `temp_buttons`, which sets the button pins.

**The Light and Jets relays are optional.** Temperature control works without them, and
the original build has relays for the Temp buttons only. Leave out the switch and button
for any relay you don't fit. See
[Which relays do I need?](WIRING-GUIDE.md#which-relays-do-i-need)

The unused pins are still set up as outputs, but nothing presses them. Configs that list
`temp_up_pin` and `temp_down_pin` don't use those pins at all.

**Separate Up and Down buttons?** `tublemetry.yaml` has no Light or Jets controls. To add
them, replace its `temp_up_pin` and `temp_down_pin` lines with `temp_buttons: 2`, then add
the switches above and copy the Light and Jets buttons from `tublemetry-single-temp.yaml`.

## Tested on a real spa

On a VS500Z with a 3-button panel:

- The light switch turned the light on and off, and followed the panel.
- The pump bit was on while the spa heated and filtered, at both speeds.
- Turning Circulation off while heating pressed nothing.
- Turning it off while the spa was filtering pressed Jets twice. The pump went to high,
  back to low, and stayed on.

**Still to confirm:**

- Does Jets go low, high, off when the spa isn't using the pump?
- Is the pump bit off when the pump is off?
- Does the bit clear within 2 seconds of the pump stopping? If it takes longer, turning
  Circulation off from high would press Jets again and restart the pump.
- When do low and high time out?

The logic is in `esphome/components/tublemetry_display/panel_switch.h` and `.cpp`,
with tests in `tests/test_panel_switches.py`.
