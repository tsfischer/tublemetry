#pragma once

#include "esphome/core/component.h"
#include "esphome/core/gpio.h"
#include "esphome/components/sensor/sensor.h"
#include "esphome/components/number/number.h"
#include "esphome/components/text_sensor/text_sensor.h"
#include "esphome/components/binary_sensor/binary_sensor.h"
#include "button_injector.h"
#include "fault_codes.h"
#include "panel_switch.h"
#include "setpoint_check.h"
#include "setpoint_follower.h"
#include "esphome/core/preferences.h"
#include "water_temp_gate.h"
#include "frame_decode.h"
#include "status_filter.h"

#include <string>

namespace esphome {
namespace tublemetry_display {

// Component version — update on each meaningful firmware change
static const char *const TUBLEMETRY_VERSION = "0.4.3-single-temp";

// Frame constants (SegEntry and the 7-segment table live in frame_decode.h)
static const uint8_t BITS_PER_FRAME = 24;
static const uint8_t DIGITS_PER_FRAME = 3;
static const uint8_t BITS_PER_DIGIT = 7;

// ISR-shared frame data (volatile, accessed from interrupt context)
struct FrameData {
  volatile uint32_t bits;          // accumulated bits (MSB-first)
  volatile uint8_t bit_count;      // bits collected in current frame
  volatile uint32_t last_frame;    // last completed frame (24 bits)
  volatile bool frame_ready;       // new frame available for processing
  volatile uint32_t last_edge_us;  // micros() of last clock rising edge
  volatile uint32_t frame_count;   // total frames decoded (diagnostic)
};

/// Main component: reads synchronous clock+data GPIO and decodes display frames.
class TublemetryDisplay : public Component {
 public:
  void setup() override;
  void loop() override;
  float get_setup_priority() const override;

  // GPIO pin setters (called from Python codegen)
  void set_clock_pin(InternalGPIOPin *pin) { this->clock_pin_ = pin; }
  void set_data_pin(InternalGPIOPin *pin) { this->data_pin_ = pin; }

  // The panel decides which status bits mean pump and light
  void set_single_temp_panel(bool single) { this->status_layout_ = single ? STATUS_ONE_TEMP : STATUS_TWO_TEMP; }

  // Button injector setter
  void set_button_injector(ButtonInjector *injector) { this->injector_ = injector; }

  // Diagnostic sensor setters
  void set_display_string_sensor(text_sensor::TextSensor *s) { this->display_string_sensor_ = s; }
  void set_raw_hex_sensor(text_sensor::TextSensor *s) { this->raw_hex_sensor_ = s; }
  void set_display_state_sensor(text_sensor::TextSensor *s) { this->display_state_sensor_ = s; }
  void set_decode_confidence_sensor(sensor::Sensor *s) { this->decode_confidence_sensor_ = s; }
  void set_temperature_sensor(sensor::Sensor *s) { this->temperature_sensor_ = s; }
  void set_setpoint_number(number::Number *n) { this->setpoint_number_ = n; }
  /// Copy setpoint changes made at the panel to the setpoint number.
  void set_follow_panel(bool follow) { this->follow_panel_ = follow; }
  /// Give the setpoint number a value at startup, before the panel has shown one: the
  /// last one it had, or this one if none was saved. Also what the spa falls back to if
  /// it forgets its setpoint. The injector never relies on either.
  void set_power_on_setpoint(float setpoint) { this->power_on_setpoint_ = setpoint; }
  /// The fault code on the display and what it means, or "No fault".
  void set_fault_sensor(text_sensor::TextSensor *s) { this->fault_sensor_ = s; }
  void set_digit_values_sensor(text_sensor::TextSensor *s) { this->digit_values_sensor_ = s; }
  void set_last_update_sensor(text_sensor::TextSensor *s) { this->last_update_sensor_ = s; }
  void set_version_sensor(text_sensor::TextSensor *s) { this->version_sensor_ = s; }
  void set_detected_setpoint_sensor(sensor::Sensor *s) { this->detected_setpoint_sensor_ = s; }

  // Test helpers — single raw button press for hardware validation
  void test_press_up() { if (this->injector_ != nullptr) this->injector_->press_once(true); }
  void test_press_down() { if (this->injector_ != nullptr) this->injector_->press_once(false); }

  // One press of a named button. Light and Jets wait until clear of any Temp press.
  void press_temp() { this->press_(PanelButton::TEMP); }
  void press_light() { this->press_(PanelButton::LIGHT); }
  void press_jets() { this->press_(PanelButton::JETS); }

  // Binary sensor setters (called from Python codegen)
  void set_heater_binary_sensor(binary_sensor::BinarySensor *s) { this->heater_binary_sensor_ = s; }
  void set_pump_binary_sensor(binary_sensor::BinarySensor *s) { this->pump_binary_sensor_ = s; }
  void set_light_binary_sensor(binary_sensor::BinarySensor *s) { this->light_binary_sensor_ = s; }

