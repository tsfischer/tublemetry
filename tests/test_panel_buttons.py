"""Light and Jets presses, and the pin table behind `temp_buttons`.

The presses run against the real firmware source (see test_injector_firmware.py).
"""

from __future__ import annotations

import importlib.util
import re
import sys
from pathlib import Path
from types import ModuleType, SimpleNamespace

import pytest
import yaml

from test_injector_firmware import COMPONENT, ROOT, harness, play, pytestmark, settled  # noqa: F401

# --- what each relay presses --------------------------------------------------

RELAY_GPIO = {2: "GPIO19", 3: "GPIO21", 7: "GPIO22", 8: "GPIO18"}  # RJ45 pin -> GPIO


class Invalid(Exception):
    def __init__(self, message, path=None):
        super().__init__(message)
        self.path = path


@pytest.fixture
def component(monkeypatch):
    """The component's __init__.py, with just enough of ESPHome faked to load it."""
    class Anything(ModuleType):
        def __getattr__(self, name):
            if name.startswith("__"):
                raise AttributeError(name)
            return lambda *a, **k: Anything(name)

        def __call__(self, *a, **k):
            return self

        def __hash__(self):
            return id(self)

    esphome = Anything("esphome")
    cv = Anything("esphome.config_validation")
    cv.Invalid = Invalid
    cv.COMPONENT_SCHEMA = {}
    codegen = Anything("esphome.codegen")
    codegen.Component = object
    codegen.esphome_ns = Anything("ns")
    esphome.pins = SimpleNamespace(
        gpio_output_pin_schema=lambda pin: {"number": pin},
        internal_gpio_input_pin_schema=lambda pin: {"number": pin})
    esphome.codegen, esphome.config_validation = codegen, cv
    const = ModuleType("esphome.const")
    const.CONF_ID = "id"
    core = ModuleType("esphome.core")
    core.ID = object
    for module in (esphome, cv, codegen, const, core):
        monkeypatch.setitem(sys.modules, module.__name__, module)

    spec = importlib.util.spec_from_file_location(
        "tublemetry_display_under_test", COMPONENT / "__init__.py",
        submodule_search_locations=[str(COMPONENT)])
    module = importlib.util.module_from_spec(spec)
    monkeypatch.setitem(sys.modules, spec.name, module)
    spec.loader.exec_module(module)
    yield module
    sys.modules.pop(f"{spec.name}.panel_layout", None)


@pytest.mark.parametrize("temp_buttons,by_rj45_pin", [
    (1, {2: "light_pin", 3: "jets_pin", 8: "temp_pin"}),
    (2, {2: "temp_up_pin", 3: "light_pin", 7: "jets_pin", 8: "temp_down_pin"}),
])
def test_layout_follows_the_measured_pinouts(component, temp_buttons, by_rj45_pin):
    config = component.apply_panel_layout({"temp_buttons": temp_buttons})
    assert {k: v["number"] for k, v in config.items() if k != "temp_buttons"} == {
        function: RELAY_GPIO[pin] for pin, function in by_rj45_pin.items()}


@pytest.mark.parametrize("config", [
    {}, {"temp_up_pin": {"number": "GPIO19"}, "temp_down_pin": {"number": "GPIO18"}}])
def test_configs_without_the_setting_are_untouched(component, config):
    assert component.apply_panel_layout(dict(config)) == config


@pytest.mark.parametrize("key", ["temp_up_pin", "temp_down_pin"])
def test_the_setting_cannot_be_combined_with_pins(component, key):
    with pytest.raises(Invalid):
        component.apply_panel_layout({"temp_buttons": 1, key: {"number": "GPIO5"}})


def test_every_pin_has_a_setter_in_the_firmware(component):
    header = (COMPONENT / "button_injector.h").read_text()
    named = {key for layout in component.PANEL_LAYOUTS.values() for key in layout}
    assert named == set(component.BUTTON_PINS)
    for key in named:
        assert f"void set_{key}(GPIOPin *pin)" in header


# --- Light and Jets -----------------------------------------------------------


@pytest.mark.parametrize("button,count", [("light", "lights"), ("jets", "jets")])
def test_one_press_on_a_quiet_panel(play, button, count):
    r = play(f"panel 100 98; run 5000; {button}; run 3000; report")[-1]
    assert (r[count], r["mode_changes"], r["busy"], r["panel"]) == (1, 0, 0, 100)


def test_presses_do_not_cost_the_verified_setpoint(play):
    r = play(settled(100, 98) + "light; run 4000; cmd 100; wait; report")[-1]
    assert (r["result"], r["presses"]) == ("success", 0)


