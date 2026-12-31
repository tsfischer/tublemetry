"""Setting the number in Home Assistant, run against the real firmware source.

The arrows on HA's number box send a command for every step. The firmware used to
start on the first one and refuse the rest.
"""

from __future__ import annotations

import pytest

from test_injector_firmware import harness, parse, play, pytestmark  # noqa: F401

SINGLE = "single; panel 100 95; set next_dir {way}; run 5000;"
DOWN = SINGLE.format(way=-1)


def test_nothing_is_pressed_until_it_settles(play):
    before, after = play(DOWN + "ask 97; run 1900; report; run 2000; report")
    assert (before["presses"], before["busy"]) == (0, 0)
    assert after["presses"] > 0


@pytest.mark.parametrize("gap", [50, 300, 700, 1500, 1900])
def test_arrow_clicks_become_one_command(play, gap):
    clicks = "".join(f"ask {t}; run {gap};" for t in (99, 98, 97, 96))
    mid, end = play(DOWN + clicks + "report; run 2100; wait; report")
    assert mid["presses"] == 0
    assert (end["result"], end["panel"], end["number"]) == ("success", 96, 96)
    assert end["presses"] == 5  # one to reveal, then one per degree


def test_clicking_back_to_where_it_was_changes_nothing(play):
    r = play(DOWN + "cmd 100; wait; run 9000; report; ask 99; run 400; ask 100; run 9000; report")
    before, after = [x for x in r if "panel" in x]
    assert (after["panel"], after["presses"]) == (100, before["presses"])


@pytest.mark.parametrize("delay", range(0, 9000, 750))
def test_new_target_during_a_change_runs_next(play, delay):
    r = play(DOWN + f"ask 94; run 2100; run {delay}; ask 98; run 2100; wait; run 2100; wait; run 6000; report")[-1]
    assert (r["result"], r["panel"], r["number"]) == ("success", 98, 98)


def test_two_button_panel(play):
    r = play("panel 100 95; run 5000; ask 101; run 300; ask 102; run 300; ask 103; run 2100; wait; report")[-1]
    assert (r["result"], r["panel"], r["number"]) == ("success", 103, 103)


@pytest.mark.parametrize("target", [79, 105])
def test_out_of_range_is_still_refused(play, target):
    r = play(DOWN + f"ask {target}; run 9000; report")[-1]
    assert (r["panel"], r["presses"]) == (100, 0)


def test_abort_drops_a_waiting_target(play):
    r = play(DOWN + "ask 97; run 1000; abort; run 9000; report")[-1]
    assert (r["panel"], r["presses"]) == (100, 0)


def test_works_with_light_pressed_while_it_settles(play):
    r = play(DOWN + "ask 97; run 1000; light; run 1100; wait; run 5000; wait; report")[-1]
    assert (r["panel"], r["lights"], r["mode_changes"]) == (97, 1, 0)


def test_panel_change_while_settling_does_not_overwrite_the_request(play):
    """follow_panel must leave the number alone while a request is waiting."""
    r = play("follow;" + DOWN + "cmd 100; wait; run 9000; set next_dir -1; press down; run 700; ask 97; press down; run 1900;"
             "report; run 200; wait; run 12000; wait; report")
    waiting, end = [x for x in r if "panel" in x]
    assert (waiting["detected"], waiting["number"], waiting["busy"]) == (99, 100, 0)
    assert end["panel"] == end["number"] == 97
