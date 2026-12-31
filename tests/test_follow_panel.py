"""Tests for follow_panel: true (setpoint_follower.h), run against the real firmware
source and the simulated panel in tests/firmware/injector_harness.cpp.

Without it, the Setpoint number is the last value commanded from Home Assistant.
Measured on a VS500Z on 2026-12-31: 104 was commanded, then someone pressed Temp down
to 100 at the panel. Detected Setpoint followed and the number stayed at 104.
"""

from __future__ import annotations

import math

import pytest

from test_injector_firmware import harness, parse, play, pytestmark  # noqa: F401

# Someone at the panel: one press to reveal, then one per degree, about 1 s apart.
FOUR_DOWN = "press down; run 800;" * 5


def last(play, script: str) -> dict:
    return play(script)[-1]


def test_off_by_default(play):
    r = last(play, f"single; panel 103 99; set next_dir 1; run 5000; cmd 104; wait; run 13000; {FOUR_DOWN} run 9000; report")
    assert (r["panel"], r["detected"], r["number"]) == (100, 100, 104)


@pytest.mark.parametrize("phase", range(0, 1000, 125))
def test_number_follows_a_change_at_the_panel(play, phase):
    r = last(play, f"follow; single; panel 103 99; set next_dir 1; set phase {phase}; run 5000; cmd 104; wait; run 13000;"
                   f"{FOUR_DOWN} run 9000; report")
    assert (r["panel"], r["number"]) == (100, 100)


@pytest.mark.parametrize("cut", range(100, 1500, 100))
def test_flashing_cut_short(play, cut):
    """As logged: 100 was confirmed by a single blank before the water temperature came back."""
    for phase in range(0, 1000, 250):
        r = last(play, f"follow; single; panel 104 99; set next_dir -1; set phase {phase}; run 5000; {FOUR_DOWN} run {cut};"
                       "end_set; run 6000; report")
        assert r["detected"] in (100, 101) and r["number"] == r["detected"], f"phase {phase}"


def test_fills_in_after_a_restart(play):
    before, after = play("follow; single; panel 97 99; run 9000; report; press down; run 9000; report")
    assert math.isnan(before["number"])
    assert after["number"] == 97


@pytest.mark.parametrize("phase", range(0, 1000, 125))
def test_setpoint_equal_to_the_water_temperature(play, phase):
    r = last(play, f"follow; panel 98 99; set phase {phase}; run 5000; press up; run 900; press up; run 9000; report")
    assert (r["panel"], r["number"]) == (99, 99)


def test_never_presses_anything(play):
    presses = play(f"follow; single; panel 104 99; run 5000; report; {FOUR_DOWN} report; run 60000; report")
    assert [r["presses"] for r in presses] == [0, 5, 5]


def test_number_does_not_move_during_our_own_sequence(play):
    steps = "run 500; report;" * 16
    rows = play(f"follow; single; panel 90 99; set next_dir 1; run 5000; cmd 90; wait; run 9000; set next_dir 1; cmd 104; {steps} wait; report")
    busy = [r for r in rows if r.get("busy") == 1]
    assert len(busy) > 10 and len({r["detected"] for r in busy}) > 5
    assert {r["number"] for r in busy} == {90}
    assert rows[-1]["number"] == 104


def test_failed_command_ends_on_what_the_panel_shows(play):
    """The panel stops responding part way: the number must not claim the old value."""
    r = last(play, "follow; panel 90 99; run 5000; cmd 90; wait; run 9000; cmd 100; run 4000; set lost_press 100; wait; run 9000; report")
    assert r["result"] == "failed" and 90 < r["panel"] < 100
    assert r["number"] == r["panel"]


@pytest.mark.parametrize("length", [60, 100, 300, 600, 900])
def test_one_stray_blank_is_not_a_setpoint(play, length):
    for gap in (200, 500, 1000, 1500):
        r = last(play, f"follow; panel 104 99; run 9000; cmd 104; wait; run 9000; blank {length}; run {length + gap}; blank {length};"
                       "run 9000; report")
        assert r["number"] == 104, f"gap {gap}"


def test_economy_display_is_not_a_setpoint(play):
    """Ec / blank / water / blank, including while the water temperature changes."""
    r = last(play, "follow; panel 104 99; run 9000; set economy 1; set economy_blank 1; run 20000; set water 98; run 20000;"
                   "set water 97; run 20000; report")
    assert math.isnan(r["number"])
