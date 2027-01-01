#pragma once

// Looks at the setpoint once after a restart, and decides which number is right.
//
// The panel shows the setpoint only while it flashes, so after a restart nobody has
// seen it. With a single Temp button the first press only makes it flash.
//
// - Only the ESP32 restarted: the spa kept running, so the panel is right.
// - The spa restarted too (the panel showed Pr): it may have forgotten its setpoint, so
//   the remembered number is right, unless someone has changed it at the panel since.
//
// Kept free of ESPHome headers, like water_temp_gate.h.

#include <cmath>
#include <cstdint>

namespace esphome {
namespace tublemetry_display {

class SetpointCheck {
 public:
  enum class Action : uint8_t {
    NONE,
    REVEAL,   // press Temp once, then call revealed()
    RESTORE,  // the spa forgot its setpoint: set it to the remembered number
  };
  /// The normal display must have been undisturbed this long first.
  static constexpr uint32_t STEADY_MS = 30000;
  /// Our press makes the setpoint flash for about 4 s. Judge it after that.
  static constexpr uint32_t READ_MS = 8000;
  static constexpr uint32_t FLASHING_OVER_MS = 3000;
  /// Pr again after a gap this long is another restart.
  static constexpr uint32_t PR_GAP_MS = 5000;

  /// The panel shows something that only a starting spa shows. Returns true the first time.
  bool note_spa_starting(uint32_t now_ms) {
    const bool again = this->spa_started_ && now_ms - this->starting_ms_ < PR_GAP_MS;
    this->starting_ms_ = now_ms;
    this->disturbed_ms_ = now_ms;
    if (again) return false;
    *this = SetpointCheck();
    this->spa_started_ = true;
    this->starting_ms_ = this->disturbed_ms_ = now_ms;
    return true;
  }
  /// A blank, or anything else that is not the normal display.
  void note_disturbance(uint32_t now_ms) { this->disturbed_ms_ = now_ms; }
  /// The panel flashed this setpoint.
  void note_flash(float value) {
    if (!std::isnan(this->seen_) && value != this->seen_) this->changed_ = true;
    this->seen_ = value;
  }
  /// Home Assistant set a temperature: that reads the setpoint as well.
  void note_command() { this->pending_ = false; }
  void revealed(uint32_t now_ms) {
    this->pressed_ = true;
    this->pressed_ms_ = now_ms;
  }
  /// The spa itself has started since the ESP32 did.
  bool spa_started() const { return this->spa_started_; }
  /// True while the panel's number may be one that the spa fell back to.
  bool undecided() const { return this->pending_ && this->spa_started_; }

  /// Call while the normal display is on. remembered is NAN if there is none,
  /// reset_value is what the spa falls back to (NAN = not known).
  Action poll(uint32_t now_ms, float remembered, float reset_value) {
    if (!this->pending_) return Action::NONE;
    const uint32_t steady = now_ms - this->disturbed_ms_;
    if (this->pressed_) {
      if (now_ms - this->pressed_ms_ < READ_MS || steady < FLASHING_OVER_MS) return Action::NONE;
    } else if (!this->spa_started_ && !std::isnan(this->seen_)) {
      this->pending_ = false;  // someone used the panel, which is all we wanted
      return Action::NONE;
    } else if (steady < STEADY_MS) {
      return Action::NONE;
    } else if (std::isnan(this->seen_)) {
      return Action::REVEAL;
    }
    this->pending_ = false;
    if (!this->spa_started_ || this->changed_ || std::isnan(this->seen_) || std::isnan(remembered) ||
        this->seen_ == remembered) {
      return Action::NONE;
    }
    // Seen without our press, a single number may also be what someone chose with two
    // quick presses. Only the value the spa falls back to says that it forgot.
    return this->pressed_ || this->seen_ == reset_value ? Action::RESTORE : Action::NONE;
  }

 private:
  bool pending_{true};
  bool spa_started_{false};
  bool pressed_{false};
  bool changed_{false};  // more than one setpoint seen
  float seen_{NAN};
  uint32_t starting_ms_{0};
  uint32_t disturbed_ms_{0};
  uint32_t pressed_ms_{0};
};

}  // namespace tublemetry_display
}  // namespace esphome
