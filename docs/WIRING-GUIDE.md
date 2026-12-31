# Tublemetry Wiring Guide

## Overview

```
                    RJ45 T-Splitter
                    ┌─────────────┐
  VS300FL4 (J1) ───┤             ├─── Topside Panel (VL-series)
                    │   Tap Out   │
                    └──────┬──────┘
                           │
                    Terminal Block
                           │
            ┌──────────────┼──────────────┐
            │              │              │
      ┌─────┴─────┐  ┌────┴────┐  ┌──────┴──────┐
      │  Display   │  │  Power  │  │   Button    │
      │  Reading   │  │  & GND  │  │  Injection  │
      │ (inputs)   │  │         │  │ (outputs)   │
      └─────┬─────┘  └────┬────┘  └──────┬──────┘
            │              │              │
            └──────────────┼──────────────┘
                           │
                      ┌────┴────┐
                      │  ESP32  │
                      └─────────┘
```

If your board has a spare J2 jack, you may be able to tap there and leave the panel in
J1, with no splitter. That worked on the VS500Z measured in
[Panel Variants](PANEL-VARIANTS.md#measurements-single-temp-vs500z). Measure J2 on your
own board first.

## Which relays do I need?

**Count the temperature buttons on your panel first.** The four button wires change
function between the two layouts. See [Panel Variants](PANEL-VARIANTS.md).

| | Separate Up and Down | Single Temp button |
|---|---|---|
| Config file | `tublemetry.yaml` | `tublemetry-single-temp.yaml` |
| Read the display only | No relays | No relays |
| Change the temperature | A and B | A |
| Light (**optional**) | C | B |
| Jets (**optional**) | D | C |

**The Light and Jets relays are optional.** Temperature control works without them.
If you leave one out, remove its button and switch from your config, so that Home
Assistant doesn't show a control that does nothing. You can add it later without
changing the rest of the circuit. The Circulation switch works by pressing Jets, so it
needs the Jets relay.

`tublemetry.yaml` has no Light or Jets controls. To add them with separate Up and Down
buttons, see [Light and Circulation](LIGHT-AND-CIRCULATION.md#setup).

## RJ45 Pinout

| Pin | Color | Up + Down buttons | Single Temp button | Connects to |
|-----|-------|-------------------|--------------------|-------------|
| 1 | Orange/White | **+5V Power** | **+5V Power** | ESP32 VIN and all photorelay commons |
| 2 | Orange | **Temp Up** | Light (optional) | Photorelay B, from GPIO19 |
| 3 | Green/White | Lights (optional) | Jets (optional) | Photorelay C, from GPIO21 |
| 4 | Blue | **Ground** | **Ground** | ESP32 GND |
| 5 | Blue/White | **Data** | **Data** | Voltage divider, then GPIO17 |
| 6 | Green | **Clock** | **Clock** | Voltage divider, then GPIO16 |
| 7 | Brown/White | Jets (optional) | Not used | Photorelay D, from GPIO22 |
| 8 | Brown | **Temp Down** | **Temp** | Photorelay A, from GPIO18 |

Each relay always goes to the same pin. Only the button it presses changes, and the
config sets which: `temp_buttons` in `tublemetry-single-temp.yaml`, or `temp_up_pin` and
`temp_down_pin` in `tublemetry.yaml`.

## Wiring Sections

### 1. Power — Direct from RJ45 Pin 1

```
RJ45 Pin 1 (+5V) ──┬─── ESP32 5V / VIN
                   ├─── C1: 220µF (+ to rail)
                   ├─── C2: 220µF (+ to rail)
                   └─── C3: 100µF (+ to rail)
RJ45 Pin 4 (GND) ──┴─── ESP32 GND
                   (all cap - legs here)
```

Total bulk capacitance: 540µF. Place all three caps as close to the ESP32 VIN/GND pins as possible. + legs to the +5V rail, - legs to GND.

**Capacity check:**
- ESP32 with WiFi LIGHT power save: ~30-50mA average
- ESP32 WiFi TX spikes to ~500mA for ~2ms; 540µF covers the ~300mA deficit without drooping below 4.5V

### 2. Ground

```
RJ45 Pin 4 (Blue) ──────── ESP32 GND
```

Pin 4 is the common ground reference for the entire circuit. The voltage dividers, capacitor - legs and photorelay LEDs all return to it.

### 3. Display Reading — Voltage Dividers (5V → 3.3V)

The clock and data signals from the controller are 5V logic. The ESP32 GPIO inputs are 3.3V tolerant but 5V will damage them. Two voltage dividers step the signals down.

```
                 10kΩ
Pin 6 (Clock) ──┤├──┬── GPIO16 (clock_pin)
                     │
                20kΩ │
                 ┤├──┘
                 │
                GND (ESP32 GND = Pin 4)


                 10kΩ
Pin 5 (Data) ───┤├──┬── GPIO17 (data_pin)
                     │
                20kΩ │
                 ┤├──┘
                 │
                GND (ESP32 GND = Pin 4)
```

**Resistor values:** Any 1:2 ratio works. Options:
- 10kΩ + 20kΩ (ideal)
- 1kΩ + 2.2kΩ (fine, slightly more current draw)
- 4.7kΩ + 10kΩ (close enough — gives 3.3V at 5V input)
- 3.3kΩ + 6.8kΩ (also works)

**Output voltage:** Vout = 5V × R2/(R1+R2) = 5V × 20k/30k = 3.33V ✓

**Important:** The ESP32 has internal pull-downs enabled on GPIO16 and GPIO17 (configured in YAML). This prevents noise when the display cable is not connected.

### 4. Button Injection — Photorelays (AQY212EH)

Each photorelay acts as a normally-open switch between +5V (RJ45 Pin 1) and the button line. When the ESP32 drives the GPIO high, the internal LED turns on, the photorelay closes, and the voltage jump on the button line registers as a button press.


**AQY212EH pinout (DIP-4):**
```
        ┌──────┐
  1 ──┤ +  LED │
  2 ──┤ -     ├── 3   (switch common)
        │      ├── 4   (switch output)
        └──────┘
```

Every photorelay is wired the same way. Build only the ones you need:

```
              330Ω         AQY212EH
GPIO ────────┤├──── Pin 1 (LED +)
                    Pin 2 (LED -) ──── GND

                    Pin 3 ──── RJ45 Pin 1 (+5V)
                    Pin 4 ──── RJ45 button pin
```

| Photorelay | GPIO | RJ45 button pin | Up + Down buttons | Single Temp button |
|------------|------|-----------------|-------------------|--------------------|
| A | GPIO18 | 8 (Brown) | Temp Down | Temp |
| B | GPIO19 | 2 (Orange) | Temp Up | Light (optional) |
| C | GPIO21 | 3 (Green/White) | Lights (optional) | Jets (optional) |
| D | GPIO22 | 7 (Brown/White) | Jets (optional) | Not used |

**LED resistor calculation:**
- ESP32 GPIO output: 3.3V
- AQY212EH LED forward voltage: ~1.2V
- Target LED current: ~5mA (minimum to switch is 3mA, 5mA gives margin)
- R = (3.3V - 1.2V) / 5mA = **420Ω** → use 330Ω (6.4mA, well within 50mA max)

**How it simulates a button press:**
- Idle: button line sits at ~2.3V on the VS300FL4 (pulled by controller's ADC circuit), or 0V on the single-Temp VS500Z that was measured
- Press: photorelay closes, connecting +5V to the button line → voltage jumps to 4.7V or more
- Controller's ADC reads the voltage spike as a button press

## ESP32 GPIO Summary

| GPIO  | Direction | Function     | Connected To                          |
|-------|-----------|-------------|---------------------------------------|
| GPIO16| Input     | Clock       | RJ45 Pin 6 via voltage divider        |
| GPIO17| Input     | Data        | RJ45 Pin 5 via voltage divider        |
| GPIO18| Output    | RJ45 Pin 8  | Photorelay A LED (330Ω)               |
| GPIO19| Output    | RJ45 Pin 2  | Photorelay B LED (330Ω)               |
| GPIO21| Output    | RJ45 Pin 3  | Photorelay C LED (330Ω), if fitted    |
| GPIO22| Output    | RJ45 Pin 7  | Photorelay D LED (330Ω), if fitted    |
| VIN   | Power in  | 5V supply   | RJ45 Pin 1 (+5V)                      |
| GND   | —         | Common GND  | RJ45 Pin 4                            |

## Pre-Power Checklist

Run through this BEFORE connecting to the tub. Turn off the spa's breaker while you
connect or change wires.

- [ ] **One 5V source only:** never connect USB while RJ45 Pin 1 feeds the ESP32's VIN. To use USB, disconnect the wire from Pin 1 to VIN first
- [ ] **Power wired:** RJ45 Pin 1 (+5V) → ESP32 VIN, RJ45 Pin 4 (GND) → ESP32 GND
- [ ] **Bulk caps installed:** 2x 220µF + 1x 100µF in parallel across VIN/GND, + legs to +5V rail
- [ ] **Rail voltage:** measure ESP32 VIN to GND = 5V ± 0.25V with tub powered on
- [ ] **Voltage dividers built:** both tested with multimeter — 5V input → 3.0–3.5V output
- [ ] **Clock divider connected:** RJ45 Pin 6 → divider → GPIO16
- [ ] **Data divider connected:** RJ45 Pin 5 → divider → GPIO17
- [ ] **Each photorelay wired:** GPIO → 330Ω → LED+ (pin 1), LED- (pin 2) → GND, switch pin 3 → RJ45 Pin 1 (+5V), switch pin 4 → its RJ45 button pin
- [ ] **Relays match the panel:** button pins checked against [Panel Variants](PANEL-VARIANTS.md), and the config file is the one for your panel
- [ ] **Relays you left out:** their buttons and switches are removed from the config
- [ ] **No shorts:** continuity between Pin 1 and Pin 4 should be open
- [ ] **No crossed wires:** clock → GPIO16 (not 17), data → GPIO17 (not 16)
- [ ] **Topside panel still works:** with just the T-splitter and terminal blocks (no ESP32), panel displays normally

## Verification Steps (After Power-On)

It's easier to find a mistake if you add one part at a time:

1. Display reading, with only pins 4, 5 and 6 connected and the ESP32 on USB.
2. One relay at a time. RJ45 Pin 1 can feed the relay commons while the ESP32 is still
   on USB, as long as it is not connected to VIN.
3. Power from RJ45 Pin 1, with the capacitors in and USB unplugged.

### Step 1: Display Reading
In HA, **Hot Tub Display** should match the panel, and **Hot Tub Temperature** should show the water temperature.

To watch it in the log, set `level: DEBUG` under `logger:` and flash again. At the default `INFO` level these lines are left out:
```
[D][tublemetry_display]: Display: '104' (raw: ..., frame #1234)
[D][tublemetry_display]: Water temperature: 104F
```

If you see `Frame checksum failed` or `Partial frame dropped`, the voltage divider output may be noisy, or a connection may be loose. If it happens only while the spa light is on, see [Status bits](PANEL-VARIANTS.md#status-bits-light-and-pump).

If the log shows nothing about the display at all, or the last value never changes, no complete frames are arriving. Check the jumpers at the ESP32 end first, then whether the clock and data wires are swapped.

### Step 2: Button Injection
In HA, set **Hot Tub Setpoint** to something different (e.g., 99°F). Watch the serial log for:
```
[I][button_injector]: Starting sequence #1: target 99F — probing setpoint
[I][button_injector]: Probed setpoint: 104F (flash after probe press)
[I][button_injector]: Adjusting: 5 down-presses from 104F to 99F
[I][button_injector]: Verified: confirmed setpoint 99F == target -- success
```
Watch the topside panel — the display should flash as the setpoint changes.

That log is from a panel with separate Up and Down buttons. With a single Temp button,
the firmware waits for a steady display first, and logs which way the button is moving
the setpoint before it sends the rest of the presses. See
[What the firmware does](PANEL-VARIANTS.md#what-the-firmware-does).

If you fitted the Light and Jets relays, press **Hot Tub Light Button** and **Hot Tub
Jets Button** once each and check that the spa responds. Then try the switches. See
[how they behave and what has been tested](LIGHT-AND-CIRCULATION.md#tested-on-a-real-spa).

### Step 3: Closed-Loop Verification
After a button sequence completes, the display should show the new setpoint briefly, then return to showing actual water temperature. In HA, **Hot Tub Detected Setpoint** should show the new setpoint and **Hot Tub Temperature** the water.

## Troubleshooting

| Symptom | Likely Cause | Fix |
|---------|-------------|-----|
| No display data (all sensors blank) | Clock/data not connected or swapped | Check GPIO16=clock, GPIO17=data. Check voltage divider output with multimeter |
| `Frame checksum failed` or `Partial frame dropped` in the log | Signal noise or incorrect voltage level | Check divider output is 3.0-3.5V. Try shorter wires. |
| Display shows garbage after connecting | ESP32 loading the signal lines | Check voltage dividers are correct — direct 5V to GPIO will also cause this |
| Phantom button presses | Noise on button lines or wrong photorelay wiring | Verify photorelays are fully open when GPIO is LOW. Check for stray connections |
| The wrong button is pressed | Config is for the other panel layout | Count the Temp buttons, then use the matching config file. See [Panel Variants](PANEL-VARIANTS.md) |
| Button press has no effect | Wrong RJ45 pin, photorelay not switching | Check the button pins for your panel in [the pinout](#rj45-pinout). Check LED resistor. Test photorelay with multimeter (resistance across pins 3-4 should drop when GPIO is driven high) |
| One relay does nothing, but its RJ45 wires are right | Relay LED side: missing ground wire, or a jumper one column off | Briefly bridge the relay's pins 3 and 4. If the spa responds, that side is good. Then connect the LED resistor to 3.3V instead of the GPIO. If nothing happens, check the relay's LED side, starting with its ground wire |
| ESP32 boot loops | Power issue or short | Disconnect all RJ45 wires, verify ESP32 boots on USB alone. Reconnect one section at a time |
| WiFi disconnects frequently | ESP32 antenna too close to pump motor | Reposition ESP32 or add a small antenna extension |

## Wire Colors Reference (for your notes)

Fill in as you wire — helps when debugging later:

| Connection | Wire Color Used |
|-----------|----------------|
| GND (Pin 4 → GND bus) | _____________ |
| Clock (Pin 6 → divider) | _____________ |
| Data (Pin 5 → divider) | _____________ |
| +5V (Pin 1 → ESP32 VIN + relay commons) | _____________ |
| Pin 8 → relay A | _____________ |
| Pin 2 → relay B | _____________ |
| Pin 3 → relay C (if fitted) | _____________ |
| Pin 7 → relay D (if fitted) | _____________ |
| GPIO16 → divider output | _____________ |
| GPIO17 → divider output | _____________ |
| GPIO18 → relay A resistor | _____________ |
| GPIO19 → relay B resistor | _____________ |
| GPIO21 → relay C resistor (if fitted) | _____________ |
| GPIO22 → relay D resistor (if fitted) | _____________ |
