"""Setpoint control with ONE Temp button, run against the real firmware source.

The simulated panel follows Balboa's operation guide: the first press reveals the
setpoint, later presses move it one way while it flashes, and the next time it
flashes it moves the other way. None of that has been measured on a spa yet, so
these tests also cover panels that do not behave that way: the firmware may give
up on those, but it must say so and must not stray far.
"""

from __future__ import annotations

import subprocess
from concurrent.futures import ThreadPoolExecutor

import pytest

from test_injector_firmware import harness, parse, play, pytestmark  # noqa: F401

FAULTS = [
    "none", "lost_press", "lost_press_30", "lost_wake", "double_step", "dropout", "stall",
    "stray_blank", "economy", "economy_blank", "dead_buttons", "people", "reboots",
    "random_direction", "never_turns", "turns_at_limit",
]


@pytest.fixture(scope="module")
def bulk(harness) -> dict[str, dict]:
    jobs = {"sweep_unknown": ["sweep", "0", "500"], "sweep_known": ["sweep", "1", "500"]}
    jobs |= {f: ["fuzz", "300", f] for f in FAULTS}

    def run(args: list[str]) -> dict:
        res = subprocess.run([str(harness), *args, "single"], capture_output=True, text=True, check=True, timeout=300)
        return parse(res.stdout.strip())

    with ThreadPoolExecutor(max_workers=6) as pool:
        return dict(zip(jobs, pool.map(run, jobs.values())))


def phases(r: dict) -> list[str]:
    return r["phases"].split(",")


@pytest.mark.parametrize("phase", range(0, 1000, 125))
@pytest.mark.parametrize("start,target", [(90, 104), (104, 90), (100, 101), (101, 100), (98, 100)])
def test_right_direction_goes_straight_there(play, start, target, phase):
    way = 1 if target > start else -1
    r = play(f"single; panel {start} 95; set next_dir {way}; set phase {phase}; run 5000; cmd {target}; wait; report")[-1]
    assert (r["result"], r["panel"], r["number"]) == ("success", target, target)
    assert r["presses"] == 1 + abs(target - start)  # one to reveal, then one per degree
    assert (r["lowest"], r["highest"]) == (min(start, target), max(start, target))
    assert phases(r).count("probing") == 1


@pytest.mark.parametrize("phase", range(0, 1000, 125))
@pytest.mark.parametrize("start,target", [(90, 104), (104, 90), (100, 101), (101, 100), (98, 100)])
def test_wrong_direction_costs_one_degree_and_one_fresh_start(play, start, target, phase):
    way = 1 if target > start else -1
    r = play(f"single; panel {start} 95; set next_dir {-way}; set phase {phase}; run 5000; cmd {target}; wait; report")[-1]
    assert (r["result"], r["panel"], r["number"]) == ("success", target, target)
    assert "retrying" not in phases(r)
    assert min(start, target) - 1 <= r["lowest"] and r["highest"] <= max(start, target) + 1


def test_direction_is_read_before_the_run_of_presses(play):
    r = play("single; panel 90 95; set next_dir 1; run 5000; cmd 95; wait; report")[-1]
    assert phases(r)[:5] == ["waiting", "probing", "finding_direction", "adjusting", "verifying"]


@pytest.mark.parametrize("next_dir", [1, -1])
def test_already_there_uses_one_revealing_press_then_none(play, next_dir):
    first, second = [r for r in play(
        f"single; panel 100 95; set next_dir {next_dir}; run 5000; cmd 100; wait; report;"
        "run 8000; cmd 100; wait; report") if "panel" in r]
    assert (first["result"], first["panel"], first["presses"]) == ("success", 100, 1)
    assert (second["result"], second["panel"], second["presses"]) == ("success", 100, 0)


@pytest.mark.parametrize("next_dir", [1, -1])
def test_three_second_flash_is_long_enough(play, next_dir):
    """The 4.25 s in the simulator was measured on a two-button panel; Balboa's guide says 3 s."""
    for phase in range(0, 1000, 50):
        for reg in (20, 150, 250):
            r = play(f"single; panel 98 95; set hold 3000; set reg {reg}; set next_dir {next_dir}; set phase {phase};"
                     "run 5000; cmd 102; wait; report")[-1]
            assert (r["result"], r["panel"]) == ("success", 102), f"phase {phase} reg {reg}"
            assert 97 <= r["lowest"] and r["highest"] <= 102, f"phase {phase} reg {reg}"


