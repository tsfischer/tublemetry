#pragma once

#include "esphome/components/switch/switch.h"
#include "button_injector.h"

namespace esphome {
namespace tublemetry_display {

/// On/off switch for something the panel can only toggle: the light, or the pump.
///
/// Its state is always what the panel reports, whoever caused it. A request
/// presses the button only if the state is wrong, then looks again.
///
/// The pump steps low -> high -> off, and the panel reports only on or off. So:
///   - on:  one press, which gives low speed. Already running: nothing.
///   - off: one press, and a second if it is still running. Still running after
///     that means the spa is running it (heating or filtering), so give up.
///   - off while the heater is on: nothing. The spa keeps the pump on then, and
///     pressing would only switch it to high.
class PanelSwitch : public switch_::Switch {
 public:
  void set_button(PanelButton button) { this->button_ = button; }

  /// What a stable frame says. Call for every one, not only on changes.
  void feed(bool on, bool heater);

  /// Drive a request. Call every loop() iteration, after the injector's.
  void loop(ButtonInjector *injector);

  bool is_busy() const { return this->requested_ || this->step_ != Step::IDLE; }

  /// After a press, how long the panel gets to show the result.
  static constexpr uint32_t SETTLE_MS = 2000;
  /// Frames in a row that must agree before a change is believed.
  static constexpr uint8_t STABLE_FRAMES = 3;

 protected:
  enum class Step : uint8_t { IDLE, DECIDING, PRESSING, SETTLING };

  void write_state(bool state) override;
  bool is_pump_() const { return this->button_ == PanelButton::JETS; }
  uint8_t max_presses_() const { return this->is_pump_() && !this->target_ ? 2 : 1; }
  bool readable_() const;
  bool no_press_needed_() const;
  void decide_(ButtonInjector *injector);

  PanelButton button_{PanelButton::LIGHT};
  Step step_{Step::IDLE};
  bool requested_{false};  // wanted_ has not been acted on yet
  bool wanted_{false};
  bool target_{false};     // what the request in progress is after
  uint8_t presses_{0};     // presses made for the request in progress
  uint32_t press_count_{0};  // the injector's count when we asked for a press
  uint32_t step_ms_{0};

  // Last believed reading
  bool on_{false};
  bool heater_{false};
  uint32_t seen_ms_{0};
  bool candidate_{false};
  uint8_t stable_{0};
  bool known_{false};
};

}  // namespace tublemetry_display
}  // namespace esphome
