#pragma once

// The spa's fault codes: what they mean, and whether one is showing.
//
// From Balboa's 500Z-Series Operation Guide (P/N 40789), which covers the VS and GS
// systems 500Z to 521Z. Only OH has been seen on a real display.
//
// Kept free of ESPHome headers, like frame_decode.h.

#include <cstdint>
#include <cstring>

namespace esphome {
namespace tublemetry_display {

struct FaultCode {
  const char *decoded;  // as the decoder returns it: O, I and S look like 0, 1 and 5
  const char *code;     // as printed in the guide
  const char *meaning;
  bool holds_buttons;  // no button presses while it shows
};

static constexpr FaultCode FAULT_CODES[] = {
    {"HH", "HH", "Heater overheated (118F). Spa shut down, stay out of the water", true},
    {"0H", "OH", "Water overheated (110F). Spa shut down, stay out of the water", true},
    {"5A", "SA", "Temperature sensor A is not working. Spa shut down", true},
    {"5b", "Sb", "Temperature sensor B is not working. Spa shut down", true},
    {"5n", "Sn", "Temperature sensors disagree. May be temporary", true},
    {"HL", "HL", "Possible water flow problem. Check the water level", true},
    {"LF", "LF", "Repeated low water flow. Heater is off", true},
    {"dr", "dr", "Possible low water or air in the heater. Spa off for 15 minutes", true},
    {"dY", "dY", "Not enough water in the heater. Spa shut down", true},
    // The spa is looking after itself. Nobody has captured this one: accept both sizes
    // of C, and the three-letter form from the 500SZ guide.
    {"1C", "IC", "Freeze protection is running. Nothing to do", false},
    {"1c", "IC", "Freeze protection is running. Nothing to do", false},
    {"1CE", "IC", "Freeze protection is running. Nothing to do", false},
    {"1cE", "IC", "Freeze protection is running. Nothing to do", false},
};

/// stripped: the display text without spaces. Returns nullptr if it is not a fault.
inline const FaultCode *find_fault(const char *stripped) {
  for (const FaultCode &fault : FAULT_CODES) {
    if (std::strcmp(fault.decoded, stripped) == 0) return &fault;
  }
  return nullptr;
}

/// Codes flash, and some alternate with the temperature, so a fault lasts until the
/// display has gone without one for CLEAR_MS.
class FaultTracker {
 public:
  static constexpr uint32_t CLEAR_MS = 60000;
  /// Matching frames (60 a second) before a code counts, so a glitch raises no alarm.
  static constexpr uint8_t STABLE_FRAMES = 12;

  void feed_fault(const FaultCode *fault, uint32_t now_ms) {
    this->fault_ = fault;
    this->seen_ms_ = now_ms;
  }
  /// Any other readable frame. temperature: it showed a number.
  void feed_other(bool temperature, uint32_t now_ms) {
    if (temperature) {
      this->temperature_ms_ = now_ms;
      this->had_temperature_ = true;
    }
    if (this->fault_ != nullptr && now_ms - this->seen_ms_ >= CLEAR_MS) this->fault_ = nullptr;
  }
  const FaultCode *fault() const { return this->fault_; }

  /// The fault that must stop button presses, or nullptr. Sn is only a hint while it
  /// alternates with the temperature; by itself it means that the spa has shut down.
  const FaultCode *holding_buttons(uint32_t now_ms) const {
    if (this->fault_ == nullptr || !this->fault_->holds_buttons) return nullptr;
    const bool alternating = this->had_temperature_ && now_ms - this->temperature_ms_ < CLEAR_MS;
    if (alternating && std::strcmp(this->fault_->code, "Sn") == 0) return nullptr;
    return this->fault_;
  }

 protected:
  const FaultCode *fault_{nullptr};
  uint32_t seen_ms_{0};
  uint32_t temperature_ms_{0};
  bool had_temperature_{false};
};

}  // namespace tublemetry_display
}  // namespace esphome
