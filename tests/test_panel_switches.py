"""The Light and Circulation switches, run against the real firmware source.

The simulated pump follows Balboa's guide (low -> high -> off); none of this has
been measured on a spa yet. What the switches do, and why, is written up in
docs/LIGHT-AND-CIRCULATION.md.
"""

from __future__ import annotations

import pytest

from test_injector_firmware import harness, play, pytestmark  # noqa: F401
from test_panel_buttons import load

OFF, LOW, HIGH = 0, 1, 2


def boot(pump=OFF, extra=""):
    return f"panel 100 98; set heater 0; set pump {pump}; {extra}; run 5000;"


def state(r):
    return r["jets"], r["pump"], r["sw_circ"], r["sw_busy"]


# --- circulation --------------------------------------------------------------


def test_unknown_until_the_panel_has_been_read(play):
    before, after = play("panel 100 98; set pump 0; report; run 500; report")
    assert (before["sw_circ"], before["sw_light"]) == (-1, -1)
    assert (after["sw_circ"], after["sw_light"]) == (0, 0)


def test_on_is_one_press_to_low(play):
    r = play(boot() + "circ on; run 9000; report")[-1]
    assert state(r) == (1, LOW, 1, 0)


@pytest.mark.parametrize("pump", [LOW, HIGH])
def test_on_does_nothing_if_already_running(play, pump):
    r = play(boot(pump) + "circ on; run 9000; report")[-1]
    assert state(r) == (0, pump, 1, 0)


@pytest.mark.parametrize("pump,presses", [(LOW, 2), (HIGH, 1), (OFF, 0)])
def test_off_presses_only_as_often_as_needed(play, pump, presses):
    r = play(boot(pump) + "circ off; run 12000; report")[-1]
    assert state(r) == (presses, OFF, 0, 0)


@pytest.mark.parametrize("pump", [LOW, HIGH])
def test_off_while_heating_presses_nothing(play, pump):
    r = play(boot(pump, "set auto 1; set heater 1") + "circ off; run 12000; report")[-1]
    assert state(r) == (0, pump, 1, 0)


def test_off_while_filtering_ends_back_on_low(play):
    """Nothing on the panel says it is filtering, so it has to be tried."""
    r = play(boot(LOW, "set auto 1") + "circ off; run 40000; report")[-1]
    assert state(r) == (2, LOW, 1, 0)


def test_heater_coming_on_after_the_first_press_does_not_leave_it_on_high(play):
    r = play(boot(LOW) + "circ off; run 1000; set auto 1; set heater 1; run 12000; report")[-1]
    assert state(r) == (2, LOW, 1, 0)


def test_heater_coming_on_while_the_press_waits_cancels_it(play):
    r = play(boot(LOW) + "press up; run 700; circ off; run 500; set auto 1; set heater 1; run 15000; report")[-1]
    assert state(r) == (0, LOW, 1, 0)


def test_the_state_follows_the_spa(play):
    script = boot() + "set auto 1; run 1000; report; set auto 0; run 1000; report; panel_jets; run 1000; report"
    assert [state(r) for r in play(script)] == [(0, LOW, 1, 0), (0, OFF, 0, 0), (1, LOW, 1, 0)]


def test_going_through_high_does_not_flicker(play):
    r = play(boot(LOW) + "circ off; run 12000; report")[-1]
    assert r["circ_changes"] == 2  # on at boot, then off


@pytest.mark.parametrize("delay", range(0, 6000, 200))
@pytest.mark.parametrize("pump", [LOW, HIGH])
def test_changing_your_mind_about_off_never_leaves_it_on_high(play, pump, delay):
    r = play(boot(pump) + f"circ off; run {delay}; circ on; run 20000; report")[-1]
    assert (r["sw_circ"], r["sw_busy"]) == (1, 0)
    assert r["pump"] == (pump if r["jets"] == 0 else LOW)


@pytest.mark.parametrize("delay", range(0, 6000, 200))
def test_changing_your_mind_about_on_ends_off(play, delay):
    r = play(boot() + f"circ on; run {delay}; circ off; run 20000; report")[-1]
    assert (r["pump"], r["sw_circ"], r["sw_busy"]) == (OFF, 0, 0)


@pytest.mark.parametrize("delay", range(0, 6000, 200))
def test_asking_twice_is_asking_once(play, delay):
    r = play(boot(LOW) + f"circ off; run {delay}; circ off; run 20000; report")[-1]
    assert state(r) == (2, OFF, 0, 0)


@pytest.mark.parametrize("delay", range(600, 5000, 400))
def test_asking_twice_while_filtering_is_still_one_try(play, delay):
    r = play(boot(LOW, "set auto 1") + f"circ off; run {delay}; circ off; run 20000; report")[-1]
    assert state(r) == (2, LOW, 1, 0)


def test_a_missed_press_is_reported_not_repeated(play):
    r = play(boot() + "set lost_aux 1; circ on; run 12000; report")[-1]
    assert state(r) == (1, OFF, 0, 0)