def test_stall_during_the_run_does_not_send_it_the_wrong_way(play):
    """If the flash ends mid-run, the leftover presses would move the other way."""
    for at in range(0, 12_000, 250):
        r = play(f"single; panel 90 95; set next_dir 1; run 5000; cmd 104; run {at}; set stall 5000; wait; report")[-1]
        assert (r["result"], r["panel"]) == ("success", 104), f"stall at {at}"
        assert r["lowest"] >= 89, f"stall at {at}"


@pytest.mark.parametrize("delay", range(100, 4000, 300))
def test_waits_for_someone_using_the_panel(play, delay):
    r = play(f"single; panel 100 95; run 5000; press up; run 400; press up; run {delay}; cmd 100; wait; report")[-1]
    assert (r["result"], r["panel"]) == ("success", 100)
    assert phases(r)[0] == "waiting"


@pytest.mark.parametrize("button", ["light", "jets"])
def test_temp_is_kept_apart_from_light_and_jets(play, button):
    for delay in range(100, 1900, 100):  # checked 1.5 s later, so within 3 s of the press
        soon, end = play(f"single; panel 100 95; run 5000; {button}; run {delay}; cmd 103; run 1500; report;"
                         "wait; report")[-2:]
        assert (soon["presses"], end["mode_changes"], end["panel"]) == (0, 0, 103), f"delay {delay}"


@pytest.mark.parametrize("button,count", [("light", "lights"), ("jets", "jets")])
def test_light_and_jets_wait_for_the_temp_sequence(play, button, count):
    for delay in range(0, 24_000, 250):
        r = play(f"single; panel 100 95; run 5000; cmd 103; run {delay}; {button}; wait; run 10000; report")[-1]
        assert (r[count], r["mode_changes"], r["panel"]) == (1, 0, 103), f"delay {delay}"


def test_light_waits_out_even_the_longest_change(play):
    """24F, starting the wrong way: over 30 s, and nothing is wrong."""
    r = play("single; panel 80 95; set next_dir -1; run 5000; cmd 104; light; wait; run 10000; report")[-1]
    assert r["ms"] > 30_000 - 5_000
    assert (r["lights"], r["mode_changes"], r["panel"]) == (1, 0, 104)


def test_test_press_and_refresh_reveal_without_changing(play):
    for op in ("temp", "refresh"):
        r = play(f"single; panel 100 95; run 5000; {op}; wait; run 6000; report")[-1]
        assert (r["presses"], r["panel"]) == (1, 100), op


def test_refresh_is_refused_while_the_setpoint_flashes(play):
    r = play("single; panel 100 95; run 5000; press up; run 1500; refresh; wait; report")[-1]
    assert r["panel"] == 100


@pytest.mark.parametrize("stuck", [1, -1])
def test_a_panel_that_never_turns_around_is_given_up_on(play, stuck):
    target = 95 - 5 * stuck
    r = play(f"single; panel 95 90; set never_turns {stuck}; run 5000; cmd {target}; wait; report")[-1]
    assert (r["result"], r["busy"]) == ("failed", 0)
    assert abs(r["panel"] - 95) <= 4
    assert r["number"] == r["panel"], "must report where the panel really is"


def test_dead_button_reports_failure_and_stops(play):
    r = play("single; panel 90 95; set lost_press 100; run 5000; cmd 104; wait; report")[-1]
    assert (r["result"], r["panel"], r["busy"]) == ("failed", 90, 0)


# --- bulk runs ----------------------------------------------------------------


@pytest.mark.parametrize("run", ["sweep_known", "sweep_unknown"])
def test_sweep_is_clean(bulk, run):
    """Every setpoint/target/water/latency/phase/first-direction combination.
    The first try may move 1F the wrong way; it must then be corrected."""
    r = bulk[run]
    assert r["runs"] > 5000
    assert {k: r[k] for k in ("false_success", "failed", "wrong_final", "out_of_range", "stuck")} == {
        "false_success": 0, "failed": 0, "wrong_final": 0, "out_of_range": 0, "stuck": 0}


@pytest.mark.parametrize("fault", FAULTS)
def test_faults_never_report_a_false_success_hang_or_stray(bulk, fault):
    r = bulk[fault]
    assert r["runs"] > 500
    assert (r["false_success"], r["stuck"]) == (0, 0)
    assert r["worst"] <= 3  # beyond the 1F already allowed


@pytest.mark.parametrize("fault", [
    "none", "lost_press", "double_step", "stall", "stray_blank", "economy", "people", "reboots", "turns_at_limit"])
def test_ordinary_faults_are_recovered(bulk, fault):
    assert (bulk[fault]["failed"], bulk[fault]["wrong_final"]) == (0, 0)
