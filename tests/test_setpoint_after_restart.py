"""After a restart the firmware looks at the setpoint once, with a single Temp press.

If the spa itself restarted (the panel showed Pr) and forgot its setpoint, it is set back to
the number Home Assistant had. If only the ESP32 restarted, the panel is right. Run against
the real firmware source.
"""

from __future__ import annotations

import math

import pytest

from test_injector_firmware import harness, parse, play, pytestmark  # noqa: F401
from test_spa_startup import STEPS, startup

ON = "cold; follow; power_on_setpoint 100; single;"
CHECKED = "run 60000; wait; run 9000; report"


def last(play, script):
    return [r for r in play(script) if "panel" in r][-1]


@pytest.mark.parametrize("next_dir", [1, -1])
def test_spa_that_kept_its_setpoint_gets_one_press(play, next_dir):
    """Seen on the spa on 2027-01-01: set to 80, and still 80 after a 20 s power cut."""
    r = last(play, ON + f"flash 80; panel 80 98; set next_dir {next_dir};" + startup() + CHECKED)
    assert (r["panel"], r["number"], r["detected"], r["presses"]) == (80, 80, 80, 1)


@pytest.mark.parametrize("next_dir", [1, -1])
@pytest.mark.parametrize("forgot_to", [100, 90])
def test_spa_that_forgot_is_set_back(play, next_dir, forgot_to):
    r = last(play, ON + f"flash 97; panel {forgot_to} 98; set next_dir {next_dir};" + startup() + CHECKED)
    assert (r["result"], r["panel"], r["number"], r["detected"]) == ("success", 97, 97, 97)


def test_number_is_right_and_detected_unknown_until_then(play):
    r = last(play, ON + "flash 80; panel 80 98;" + startup() + "report")
    assert r["number"] == 80 and math.isnan(r["detected"]) and r["presses"] == 0


@pytest.mark.parametrize("panel", [97, 90, 100])
def test_only_the_esp32_restarted_so_the_panel_is_right(play, panel):
    for reason in (1, 3):  # USB power looks like a power-up
        r = last(play, ON + f"reset_reason {reason}; flash 97; panel {panel} 98;" + CHECKED)
        assert (r["panel"], r["number"], r["detected"], r["presses"]) == (panel, panel, panel, 1)


def test_setpoint_equal_to_the_water_temperature(play):
    r = last(play, ON + "reset_reason 3; flash 97; panel 98 98;" + CHECKED)
    assert (r["panel"], r["number"], r["presses"]) == (98, 98, 1)


def test_nothing_remembered_means_the_panel_is_right(play):
    """The startup value is only a guess, so it must not be sent to the spa."""
    r = last(play, ON + "panel 90 98;" + startup() + CHECKED)
    assert (r["panel"], r["number"], r["presses"]) == (90, 90, 1)


def test_the_guess_is_not_remembered(play):
    r = last(play, ON + "panel 90 98; run 20000; reboot;" + startup() + CHECKED)
    assert (r["panel"], r["number"]) == (90, 90)


TO_PR = startup(steps=STEPS[:7])
AFTER_PR = "show --; run 120000; show water; run 15000;"


def test_ending_priming_at_the_panel_does_not_hide_a_lost_setpoint(play):
    """One press ends Pr and shows 100. That is the spa's reset value, not a choice."""
    r = last(play, ON + "flash 97; panel 100 98;" + TO_PR + "press up; show --; run 6000;" + AFTER_PR + CHECKED)
    assert (r["panel"], r["number"]) == (97, 97)


@pytest.mark.parametrize("gap", [400, 800, 1200])
def test_a_change_at_the_panel_during_startup_wins(play, gap):
    r = last(play, ON + "flash 97; panel 100 98; set next_dir -1;" + TO_PR + "press up; show --;" +
             f"run {gap}; press up; run {gap}; press up; run 6000;" + AFTER_PR + CHECKED)
    assert (r["panel"], r["number"], r["detected"]) == (98, 98, 98)


def test_a_change_to_the_reset_value_during_startup_wins(play):
    """98, 99, 100: more than one setpoint was shown, so the 100 was chosen."""
    r = last(play, ON + "flash 97; panel 98 98; set next_dir 1;" + TO_PR + "press up; show --; run 800;"
             "press up; run 800; press up; run 6000;" + AFTER_PR + CHECKED)
    assert (r["panel"], r["number"]) == (100, 100)


def test_an_unexpected_setpoint_seen_at_the_panel_is_left_alone(play):
    """Two quick presses can show only the second number, so this may have been a choice."""
    r = last(play, ON + "flash 97; panel 90 98;" + TO_PR + "press up; show --; run 6000;" + AFTER_PR + CHECKED)
    assert (r["panel"], r["number"]) == (90, 90)