@pytest.mark.parametrize("status_ms", [0, 500, 1000, 1800])
@pytest.mark.parametrize("pump,want,presses", [(OFF, "on", 1), (HIGH, "off", 1), (LOW, "off", 2)])
def test_slow_status_bits(play, status_ms, pump, want, presses):
    r = play(boot(pump, f"set status_ms {status_ms}") + f"circ {want}; run 15000; report")[-1]
    assert r["jets"] == presses


# --- light --------------------------------------------------------------------


def test_light_on_and_off(play):
    on, again, off = play(boot() + "lamp on; run 5000; report; lamp on; run 5000; report; lamp off; run 5000; report")
    assert [(r["lights"], r["light"], r["sw_light"]) for r in (on, again, off)] == [(1, 1, 1), (1, 1, 1), (2, 0, 0)]


def test_light_ignores_the_heater(play):
    r = play(boot(LOW, "set auto 1; set heater 1") + "lamp on; run 5000; lamp off; run 5000; report")[-1]
    assert (r["lights"], r["light"]) == (2, 0)


def test_both_switches_at_once(play):
    r = play(boot(LOW) + "lamp on; circ off; run 20000; report")[-1]
    assert (r["light"], r["pump"], r["lights"], r["jets"], r["sw_busy"]) == (1, OFF, 1, 2, 0)


# --- sharing the panel --------------------------------------------------------


@pytest.mark.parametrize("phase", range(0, 1000, 250))
def test_never_presses_while_the_setpoint_flashes(play, phase):
    for delay in range(700, 5000, 200):
        r = play(boot(LOW, f"set phase {phase}") + f"press up; run {delay}; circ off; lamp on; run 25000; report")[-1]
        assert (r["mode_changes"], r["pump"], r["light"]) == (0, OFF, 1), f"delay {delay}"


@pytest.mark.parametrize("delay", range(0, 16_000, 1000))
def test_alongside_our_own_temperature_change(play, delay):
    r = play(boot(LOW) + f"cmd 103; run {delay}; circ off; run 40000; report")[-1]
    assert (r["mode_changes"], r["panel"], r["pump"], r["sw_circ"], r["sw_busy"]) == (0, 103, OFF, 0, 0)


def test_temperature_change_between_the_two_presses(play):
    r = play(boot(LOW) + "circ off; run 1500; cmd 103; run 60000; report")[-1]
    assert (r["mode_changes"], r["panel"], r["result"], state(r)) == (0, 103, "success", (2, OFF, 0, 0))


def test_someone_switches_it_first_so_the_press_is_taken_back(play):
    r = play(boot() + "press up; run 700; circ on; lamp on; run 300; end_set; panel_jets; panel_light;"
             "run 15000; report")[-1]
    assert (state(r), r["lights"], r["light"]) == ((1, LOW, 1, 0), 1, 1)


def test_changing_your_mind_while_it_waits_presses_nothing(play):
    r = play(boot() + "press up; run 700; circ on; run 1000; circ off; run 15000; report")[-1]
    assert state(r) == (0, OFF, 0, 0)


def test_taking_a_press_back_leaves_a_jets_button_press_alone(play):
    r = play(boot() + "press up; run 700; circ on; jets; run 1000; circ off; run 1000; report; run 15000; report")
    assert r[0]["jets"] == 0
    assert r[1]["jets"] == 1


def test_gives_up_if_the_display_cannot_be_read(play):
    script = boot() + "silent 40000; run 1000; circ on; lamp on; run 60000; report; circ on; run 9000; report"
    lost, later = play(script)
    assert (lost["jets"], lost["lights"], lost["sw_busy"]) == (0, 0, 0)
    assert state(later) == (1, LOW, 1, 0)


def test_an_old_reading_is_not_trusted(play):
    """The pump came on while there were no frames; "off" must still turn it off."""
    r = play(boot() + "silent 5000; run 1000; panel_jets; run 1000; circ off; run 25000; report")[-1]
    assert state(r) == (3, OFF, 0, 0)


def test_gives_up_if_the_panel_stays_in_use(play):
    presses = "press up; run 1500;" * 24
    r = play(boot() + f"press up; run 700; circ on; {presses} run 30000; report")[-1]
    assert state(r) == (0, OFF, 0, 0)


def test_abort_drops_the_request(play):
    r = play(boot() + "press up; run 700; circ on; run 100; abort; run 20000; report")[-1]
    assert state(r) == (0, OFF, 0, 0)


# --- the ready-made config ----------------------------------------------------


def test_the_single_temp_config_has_both_switches():
    (switches,) = load("tublemetry-single-temp.yaml")["switch"]
    assert switches["platform"] == "tublemetry_display"
    assert {switches["light"]["name"], switches["circulation"]["name"]} == {"Hot Tub Light", "Hot Tub Circulation"}