  // On/off switches (called from Python codegen)
  void set_light_switch(PanelSwitch *s) { this->light_switch_ = s; s->set_button(PanelButton::LIGHT); }
  void set_circulation_switch(PanelSwitch *s) { this->circulation_switch_ = s; s->set_button(PanelButton::JETS); }

  // ISR handler (must be public for static trampoline)
  void IRAM_ATTR clock_isr_();

 protected:
  // GPIO pins
  InternalGPIOPin *clock_pin_{nullptr};
  InternalGPIOPin *data_pin_{nullptr};

  // Button injector (optional — nullptr if no output pins configured)
  ButtonInjector *injector_{nullptr};

  // ISR-shared data
  FrameData isr_data_{};

  // Data pin GPIO number (cached for fast ISR access)
  uint8_t data_gpio_num_{0};

  // State tracking (publish only on change)
  float last_confidence_{-1.0f};
  std::string last_display_string_;
  std::string last_display_state_;
  uint32_t last_raw_digits_{UINT32_MAX};
  std::string last_digit_values_;

  // Stability filter — accumulate consecutive identical decoded frames before publishing
  std::string candidate_display_string_;
  uint8_t stable_count_{0};
  static constexpr uint8_t STABLE_THRESHOLD = 3;

  // Diagnostic sensor pointers
  text_sensor::TextSensor *display_string_sensor_{nullptr};
  text_sensor::TextSensor *raw_hex_sensor_{nullptr};
  text_sensor::TextSensor *display_state_sensor_{nullptr};
  sensor::Sensor *decode_confidence_sensor_{nullptr};
  sensor::Sensor *temperature_sensor_{nullptr};
  number::Number *setpoint_number_{nullptr};
  text_sensor::TextSensor *digit_values_sensor_{nullptr};
  text_sensor::TextSensor *last_update_sensor_{nullptr};
  text_sensor::TextSensor *version_sensor_{nullptr};

  // Setpoint detection state machine
  static constexpr uint32_t SET_MODE_TIMEOUT_MS = 2000;
  bool in_set_mode_{false};
  uint32_t last_blank_seen_ms_{0};
  float set_temp_potential_{NAN};
  uint32_t set_temp_seen_ms_{0};  // millis() when set_temp_potential_ first appeared
  float detected_setpoint_{NAN};
  uint32_t last_setpoint_capture_ms_{0};  // millis() when setpoint was last confirmed
  sensor::Sensor *detected_setpoint_sensor_{nullptr};

  // Decides which numeric frames are real water temperature (temperature_sensor_)
  WaterTempGate water_temp_gate_;

  // Fault codes: what fault_sensor_ says, and whether buttons may be pressed
  FaultTracker faults_;
  std::string last_fault_;
  text_sensor::TextSensor *fault_sensor_{nullptr};

  // Keeps setpoint_number_ in step with the panel (follow_panel)
  bool follow_panel_{false};
  SetpointFollower setpoint_follower_;

  // Startup value of setpoint_number_ (power_on_setpoint), NAN = leave it unknown
  void restore_setpoint_();
  void save_setpoint_();
  float power_on_setpoint_{NAN};
  float saved_setpoint_{NAN};
  float unsaved_setpoint_{NAN};  // not saved yet, in case it is still changing
  uint32_t unsaved_ms_{0};
  bool setpoint_is_guess_{false};  // setpoint_number_ still shows power_on_setpoint_
  static constexpr uint32_t SAVE_AFTER_MS = 3000;

  // Looks at the setpoint once after a restart (follow_panel, single Temp button)
  void check_setpoint_(bool normal_display);
  void note_spa_starting_();
  SetpointCheck setpoint_check_;
  ESPPreferenceObject setpoint_pref_;

  // Binary sensor pointers (optional — nullptr if not configured)
  binary_sensor::BinarySensor *heater_binary_sensor_{nullptr};
  binary_sensor::BinarySensor *pump_binary_sensor_{nullptr};
  binary_sensor::BinarySensor *light_binary_sensor_{nullptr};
  // Switches (optional — nullptr if not configured)
  PanelSwitch *light_switch_{nullptr};
  PanelSwitch *circulation_switch_{nullptr};
  // Status bits: which is which, and their steady states
  StatusLayout status_layout_{STATUS_TWO_TEMP};
  HeaterBit heater_;
  StableBit pump_;
  StableBit light_;

  // Internal methods
  void press_(PanelButton button) {
    if (this->injector_ != nullptr) this->injector_->press_once(button);
  }
  void process_frame_(uint32_t frame_bits);
  void classify_display_state_(const std::string &display_str);
  void publish_timestamp_();
  void publish_fault_();
};

}  // namespace tublemetry_display
}  // namespace esphome
