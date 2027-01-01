#pragma once

// Decides which numeric display frames are real water temperature.
//
// The panel shows the same digits for water temperature and for setpoint
// flashes, so the value alone cannot tell them apart. Duration can: a setpoint
// flash alternates with a blank frame about every 0.5 s, while real water
// temperature holds for minutes. A value is published only after it has been
// shown continuously for STABLE_MS with no interrupting frame.
//
// This replaces relying on in_set_mode_ for the temperature sensor. A flash
// begins with a value frame BEFORE the first blank, so in_set_mode_ is still
// false for it; that frame used to be published as water temperature (HA saw
// 90.0 at 2026-09-27 10:00:01 and 80.0 at 2026-09-26 02:21:32).
//
// Kept free of ESPHome headers so tests/test_water_temp_gate.py can compile it
// on the host.

#include <cmath>
#include <cstdint>

namespace esphome {
namespace tublemetry_display {

class WaterTempGate {
 public:
  // Longer than SET_MODE_TIMEOUT_MS (2000) and several flash periods, far
  // shorter than any real temperature change (fastest observed: ~1F / 13 min).
  static constexpr uint32_t STABLE_MS = 3000;
  // When the spa gets power it shows its software ID and other numbers, for up to
  // 6 s each (measured on a VS500Z). So the first reading must last longer.
  static constexpr uint32_t STARTUP_STABLE_MS = 10000;
  // No frames for this long means that the spa may have lost power.
  static constexpr uint32_t STARTUP_GAP_MS = 1000;

  // Feed every classified numeric frame. Returns true, with the value in *out,
  // when a newly qualified value should be published. Each value is published
  // once; an unchanged reading after an interruption is not re-sent.
  bool feed_numeric(float temp, uint32_t now_ms, float *out) {
    this->note_frame_(now_ms);
    if (std::isnan(this->candidate_) || temp != this->candidate_) {
      this->candidate_ = temp;
      this->since_ms_ = now_ms;
      return false;
    }
    // Unsigned subtraction stays correct across the millis() wrap.
    if (now_ms - this->since_ms_ < (this->starting_ ? STARTUP_STABLE_MS : STABLE_MS))
      return false;
    this->starting_ = false;
    if (!std::isnan(this->published_) && temp == this->published_)
      return false;
    this->published_ = temp;
    *out = temp;
    return true;
  }

  // Feed every non-numeric frame (blank, OH, Ec, ...). Breaks the current run.
  // letters: the frame showed letters or dashes, which come after the startup numbers.
  void interrupt(uint32_t now_ms, bool letters = false) {
    this->note_frame_(now_ms);
    if (letters) this->codes_over_ = true;
    this->candidate_ = NAN;
  }

  /// True while a number on the display may be a startup code.
  bool maybe_startup_code() const { return this->starting_ && !this->codes_over_; }

  /// False until the first water temperature after a start.
  bool ready() const { return !this->starting_; }

  /// The last water temperature published, or NAN.
  float published() const { return this->published_; }

 protected:
  void note_frame_(uint32_t now_ms) {
    if (now_ms - this->last_frame_ms_ >= STARTUP_GAP_MS) {
      this->starting_ = true;
      this->codes_over_ = false;
      this->candidate_ = NAN;
    }
    this->last_frame_ms_ = now_ms;
  }
  bool starting_{true};
  bool codes_over_{false};
  uint32_t last_frame_ms_{0};
  float candidate_{NAN};
  uint32_t since_ms_{0};
  float published_{NAN};
};

}  // namespace tublemetry_display
}  // namespace esphome