@pytest.mark.parametrize("button,count", [("light", "lights"), ("jets", "jets")])
@pytest.mark.parametrize("phase", range(0, 1000, 125))
def test_waits_from_the_first_blink_until_the_flashing_ends(play, button, count, phase):
    """Someone taps Temp on the panel, then Home Assistant asks for Light or Jets.

    Until the first blank the display looks normal, so a request in that first
    half second cannot be held back; that is a known limit.
    """
    for delay in range(700, 5000, 100):
        r = play(f"panel 100 98; set phase {phase}; run 5000; press up; run {delay}; {button};"
                 "run 10000; report")[-1]
        assert (r[count], r["mode_changes"]) == (1, 0), f"delay {delay}"


@pytest.mark.parametrize("phase", range(0, 1000, 125))
def test_waits_for_our_own_temperature_change(play, phase):
    for delay in range(0, 16_000, 250):
        r = play(f"panel 100 98; set phase {phase}; run 5000; cmd 103; run {delay}; light; wait; run 10000; report")[-1]
        assert (r["lights"], r["mode_changes"], r["panel"], r["result"]) == (1, 0, 103, "success"), f"delay {delay}"


def test_waits_while_someone_keeps_adjusting(play):
    presses = "press up; run 1500;" * 12  # 18 s at the panel
    r = play(f"panel 85 98; run 5000; press up; run 700; light; {presses} run 10000; report")[-1]
    assert (r["lights"], r["mode_changes"]) == (1, 0)


def test_dropped_if_the_panel_stays_in_use(play):
    presses = "press up; run 1500;" * 24  # 36 s at the panel
    r = play(f"panel 80 98; run 5000; press up; run 700; light; {presses} run 30000; report")[-1]
    assert r["lights"] == 0


def test_tapping_twice_while_it_waits_is_one_press(play):
    r = play("panel 100 98; run 5000; press up; run 1000; light; run 1000; light; run 15000; report")[-1]
    assert r["lights"] == 1


def test_tapping_again_after_the_press_is_a_second_press(play):
    r = play("panel 100 98; run 5000; light; run 1000; light; run 5000; report")[-1]
    assert r["lights"] == 2


def test_light_and_jets_can_both_wait(play):
    r = play("panel 100 98; run 5000; press up; run 1000; light; jets; run 15000; report")[-1]
    assert (r["lights"], r["jets"], r["mode_changes"]) == (1, 1, 0)


def test_a_short_loss_of_the_display_only_delays_the_press(play):
    """Blanks could have been missed while there were no frames."""
    early, late = play("panel 100 98; run 5000; silent 2000; run 1000; light; run 3500; report; run 3000; report")
    assert (early["lights"], late["lights"]) == (0, 1)


def test_dropped_if_the_display_stays_unreadable(play):
    r = play("panel 100 98; run 5000; silent 40000; run 1000; light; run 60000; report")[-1]
    assert r["lights"] == 0


def test_dropped_if_the_temperature_change_is_in_trouble(play):
    """Otherwise the light would come on minutes after it was asked for."""
    r = play("panel 100 98; run 5000; set lost_press 100; cmd 103; run 500; light; wait; run 30000; report")[-1]
    assert (r["result"], r["lights"]) == ("failed", 0)


def test_abort_forgets_waiting_presses(play):
    r = play("panel 100 98; run 5000; cmd 103; run 500; light; abort; run 30000; report")[-1]
    assert r["lights"] == 0


# --- the ready-made config ----------------------------------------------------


def load(name: str) -> dict:
    class Loader(yaml.SafeLoader):
        pass
    Loader.add_multi_constructor("!", lambda loader, tag, node: f"!{tag} {node.value}")
    return yaml.load((ROOT / "esphome" / name).read_text(), Loader)


def test_single_temp_config_differs_only_in_its_buttons_and_setpoint_options():
    """The two files are otherwise copies, so a change to one belongs in both."""
    two, one = load("tublemetry.yaml"), load("tublemetry-single-temp.yaml")
    for config in (two, one):
        config.pop("switch", None)
        config["button"] = [b for b in config["button"] if b["platform"] != "template"]
        for key in ("temp_buttons", "temp_up_pin", "temp_down_pin"):
            config["tublemetry_display"].pop(key, None)
    # tublemetry.yaml goes with ha/drift_detection.yaml, which needs it off
    assert one["number"][0]["setpoint"].pop("follow_panel") is True
    assert one["number"][0]["setpoint"].pop("power_on_setpoint") == 100
    assert one == two


def test_single_temp_config_has_no_way_around_the_guards():
    text = (ROOT / "esphome" / "tublemetry-single-temp.yaml").read_text()
    assert "digitalWrite" not in text
    assert load("tublemetry-single-temp.yaml")["tublemetry_display"]["temp_buttons"] == 1
    header = (COMPONENT / "tublemetry_display.h").read_text()
    for call in re.findall(r"id\(hot_tub_display\)\.(\w+)\(\)", text):
        assert f"void {call}()" in header
