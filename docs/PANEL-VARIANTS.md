# Panel Variants: One Temp Button or Two

Balboa VS boards can be set up for two button layouts. The connector is the
same, but **all four button wires change function**, so check which
layout you have before wiring any relays.

> **Firmware status:** the firmware currently supports only the Up + Down
> layout. On a single-Temp spa, reading the display should work (not yet tested),
> but do not connect the relays. The relay the firmware uses for "Temp Up" would
> press **Light**.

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

Balboa's sheets don't say what A3 changes electrically. Whether it affects the
display data is **not confirmed yet**.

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
  0.08V on data and 0.11V to 0.12V on clock. This suggests the same signal but
  doesn't prove it.
- **J2 worked as the tap point.** It carried +5V, ground, the button lines, data
  and clock, so no T-splitter was needed. Check J2 on your own board first.

## How a single Temp button behaves

From Balboa's 300-series operation guide (P/N 40839, software v38), not yet
tested here:

- The first press shows the set temperature, which flashes for about 3 seconds.
- Each press while it flashes moves the set temperature one way.
- To go the other way, wait for the water temperature to come back, then start again.
- **Temp followed by Light changes the heating mode. Temp followed by Jets opens
  filter programming.** Software must keep Light and Jets presses well clear of
  Temp presses.

The [temperature controller in Balboa-GS5xx][gs5-tc] (MIT) already handles a
single Temp button and is a useful reference.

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
