"""Codes on the display, from lit segments to the Display State sensor.

These run the real firmware. Checking the text alone is not enough: O looks like 0 and I
looks like 1, so "OH" and "ICE" never reach the code that names the state.
"""

from __future__ import annotations

import re

import pytest

from test_injector_firmware import COMPONENT, harness, parse, play, pytestmark  # noqa: F401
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
A, B, D, F, N, Y = 0x77, 0x1F, 0x3D, 0x47, 0x15, 0x3B
FAULTS = {
    "HH": (0, H, H), "OH": (0, O, H), "SA": (0, S, A), "Sb": (0, S, B), "Sn": (0, S, N),
    "HL": (0, H, L), "LF": (0, L, F), "dr": (0, D, R), "dY": (0, D, Y),
}
OTHERS = [
    ((0, E, LOWER_C), "economy"),
    ((0, S, L), "sleep"),
    ((0, S, T), "standby"),
    ((0, P, R), "priming"),
    ((0, DASH, DASH), "startup"),
    ((I, O, O), "temperature"),
    ((0, 0x33, 0x0E), "unknown"),
]


@pytest.mark.parametrize("digits, state", WARNINGS + OTHERS + [(d, c) for c, d in FAULTS.items()])
def test_firmware_names_the_state(play, digits, state):
    shown = " ".join(f"{d:x}" for d in digits)
    assert play(f"single; panel 100 98; run 5000; segments {shown}; run 1000; report")[-1]["state"] == state


@pytest.mark.parametrize("digits, state", [w for w in WARNINGS if not w[0][0] & HEATER]
                         + [(d, c) for c, d in FAULTS.items()])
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


# --- Fault entity and button presses ---

READY = "single; panel 100 98; run 8000;"


def seg(digits) -> str:
    return "segments " + " ".join(f"{d:x}" for d in digits) + ";"


def flash(digits, times: int) -> str:
    return (seg(digits) + "run 500; segments 0 0 0; run 500;") * times


@pytest.mark.parametrize("code", FAULTS)
def test_fault_entity_shows_the_code_until_it_is_over(play, code):
    r = play(READY + "report;" + flash(FAULTS[code], 5) + "report; clear_segments; run 50000; report; run 12000; report")
    assert [x["fault"] for x in r] == ["No", code, code, "No"]


def test_every_fault_has_a_meaning(play):
    source = (COMPONENT / "fault_codes.h").read_text()
    rows = re.findall(r'\{"(\w+)", "(\w+)", "([^"]+)", (true|false)\}', source)
    assert {code for _, code, _, _ in rows} == set(FAULTS) | {"IC"}
    assert all(len(meaning) > 15 for _, _, meaning, _ in rows)
    assert {code for _, code, _, holds in rows if holds == "false"} == {"IC"}


@pytest.mark.parametrize("shown", ["steady", "flashing"])
@pytest.mark.parametrize("code", FAULTS)
def test_no_button_is_pressed_during_a_fault(play, code, shown):
    # Long enough for Sn: it only holds the buttons once the temperature is gone
    fault = seg(FAULTS[code]) + "run 65000;" if shown == "steady" else flash(FAULTS[code], 65)
    more = "run 8000;" if shown == "steady" else flash(FAULTS[code], 8)
    asks = "".join(f"{ask}; {more}" for ask in ("ask 97", "light", "jets", "temp", "refresh", "lamp on", "circ on"))
    r = play(READY + fault + asks + "report")[-1]
    assert (r["presses"], r["lights"], r["jets"], r["panel"]) == (0, 0, 0, 100)
    assert r["result"] == "spa_fault"


def test_a_change_in_progress_stops_when_a_fault_appears(play):
    r = play(READY + "ask 90; run 7000; report;" + seg(FAULTS["dr"]) + "run 60000; report")
    assert r[0]["busy"] == 1 and r[0]["presses"] > 0
    assert r[1]["presses"] <= r[0]["presses"] + 1 and r[1]["busy"] == 0


def test_a_waiting_light_press_is_dropped_not_kept(play):
    r = play(READY + "temp; run 300; light;" + seg(FAULTS["LF"]) + "run 9000; clear_segments; run 90000; report")[-1]
    assert r["lights"] == 0


def test_commands_work_again_afterwards(play):
    r = play(READY + seg(FAULTS["dr"]) + "run 9000; clear_segments; run 65000; ask 97; run 2100; wait; report")[-1]
    assert (r["result"], r["panel"], r["fault"]) == ("success", 97, "No")


def test_freeze_protection_does_not_hold_the_buttons(play):
    r = play(READY + seg((0, I, C)) + "run 9000; light; run 2000; report")[-1]
    assert (r["fault"], r["lights"]) == ("IC", 1)


def test_sn_with_the_temperature_is_reported_but_holds_nothing(play):
    r = play(READY + (seg(FAULTS["Sn"]) + "run 4000; clear_segments; run 4000;") * 10 + "light; run 2000; report")[-1]
    assert (r["fault"], r["lights"]) == ("Sn", 1)


def test_a_glitch_is_not_a_fault(play):
    assert play(READY + seg(FAULTS["HH"]) + "run 120; clear_segments; run 2000; report")[-1]["fault"] == "No"


def test_the_log_says_why_a_press_was_refused(harness):
    import subprocess
    script = "warn;" + READY + seg(FAULTS["HH"]) + "run 9000; ask 97; run 3000"
    log = subprocess.run([str(harness), "script"], input=script.replace(";", "\n"),
                         capture_output=True, text=True, check=True, timeout=120).stderr
    assert "Spa fault HH: Heater overheated" in log
    assert "Not pressing Temp on purpose: the spa shows fault HH" in log
