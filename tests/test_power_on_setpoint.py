"""power_on_setpoint and the saved value: what the Setpoint number shows after a restart,
before the panel has flashed a setpoint. Run against the real firmware source."""

from __future__ import annotations

import math

import pytest

from test_injector_firmware import harness, parse, play, pytestmark  # noqa: F401

ON = "power_on_setpoint 100; follow; single;"


def test_left_out_it_stays_unknown(play):
    r = play("follow; single; flash 97; reset_reason 3; panel 100 95; run 5000; report")[-1]
    assert math.isnan(r["number"]) and r["writes"] == 0


def test_it_is_shown_when_nothing_was_saved(play):
    r = play(ON + "panel 100 95; run 5000; report")[-1]
    assert r["number"] == 100
    assert math.isnan(r["detected"])  # still says what the panel really showed
    assert r["presses"] == 0


@pytest.mark.parametrize("reason", [1, 3])  # power-up, software restart
def test_the_last_value_is_kept(play, reason):
    """The VS500Z was still at 80F after a 20 s power cut on 2027-01-01."""
    r = play(ON + f"panel 100 95; set next_dir -1; run 5000; cmd 97; wait; run 9000; reset_reason {reason}; reboot; run 5000; report")[-1]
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
    """The startup value is a guess, so it is not saved until the panel has shown it."""
    a, b, c = play(ON + "panel 100 95; run 5000; report; run 60000; report; run 600000; report")
    assert (a["writes"], b["writes"], c["writes"]) == (0, 1, 1)
