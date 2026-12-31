#pragma once

// Turns the raw status bits of each frame into steady on/off states.
//
// Kept free of ESPHome headers so tests/test_status_filter.py can compile it on
// the host, like frame_decode.h.

#include <cstdint>

namespace esphome {
namespace tublemetry_display {

/// Light or pump: changes only after a few matching frames in a row, so one bad
/// bit does not flip a sensor.
class StableBit {
 public:
  static constexpr uint8_t STABLE_FRAMES = 3;

  /// Returns true when the state changed (or became known).
  bool feed(bool on) {
    if (this->count_ == 0 || on != this->candidate_) {
      this->candidate_ = on;
      this->count_ = 1;
    } else if (this->count_ < STABLE_FRAMES) {
      this->count_++;
    }
    if (this->count_ < STABLE_FRAMES || (this->known_ && this->on_ == on)) return false;
    this->on_ = on;
    this->known_ = true;
    return true;
  }
  bool known() const { return this->known_; }
  bool on() const { return this->on_; }

 private:
  bool candidate_{false};
  bool known_{false};
  bool on_{false};
  uint8_t count_{0};
};

/// Heater: some spas pulse this bit while heating (measured on a VS500Z: solid for
/// about 6 s, then on in roughly every other frame). So it is off only once the
/// bit has stayed clear for a second. The on-frames need not be in a row.
class HeaterBit {
 public:
  static constexpr uint8_t ON_FRAMES = 3;
  static constexpr uint32_t OFF_MS = 1000;

  /// Returns true when the state changed (or became known).
  bool feed(bool on, uint32_t now_ms) {
    if (!this->started_ || on) {
      this->started_ = true;
      this->clear_since_ms_ = now_ms;
    }
    if (on) {
      if (this->on_frames_ < ON_FRAMES) this->on_frames_++;
      return this->on_frames_ >= ON_FRAMES && this->set_(true);
    }
    if (now_ms - this->clear_since_ms_ < OFF_MS) return false;
    this->on_frames_ = 0;
    return this->set_(false);
  }
  bool known() const { return this->known_; }
  bool on() const { return this->on_; }

 private:
  bool set_(bool on) {
    if (this->known_ && this->on_ == on) return false;
    this->on_ = on;
    this->known_ = true;
    return true;
  }
  bool started_{false};
  bool known_{false};
  bool on_{false};
  uint8_t on_frames_{0};
  uint32_t clear_since_ms_{0};
};

}  // namespace tublemetry_display
}  // namespace esphome
