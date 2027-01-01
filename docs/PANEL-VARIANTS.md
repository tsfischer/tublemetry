# Panel Variants: One Temp Button or Two

Balboa VS boards can be set up for two button layouts. The connector is the
same, but **all four button wires change function**, so check which
layout you have before wiring any relays.

> **Firmware status:** both layouts are supported, and both have been used on a spa. The
> single-Temp results are from one VS500Z with a 3-button panel. Use
> `esphome/tublemetry-single-temp.yaml`, not `tublemetry.yaml`: on a single-Temp
> spa, the relay that file uses for "Temp Up" would press **Light**.

## Which layout do I have?

Count the temperature buttons, not the total. Some single-Temp panels have a
fourth button for a blower or second pump.

| RJ45 Pin | T568B Color | Up + Down buttons | Single Temp button |
|----------|-------------|-------------------|--------------------|
| 1 | Orange/White | +5V | +5V |
| 2 | Orange | Temp Up | **Light** |
| 3 | Green/White | Light | **Jets** |
| 4 | Blue | GND | GND |
| 5 | Blue/White | Data | Data |
| 6 | Green | Clock | Clock |
| 7 | Brown/White | Jets | **Unused, or blower/aux** |
| 8 | Brown | Temp Down | **Temp** |

Where each column comes from:

