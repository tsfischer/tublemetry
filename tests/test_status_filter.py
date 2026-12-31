"""Tests for status_filter.h: steady heater, pump and light states.

These compile the REAL C++ header on the host, like test_frame_decode.py.

WHY THIS EXISTS (2026-12-31): on a VS500Z with a 3-button panel the heater bit was
solid for about 6 seconds, then on in roughly every other frame. Publishing it raw
would flip the heater sensor dozens of times a second.
"""

from __future__ import annotations

import shutil
import subprocess
from pathlib import Path

import pytest

ROOT = Path(__file__).resolve().parent.parent
COMPONENT = ROOT / "esphome" / "components" / "tublemetry_display"
HARNESS = Path(__file__).resolve().parent / "firmware" / "status_filter_harness.cpp"

CXX = shutil.which("clang++") or shutil.which("g++")
pytestmark = pytest.mark.skipif(CXX is None, reason="no host C++ compiler")

FRAME_MS = 19  # measured time between frames

# The heater bit from a real VS500Z log, one digit per logged frame, starting while it is solid.
HEATING = (
    "11111111111111111111111111111111111111111111111111111111111111111010110101101001"
    "01010010101001010101001011110101000010101001010101011010111111010110100010010110"
    "10110100001010101101010101001000100101000110101010010101010010101101010110101010"
    "10010010100101000010101010010101001010001101010110101010010101000010100101010010"
)


@pytest.fixture(scope="module")
def run(tmp_path_factory):
    out = tmp_path_factory.mktemp("status") / "status_filter"
    subprocess.run(
        [CXX, "-std=c++17", "-Wall", "-Wextra", "-Werror", f"-I{COMPONENT}", str(HARNESS), "-o", str(out)],
        check=True, capture_output=True,
    )

    def _run(kind: str, bits: str, start_ms: int = 0) -> list[str]:
        stdin = "".join(f"{(start_ms + i * FRAME_MS) % 2**32} {b}\n" for i, b in enumerate(bits))
        res = subprocess.run([str(out), kind], input=stdin, capture_output=True, text=True, check=True)
        return res.stdout.split()

    return _run


def changes(states: list[str]) -> list[str]:
    return [s[0] for s in states if s.endswith("*")]


def test_recording_has_both_phases():
    assert HEATING.startswith("1" * 20)
    assert "0101" in HEATING


def test_real_heating_log_turns_the_heater_on_once(run):
    assert changes(run("heater", HEATING)) == ["1"]


def test_starting_up_while_the_bit_pulses(run):
    assert changes(run("heater", HEATING[-120:])) == ["1"]


def test_heater_turns_off_a_second_after_the_last_pulse(run):
    states = run("heater", HEATING + "0" * 100)
    assert changes(states) == ["1", "0"]
    last_on = HEATING.rindex("1")
    assert 1000 <= (states.index("0*") - last_on) * FRAME_MS < 1000 + 2 * FRAME_MS


def test_heater_off_is_reported_after_a_second_at_boot(run):
    states = run("heater", "0" * 100)
    assert changes(states) == ["0"]
    assert states[0] == "?"


def test_one_bad_frame_does_not_turn_the_heater_on(run):
    assert changes(run("heater", ("0" * 100 + "1") * 5 + "0" * 100)) == ["0"]


def test_heater_across_the_millis_rollover(run):
    assert changes(run("heater", HEATING + "0" * 100, start_ms=2**32 - 3000)) == ["1", "0"]


def test_pump_and_light_follow_a_real_change(run):
    assert changes(run("bit", "0" * 10 + "1" * 10 + "0" * 10)) == ["0", "1", "0"]


@pytest.mark.parametrize("glitch", ["0", "00"])
def test_pump_and_light_ignore_a_bad_frame_or_two(run, glitch):
    assert changes(run("bit", "1" * 10 + glitch + "1" * 10)) == ["1"]