def test_a_change_at_the_panel_while_waiting_to_check_wins(play):
    r = last(play, ON + "flash 97; panel 100 98; set next_dir -1;" + startup() +
             "run 10000; press up; run 800; press up; run 800; press up; run 6000;" + CHECKED)
    assert (r["panel"], r["number"], r["presses"]) == (98, 98, 3)


@pytest.mark.parametrize("at", range(0, 9000, 500))
def test_someone_at_the_panel_during_the_check_wins(play, at):
    """They keep pressing until they like it, whatever the firmware was doing."""
    r = last(play, ON + "flash 97; panel 100 98; set next_dir -1;" + startup() + f"run {19_000 + at};" +
             "press up; run 800; press up; run 800; press up; run 9000;" + CHECKED)
    assert r["number"] == r["panel"]


def test_a_command_makes_the_check_unnecessary(play):
    r = last(play, ON + "flash 97; panel 100 98;" + startup(20_000).replace("ask 97", "ask 90") + "wait; run 9000; report; run 60000; report")
    assert (r["panel"], r["number"]) == (90, 90)
    a, b = [x for x in play(ON + "flash 97; panel 100 98;" + startup(20_000) + "wait; run 9000; report; run 60000; report")]
    assert a["presses"] == b["presses"]


def test_spa_restart_while_the_esp32_keeps_running(play):
    r = [x for x in play(ON + "flash 97; panel 97 98; run 60000; report; silent 5000; run 5000; move 100;" +
                         startup() + "report;" + CHECKED)]
    assert (r[0]["number"], r[0]["detected"]) == (97, 97)
    assert r[1]["number"] == 97 and math.isnan(r[1]["detected"])
    assert (r[2]["panel"], r[2]["number"], r[2]["detected"]) == (97, 97, 97)


def test_detected_comes_back_when_the_spa_kept_its_setpoint(play):
    r = last(play, ON + "flash 97; panel 97 98; run 60000; silent 5000; run 5000;" + startup() + CHECKED)
    assert (r["panel"], r["number"], r["detected"], r["presses"]) == (97, 97, 97, 2)


def test_checked_only_once(play):
    r = last(play, ON + "flash 97; panel 97 98;" + startup() + "run 7200000; report")
    assert r["presses"] == 1


def test_dashes_later_on_are_not_a_restart(play):
    """Only right after a start do dashes mean that the spa restarted too."""
    r = last(play, ON + "flash 97; panel 97 98; run 60000; show --; run 60000; show water; run 60000; report")
    assert r["presses"] == 1


def test_dashes_right_after_a_start_are(play):
    r = last(play, ON + "flash 97; panel 100 98; show --; run 60000; show water; run 15000;" + CHECKED)
    assert (r["panel"], r["number"]) == (97, 97)


def test_one_press_even_if_nothing_is_read(play):
    r = last(play, ON + "flash 97; panel 100 98; show water;" + startup() + "set hold 0;" + CHECKED)
    assert r["presses"] == 1 and math.isnan(r["detected"]) and r["panel"] == 100


@pytest.mark.parametrize("script", [
    ON + "flash 97; panel 97 98; show OH; run 120000; report",             # fault
    ON + "flash 97; panel 97 98; show Pr; run 120000; report",             # priming
    ON + "flash 97; panel 97 98; show --; run 120000; report",
    "cold; power_on_setpoint 100; single; flash 97; panel 97 98;" + startup() + "run 120000; report",  # no follow_panel
    "cold; follow; power_on_setpoint 100; flash 97; panel 97 98;" + startup() + "run 120000; report",  # two Temp buttons
])
def test_no_press_when_it_is_not_wanted(play, script):
    assert last(play, script)["presses"] == 0


@pytest.mark.parametrize("at", range(0, 40_000, 2000))
def test_light_and_the_check_stay_apart(play, at):
    """Temp then Light within a few seconds would change the heating mode."""
    r = last(play, ON + "flash 97; panel 100 98;" + startup() + f"run {at}; light; run 2000; jets;" + CHECKED)
    assert (r["lights"], r["jets"], r["mode_changes"], r["panel"]) == (1, 1, 0, 97)


@pytest.mark.parametrize("at", range(10_000, 18_000, 250))
def test_no_check_right_after_light(play, at):
    a, b = play(ON + "flash 97; panel 97 98;" + startup() + f"run {at}; light; run 500; report; run 2400; report")
    if a["lights"] == 0:  # Light is waiting for the check instead
        assert a["presses"] == 1
    else:
        assert a["presses"] == b["presses"]


def test_a_change_is_saved_within_seconds(play):
    """A power cut soon after a change must not bring the old number back."""
    r = last(play, ON + "flash 97; panel 97 98; run 60000; ask 90; run 2100; wait; run 6000; reboot; run 100; report")
    assert r["number"] == 90
