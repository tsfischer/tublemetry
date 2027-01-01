"""Codes on the display, from lit segments to the Display State sensor.

These run the real firmware. Checking the text alone is not enough: O looks like 0 and I
looks like 1, so "OH" and "ICE" never reach the code that names the state.
"""

from __future__ import annotations

import pytest

from test_injector_firmware import harness, parse, play, pytestmark  # noqa: F401
from tublemetry.decode import decode_7seg
from tublemetry.display_state import DisplayState, update_display

# Segments a to g are bits 6 to 0
O, H, I, C, E = 0x7E, 0x37, 0x30, 0x4E, 0x4F
S, L, T, LOWER_C, P, R, DASH = 0x5B, 0x0E, 0x0F, 0x0D, 0x67, 0x05, 0x01
HEATER = 0x04  # shares the first digit

WARNINGS = [
    ((0, O, H), "OH"),
    ((HEATER, O, H), "OH"),
    ((I, C, E), "ICE"),
    ((I | HEATER, C, E), "ICE"),
    ((0, I, C), "ICE"),
    ((I, LOWER_C, E), "ICE"),
    ((0, I, LOWER_C), "ICE"),
]
OTHERS = [
    ((0, E, LOWER_C), "economy"),
    ((0, S, L), "sleep"),
    ((0, S, T), "standby"),
    ((0, P, R), "priming"),
    ((0, DASH, DASH), "startup"),
    ((I, O, O), "temperature"),
    ((0, 0x33, 0x0E), "unknown"),
]


@pytest.mark.parametrize("digits, state", WARNINGS + OTHERS)
def test_firmware_names_the_state(play, digits, state):
    shown = " ".join(f"{d:x}" for d in digits)
    assert play(f"single; panel 100 98; run 5000; segments {shown}; run 1000; report")[-1]["state"] == state


@pytest.mark.parametrize("digits, state", [w for w in WARNINGS if not w[0][0] & HEATER])
def test_python_copy_agrees(digits, state):
    text = "".join(decode_7seg(d)[0] for d in digits)
    before = DisplayState(temperature=98.0, display_state="temperature", confidence="normal")
    after = update_display(before, text)
    assert (after.display_state, after.temperature) == (state, 98.0)


@pytest.mark.parametrize("digits", [(0, O, H), (I, C, E), (0, I, C)])
def test_a_warning_is_never_a_temperature(play, digits):
    shown = " ".join(f"{d:x}" for d in digits)
    r = play(f"single; panel 100 98; run 5000; segments {shown}; run 60000; report")[-1]
    assert r["water"] == 98