- **Up + Down:** the VS300FL4 this project was developed on.
- **Single Temp:** measured on a VS500Z system (P/N 54368-03) with a 3-button
  panel. [kgstorm/Balboa-GS5xx](https://github.com/kgstorm/Balboa-GS5xx) lists
  the same pinout, with a blower on pin 7.

## Telling the firmware

One setting picks every button pin, because the wiring follows from the panel:

```yaml
tublemetry_display:
  temp_buttons: 1   # 1 = single Temp button, 2 = separate Up and Down
```

| RJ45 Pin | GPIO | `temp_buttons: 1` | `temp_buttons: 2` |
|----------|------|-------------------|-------------------|
| 2 | 19 | Light | Temp Up |
| 3 | 21 | Jets | Light |
| 7 | 22 | not used | Jets |
| 8 | 18 | Temp | Temp Down |

- **Leave it out** for read-only mode, or to keep listing `temp_up_pin` and
  `temp_down_pin` yourself. The two ways cannot be combined.
- **Light and Jets** are pressed with `press_light()` and `press_jets()`; see the
  buttons in `tublemetry-single-temp.yaml`.
- **On/off switches** for the light and the pump: see
  [Light and Circulation](LIGHT-AND-CIRCULATION.md).
- **The Light and Jets relays are optional:** see
  [Which relays do I need?](WIRING-GUIDE.md#which-relays-do-i-need)
- **It also picks the light and pump status bits.** See
  [Status bits](#status-bits-light-and-pump).
- The table lives in `esphome/components/tublemetry_display/panel_layout.py`.

## Status bits: light and pump

Each display frame ends with three status bits. Their meaning differs between the two
spas measured so far:

| Status bit | VS300FL4, Up + Down | VS500Z, 3-button single Temp |
|------------|---------------------|------------------------------|
| 2 (first) | Pump | Unknown, always 0 so far |
| 1 | Light | Pump |
| 0 (last) | Always 0 | **Light** |

The heater flag is the same on both: bit 2 of the first digit.

- **Light** is confirmed: bit 0 followed the spa light.
- **Pump** matched the pump while it ran for heating and filtering, with the light on or
  off. How fast the bit clears when the pump stops has not been measured.
- **The heater flag pulses.** While heating, it was solid for about 6 seconds, then on in
  roughly every other frame. The firmware reports the heater as off only after the flag
  has been clear for a second.

**Unknown: what decides the order.** `temp_buttons: 1` assumes the 3-button order. That
may be wrong for a single-Temp panel with **four** buttons:
[Balboa-GS5xx](https://github.com/kgstorm/Balboa-GS5xx), written for one, uses the
VS300FL4 order. It could depend on the panel, the board or a DIP switch.

To check yours, watch **Hot Tub Light** and **Hot Tub Pump** while you turn each one on
and off at the panel. If they are wrong, please report your board, panel and DIP
switches, and don't use the Light and Circulation switches.

## DIP switches

Balboa's [VS500Z tech sheet][vs500z] (page 6) defines two independent switches:

| Switch | OFF | ON |
|--------|-----|----|
| **A2**: button functions | Unused, Pump 1, Temp, Light | Pump 1, Light, Temp Down, Temp Up |
| **A3**: panel style | Lite Duplex or Digital Duplex (wide) | Mini Panel (small oval, display at one end) |

Balboa numbers the buttons 1 to 4. Matching its lists to the measured pinouts,
buttons 1, 2, 3, 4 are RJ45 pins 7, 3, 8, 2 in both layouts.

**The layout switch is not A2 on every board.** Check the chart inside your
controller's lid:

| Board | Layout switch |
|-------|---------------|
| VS500Z, [VS100][vs100] | A2 |
| [VS501Z][vs501z], [GS501Z][gs501z] | A7 (A2 controls heating modes) |

**Read the switches, but don't change them.** The spa maker set them to match the
panel. Balboa warns that wrong settings can cause damage, and changes other than
A1 only take effect after a persistent memory reset.

### Does the Mini Panel setting matter?

It does not appear to change the button wiring. The spa measured here has A3 ON,
and its pinout matches the wide single-Temp panel shown in Balboa-GS5xx.

Balboa's sheets don't say what A3 changes electrically. The digits decode the same way
with A3 ON, but the [status bits](#status-bits-light-and-pump) are in a different order.
Whether A3 is the reason is **not known**.

## Measurements: single-Temp VS500Z

DC volts, black probe on pin 4. Only A3 was ON. Measured at J2 with the panel
plugged into J1.

| Pin | Idle | Light pressed | Jets pressed | Temp pressed |
|-----|------|---------------|--------------|--------------|
| 1 (+5V) | 4.9V | | | |
| 2 | 0V | **4.9V** | 0V | 0V |
| 3 | not recorded | 0V | **4.9V** | 0V |
| 5 (Data) | 0.06V | | | |
| 6 (Clock) | 0.11V | | | |
| 7 | not recorded | 0V | 0V | 0V |
| 8 | not recorded | 0V | 0V | **4.9V** |

- **Button lines rest at 0V here**, not the ~2.3V to 2.8V measured on the VS300FL4. A
  press still connects the line to +5V.
- **Data and clock averages match this project's captures.** At 4.9V,
  `steady_105F.csv` and `mode_Ec.csv` in `protocol/examples/` average 0.05V to
  0.08V on data and 0.11V to 0.12V on clock. The firmware has since read this spa's
  display correctly.
- **J2 worked as the tap point.** It carried +5V, ground, the button lines, data
  and clock, so no T-splitter was needed. Check J2 on your own board first.

## How a single Temp button behaves

From Balboa's 300-series operation guide (P/N 40839, software v38), with what was
measured on the VS500Z:

- The first press shows the set temperature, which flashes for a few seconds. Measured:
  half a second on, half a second off, for about 4 seconds after the last press.
- Each press while it flashes moves the set temperature 1F, always the same way.
- To go the other way, wait for the water temperature to come back, then start again.
- **Temp followed by Light changes the heating mode. Temp followed by Jets opens
  filter programming.** Software must keep Light and Jets presses well clear of
  Temp presses.

### What the firmware does

A new target from Home Assistant must stay unchanged for 2 seconds first, so clicking the
arrows sends one command, not one per click. A target set while a change is already
running waits for it to finish. Then the firmware:

1. Waits for the normal display, about 3 seconds without a blink.
2. Presses Temp once to show the setpoint. If it is already right, it stops.
3. Presses again and reads which way it moved.
4. Right way: sends the remaining presses in one run, then checks the result.
   Wrong way: goes back to step 1, now 1F further away. It allows three of these
   fresh starts per command, then reports a failure.

Light and Jets wait until the display has gone about 3 seconds without a blink.
They wait out the firmware's own temperature changes, but are dropped after 30
seconds if someone keeps using the panel, the display cannot be read, or a
temperature change is having to retry. **Known limit:** the first blink comes up
to half a second after someone presses Temp on the panel, and a Light or Jets
press in that moment cannot be held back.

The approach follows the [temperature controller in Balboa-GS5xx][gs5-tc] (MIT).

**Measured on the VS500Z:**

- Five temperature commands in a row succeeded on the first try. 80F to 104F took 16
  seconds, and 100F to 88F took 10.
- Presses half a second apart were all counted, up to 23 in a row.
- Setting exactly 80F and exactly 104F worked.
- The spa kept its setpoint (80F) through a power cut of about 20 seconds. Not tested with
  a longer one. An earlier note here said that it resets to 100F. That was wrong: it was
  already at 100F before that power cut.

**Still to confirm on a real spa:**

- Does the direction reverse every time, and how long must you wait first? It never
  started the wrong way in these tests, so the fresh start above is still only tested
  in simulation.
- What does an extra press do at 80F or 104F?
- Can the panel flash a number that isn't the setpoint? Once, the panel was left at 100F
  and the next press made it flash 99, which was also the water temperature. The command
  was for 99F, so it was reported as a success. Five minutes later, with no presses of
  Temp in between, the panel showed 100F again. The cause is **not known**.
- Does the display blank between readings in Economy mode? If so, the firmware
  never sees a quiet panel and will not press anything.

### Keeping the Setpoint number in step with the panel

By default, **Hot Tub Setpoint** is the last temperature set from Home Assistant, and
**Hot Tub Detected Setpoint** is what the panel last showed. If someone changes the
temperature at the panel, only the second one follows. To make both follow:

```yaml
number:
  - platform: tublemetry_display
    setpoint:
      name: "Hot Tub Setpoint"
      follow_panel: true
```

`tublemetry-single-temp.yaml` turns this on. It works with either layout.

- It copies the number. With a single Temp button it also presses Temp once after a
  restart, see [below](#the-setpoint-after-a-restart).
- It doesn't change the number during the firmware's own temperature changes. If one of
  those fails, the number ends up at what the panel last showed.
- After the ESP32 restarts, the number is unknown until the setpoint next flashes, unless
  you set a [startup value](#the-setpoint-after-a-restart).
- A flashing number that could be the water temperature must appear twice before it is
  copied.
- **Leave it off if you use `ha/drift_detection.yaml`.** That alert compares the two
  values, so it would never fire.

### The setpoint after a restart

The panel only shows the setpoint while it flashes, so after a restart the firmware
hasn't seen it. To give **Hot Tub Setpoint** a value straight away:

```yaml
    setpoint:
      name: "Hot Tub Setpoint"
      follow_panel: true
      power_on_setpoint: 100
```

- It shows **the last value it had**, which is saved on the ESP32 a few seconds after every
  change. If nothing has been saved yet, it shows `power_on_setpoint`.
- `power_on_setpoint` should also be what your spa falls back to if it ever forgets its
  setpoint.
- The firmware still checks the panel before changing anything.

`tublemetry-single-temp.yaml` sets it to 100. Left out, the number stays unknown.

**With a single Temp button and `follow_panel`, the firmware then looks once.** After 30
seconds of the normal display, if the setpoint still hasn't been seen, it presses Temp one
time. The first press only makes the setpoint flash. **Hot Tub Detected Setpoint** is
unknown until then. If the two numbers differ:

| What restarted | How it can tell | Which number wins |
|----------------|-----------------|-------------------|
| Only the ESP32 | No `Pr` on the panel | The panel's. The spa kept running, so someone may have changed it |
| The spa too | The panel showed `Pr`, or `--` right after the ESP32 started | The saved one. The spa is set back to it |
| The spa too, and someone then changed the setpoint at the panel | More than one setpoint flashed, or one that isn't `power_on_setpoint` | The panel's |

- It never presses during startup, `Pr`, a fault, or a temperature change, or within 3
  seconds of Light or Jets. Setting a temperature makes the check unnecessary.
- It presses only once, even if the setpoint can't be read.
- **If the setpoint was changed at the panel while the ESP32 was disconnected,** the saved
  number is older than the panel's. Connecting it with the spa's power off looks like a
  spa restart, so the old number would be put back.
- If someone at the panel presses Light or Jets within a few seconds of that one press, the
  spa could change its heating mode or open filter programming.

## What the display shows at power-up

Recorded on the VS500Z:

| Display | How long | Meaning |
|---------|----------|---------|
| `100`, `61`, `43` | 3 seconds each, with blanks between | Software ID. The last number is the version |
| `24` | 6 seconds | Not certain. Possibly the 240V setting |
| `Pr` | Up to about 4 minutes | Priming. Pressing Temp ends it early |
| `--` | 2 minutes | Water temperature not known yet |
| Water temperature | | Normal display |

- **The startup numbers can't be told from temperatures by value**, only by how long they
  last. So after the spa or the ESP32 starts, the first water temperature must stay on
  the display for 10 seconds. After that, 3 seconds is enough.
- **Temperature commands wait** until the startup numbers and `Pr` are gone. An automation
  can set the temperature right after a power cut without ending priming early. While one
  waits, the log says so every 30 seconds (`Holding the change to 97F on purpose`), and
  **Hot Tub Injection Phase** shows `waiting`.
- Light, Jets and the plain **Temp** test button still work during `Pr`, also while a
  temperature command waits.

## Boards this does not apply to

**Don't connect this circuit to SZ or DZ models**, such as the [VS501SZ][vs501sz] and
GS510SZ. They use serial panels instead. On the
[GS510SZ](https://github.com/MagnusPer/Balboa-GS510SZ), +5V is on pin 7, and pins
1 and 2 carry an unidentified 18V peak-to-peak signal that could damage an ESP32.

Whatever your board, measure pin 1 to pin 4 (about 5V) before connecting anything.

[vs500z]: https://balboawater.com/wp-content/uploads/2025/03/VS500Z-120v-GFCI.pdf
[vs501z]: https://www.balboawater.com/wp-content/uploads/2025/03/VS501Z.pdf
[vs501sz]: https://cdn.shopify.com/s/files/1/1751/9347/files/55508_VSP-VS501SZ-AZAJ.pdf
[vs100]: https://balboawater.com/wp-content/uploads/2025/03/VS100.pdf
[gs501z]: https://balboawater.com/wp-content/uploads/2025/03/GS501Z.pdf
[gs5-tc]: https://github.com/kgstorm/Balboa-GS5xx/blob/main/esp32-spa/inputs/temperature_controller.h
