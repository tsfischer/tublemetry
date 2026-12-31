"""power_on_setpoint: what the Setpoint number shows after a restart, before the panel
has flashed a setpoint. Run against the real firmware source."""

from __future__ import annotations

import math

import pytest

from test_injector_firmware import harness, parse, play, pytestmark  # noqa: F401

ON = "power_on_setpoint 100; follow; single;"


def test_left_out_it_stays_unknown(play):
    r = play("follow; single; flash 97; reset_reason 3; panel 100 95; run 5000; report")[-1]
    assert math.isnan(r["number"]) and r["writes"] == 0


def test_power_up_shows_what_the_spa_resets_to(play):
    r = play(ON + "flash 97; panel 100 95; run 5000; report")[-1]
    assert r["number"] == 100
    assert math.isnan(r["detected"])  # still says what the panel really showed
    assert r["presses"] == 0


def test_other_restarts_keep_the_last_value(play):
    r = play(ON + "panel 100 95; set next_dir -1; run 5000; cmd 97; wait; run 9000; reset_reason 3; reboot; run 5000; report")[-1]
    assert (r["panel"], r["number"]) == (97, 97)


def test_a_change_made_at_the_panel_is_remembered_too(play):
    r = play(ON + "panel 100 95; set next_dir -1; run 5000; press down; run 800; press down; run 9000;"
                  "reset_reason 3; reboot; run 5000; report")[-1]
    assert (r["panel"], r["number"]) == (99, 99)


@pytest.mark.parametrize("stored", ["", "flash nan;", "flash 0;", "flash 250;"])
def test_nothing_usable_saved(play, stored):
    r = play(ON + stored + "reset_reason 3; panel 100 95; run 5000; report")[-1]
    assert r["number"] == 100


def test_the_shown_value_is_never_trusted(play):
    """The panel is really at 97. Asking for the 100 already shown must still press."""
    r = play(ON + "panel 97 95; set next_dir 1; run 5000; ask 100; run 2100; wait; report")[-1]
    assert (r["result"], r["panel"], r["number"]) == ("success", 100, 100)


def test_the_panel_corrects_it(play):
    r = play(ON + "panel 97 95; run 5000; press down; run 9000; report")[-1]
    assert (r["panel"], r["number"]) == (97, 97)


def test_saved_only_when_it_changes(play):
    a, b = play(ON + "panel 100 95; run 5000; report; run 600000; report")
    assert (a["writes"], b["writes"]) == (1, 1)
