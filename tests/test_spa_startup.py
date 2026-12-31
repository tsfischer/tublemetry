"""What happens when the spa gets power, run against the real firmware source.

START is what a VS500Z showed on 2026-12-31, from Home Assistant's history: software ID
and other numbers, Pr (priming) for 3 min 43 s, dashes for 2 minutes, then the water
temperature. Pressing Temp ends priming early.
"""

from __future__ import annotations

import math
import subprocess

import pytest

from test_injector_firmware import harness, parse, play, pytestmark  # noqa: F401

STEPS = [("100", 2990), ("", 510), ("61", 3002), ("", 511), ("43", 2984), ("", 1996), ("24", 6075),
         ("Pr", 223_032), ("--", 120_720), ("water", 15_000)]
COLD = "cold; follow; power_on_setpoint 100; single; panel 100 98;"


def startup(command_at: int | None = None, steps=STEPS) -> str:
    """The recorded startup, with one command sent at that many ms after the first number."""
    out, now = [], 0
    for shown, ms in steps:
        out.append(f"show {shown}" if shown else f"blank {ms}")
        if command_at is not None and now <= command_at < now + ms:
            out += [f"run {command_at - now}", "ask 97", f"run {now + ms - command_at}"]
        else:
            out.append(f"run {ms}")
        now += ms
    return ";".join(out) + ";"


def test_startup_numbers_are_not_temperatures(play):
    upto = [play(COLD + startup(steps=STEPS[:n]) + "report")[-1] for n in range(1, len(STEPS))]
    assert all(math.isnan(r["water"]) and math.isnan(r["detected"]) and r["number"] == 100 for r in upto)
    assert play(COLD + startup() + "report")[-1]["water"] == 98


@pytest.mark.parametrize("at", [0, 1500, 4000, 8000, 11_500, 14_000, 16_000, 17_900, 20_000, 60_000, 200_000, 240_000])
def test_a_command_waits_for_priming_to_end(play, at):
    before = play(COLD + startup(at, STEPS[:8]) + "report")[-1]
    assert before["presses"] == 0
    after = play(COLD + startup(at) + "wait; run 9000; report")[-1]
    assert (after["result"], after["panel"], after["number"]) == ("success", 97, 97)
    assert "retrying" not in after["phases"]  # waiting is not a failed attempt


def test_a_command_waits_with_two_temp_buttons_too(play):
    r = play("cold; panel 100 98;" + startup(14_000, STEPS[:8]) + "report;" + "show --; run 20000; wait; report")
    assert r[0]["presses"] == 0
    assert (r[1]["result"], r[1]["panel"]) == ("success", 97)


def test_light_and_jets_still_work_while_priming(play):
    r = play("single; panel 100 98; show Pr; run 9000; jets; run 2000; report")[-1]
    assert r["jets"] == 1


def test_no_refresh_while_priming(play):
    r = play("single; panel 100 98; show Pr; run 9000; refresh; run 9000; report")[-1]
    assert r["presses"] == 0


def test_esp32_restart_alone_only_delays_the_first_reading(play):
    rows = play("cold; single; panel 100 98; run 9000; report; run 2000; report; cmd 97; wait; report")
    soon, later, end = [r for r in rows if "panel" in r]
    assert math.isnan(soon["water"]) and later["water"] == 98
    assert end["panel"] == 97


def test_spa_power_cut_while_the_esp32_keeps_running(play):
    r = play("single; panel 100 98; run 9000; report; silent 5000; run 5000;" + startup(steps=STEPS[:7]) + "report")
    assert [x["water"] for x in r] == [98, 98]  # 24 must not replace it


def test_two_equal_startup_numbers_do_not_reach_the_setpoint(play):
    flashes = "show 61; run 600; blank 400; run 400;" * 4
    r = play(COLD + "blank 400; run 400;" + flashes + "report")[-1]
    assert r["number"] == 100


def info_log(harness, script: str) -> list[str]:
    res = subprocess.run([str(harness), "script"], input=("log;" + script).replace(";", "\n"),
                         capture_output=True, text=True, check=True, timeout=120)
    return res.stderr.splitlines()


def test_the_log_says_why_nothing_is_pressed(harness):
    """At INFO, the default level, so that nobody has to turn on debug."""
    log = info_log(harness, COLD + startup(14_000) + "wait")
    held = [i for i, line in enumerate(log) if line.startswith("Holding the change to 97F on purpose")]
    assert "startup codes" in log[held[0]] and "priming (Pr)" in log[held[1]]
    assert 7 <= len(held) <= 10  # repeated about every 30 s, for whoever opens the log later
    resumed = [i for i, line in enumerate(log) if line == "Startup is over: going ahead with the change to 97F"]
    assert len(resumed) == 1 and resumed[0] > held[-1]


def test_a_normal_change_logs_nothing_about_startup(harness):
    log = info_log(harness, "single; panel 100 98; run 5000; ask 97; run 2100; wait")
    assert any("success" in line for line in log)
    assert not any("Holding" in line or "Startup is over" in line for line in log)


def test_a_target_set_during_a_change_is_logged(harness):
    log = info_log(harness, "single; panel 100 98; run 5000; ask 94; run 4000; ask 98; run 100")
    assert any(line.startswith("Will change to 98F after the current change") for line in log)
