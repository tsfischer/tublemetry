#pragma once

// Decides when a setpoint changed at the panel should be copied to the Setpoint
// number (follow_panel: true). It only copies a value. It never presses anything.
//
// Any number between two blanks looks like a setpoint flash, even the water
// temperature after a stray blank. The setpoint flashes several times, so a
// number that could be something else is copied only once it has repeated.
//
// Kept free of ESPHome headers, like water_temp_gate.h.

#include <cmath>
#include <cstdint>

namespace esphome {
namespace tublemetry_display {

class SetpointFollower {
 public:
  /// Economy, sleep and standby alternate a code with the water temperature.
  static constexpr uint32_t CODE_MS = 10000;

  /// A number was shown between two blanks. water is the last steady reading, or
  /// NAN if there has not been one.
  void feed_flash(float value, float water, uint32_t now_ms) {
    if (value < 80 || value > 104) return;  // not a setpoint
    this->repeats_ = value == this->last_ ? this->repeats_ + 1 : 1;
    this->last_ = value;
    const bool code_recently = this->code_seen_ && now_ms - this->code_ms_ < CODE_MS;
    const bool could_be_water = std::isnan(water) || value == water || code_recently;
    this->pending_ = this->repeats_ >= 2 || !could_be_water ? value : NAN;
  }
  /// Letters or dashes on the display: the next number starts a new count.
  void feed_code(uint32_t now_ms) {
    this->code_seen_ = true;
    this->code_ms_ = now_ms;
    this->end_flashing();
  }
  void end_flashing() {
    this->last_ = NAN;
    this->repeats_ = 0;
  }
  /// Returns true, with the value in *out, when the number should change. A value
  /// seen during one of our own sequences waits until that has finished.
  bool take(bool busy, float current, float *out) {
    if (busy || std::isnan(this->pending_)) return false;
    *out = this->pending_;
    this->pending_ = NAN;
    return *out != current;
  }

 private:
  float last_{NAN};
  float pending_{NAN};
  uint32_t repeats_{0};
  uint32_t code_ms_{0};
  bool code_seen_{false};
};

}  // namespace tublemetry_display
}  // namespace esphome
