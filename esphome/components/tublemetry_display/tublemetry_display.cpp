#include "tublemetry_display.h"
#include "esphome/core/log.h"
#include "esphome/core/hal.h"

#include <esp_system.h>

#include <cstdio>
#include <cstring>
#include <cmath>

namespace esphome {
namespace tublemetry_display {

static const char *const TAG = "tublemetry_display";

// The 7-segment table and frame decoding live in frame_decode.h (host-testable).

// Frame gap threshold in microseconds.
// At 60Hz, frames are 16.7ms apart. Clock pulses within a frame are ~37us apart.
// A gap > 500us between clock edges means a new frame.
static const uint32_t FRAME_GAP_US = 500;

// Minimum microseconds between valid clock edges (noise rejection).
// Real clock pulses are ~37us apart; anything shorter is floating-pin noise.
static const uint32_t MIN_PULSE_US = 10;

// Static instance pointer for ISR trampoline
static TublemetryDisplay *isr_instance_ = nullptr;

/// ISR trampoline -- static function that calls instance method
static void IRAM_ATTR clock_isr_trampoline(TublemetryDisplay *instance) {
  if (instance != nullptr) {
    instance->clock_isr_();
  } else if (isr_instance_ != nullptr) {
    isr_instance_->clock_isr_();
  }
}

/// ISR: called on every clock rising edge. Samples data pin and accumulates bits.
void IRAM_ATTR TublemetryDisplay::clock_isr_() {
  uint32_t now = micros();

  // Reject noise: ignore edges closer than MIN_PULSE_US apart
  uint32_t elapsed = now - this->isr_data_.last_edge_us;
  if (elapsed < MIN_PULSE_US) {
    return;
  }

  // Detect frame boundary: gap > FRAME_GAP_US means new frame
  if (this->isr_data_.bit_count > 0 && (now - this->isr_data_.last_edge_us) > FRAME_GAP_US) {
    // Previous bits form a complete frame if we got 24
    if (this->isr_data_.bit_count == BITS_PER_FRAME) {
      this->isr_data_.last_frame = this->isr_data_.bits;
      this->isr_data_.frame_ready = true;
      this->isr_data_.frame_count++;
    }
    // Reset for new frame
    this->isr_data_.bits = 0;
    this->isr_data_.bit_count = 0;
  }

  this->isr_data_.last_edge_us = now;

  // Sample data pin and shift into frame buffer (MSB-first)
  uint8_t data_bit = gpio_get_level(static_cast<gpio_num_t>(this->data_gpio_num_));
  this->isr_data_.bits = (this->isr_data_.bits << 1) | data_bit;
  this->isr_data_.bit_count++;

  // If we've collected a full frame, make it available immediately
  if (this->isr_data_.bit_count == BITS_PER_FRAME) {
    this->isr_data_.last_frame = this->isr_data_.bits;
    this->isr_data_.frame_ready = true;
    this->isr_data_.frame_count++;
    // Don't reset yet -- let the gap detection handle the boundary
  }
}


// --- TublemetryDisplay (main component) ---

void TublemetryDisplay::setup() {
  ESP_LOGI(TAG, "Tublemetry display decoder starting (GPIO interrupt mode)");

  if (this->clock_pin_ == nullptr || this->data_pin_ == nullptr) {
    ESP_LOGE(TAG, "Clock or data pin not configured");
    this->mark_failed();
    return;
  }

  // Configure pins
  this->clock_pin_->setup();
  this->data_pin_->setup();

  // Cache data pin GPIO number for fast ISR access
  this->data_gpio_num_ = this->data_pin_->get_pin();

  ESP_LOGI(TAG, "Clock pin: GPIO%d, Data pin: GPIO%d",
           this->clock_pin_->get_pin(), this->data_gpio_num_);
  ESP_LOGI(TAG, "7-segment table entries: %d", (int) SEVEN_SEG_TABLE_SIZE);

  // Initialize ISR data
  memset((void *) &this->isr_data_, 0, sizeof(this->isr_data_));

  // Set up ISR trampoline
  isr_instance_ = this;
  this->clock_pin_->attach_interrupt(clock_isr_trampoline, this, gpio::INTERRUPT_RISING_EDGE);

  ESP_LOGI(TAG, "Clock interrupt attached, waiting for frames...");

  // Publish component version
  ESP_LOGI(TAG, "Tublemetry version: %s", TUBLEMETRY_VERSION);
  if (this->version_sensor_ != nullptr) {
    this->version_sensor_->publish_state(TUBLEMETRY_VERSION);
  }

  // Set up button injector if configured
  if (this->injector_ != nullptr) {
    this->injector_->setup();
  }

  this->restore_setpoint_();
}

void TublemetryDisplay::restore_setpoint_() {
  if (this->setpoint_number_ == nullptr || std::isnan(this->power_on_setpoint_)) return;
  this->setpoint_pref_ = global_preferences->make_preference<float>(fnv1_hash("tublemetry_setpoint"));

  // The spa powers the ESP32, so a power-up means that the spa lost power too, and
  // forgot its setpoint. It keeps it through any other restart (update, Wi-Fi, crash).
  const esp_reset_reason_t reason = esp_reset_reason();
  float value = this->power_on_setpoint_;
  float saved;
  if (reason != ESP_RST_POWERON && this->setpoint_pref_.load(&saved) &&
      saved >= ButtonInjector::TEMP_FLOOR && saved <= ButtonInjector::TEMP_CEILING) {
    value = saved;
    this->saved_setpoint_ = saved;
  }
  ESP_LOGI(TAG, "Setpoint number starts at %.0fF (reset reason %d)", value, (int) reason);
  this->setpoint_number_->publish_state(value);
}

void TublemetryDisplay::save_setpoint_() {
  if (this->setpoint_number_ == nullptr || std::isnan(this->power_on_setpoint_)) return;
  const float value = this->setpoint_number_->state;
  if (std::isnan(value) || value == this->saved_setpoint_) return;
  this->saved_setpoint_ = value;
  this->setpoint_pref_.save(&value);  // ESPHome batches the flash writes
}

void TublemetryDisplay::loop() {
  // Drive button injector state machine (non-blocking)
  if (this->injector_ != nullptr) {
    this->injector_->loop();
  }
  if (this->light_switch_ != nullptr) this->light_switch_->loop(this->injector_);
  if (this->circulation_switch_ != nullptr) this->circulation_switch_->loop(this->injector_);

  this->save_setpoint_();

  // Copy frame from ISR with interrupts disabled to prevent torn reads
  portDISABLE_INTERRUPTS();
  bool has_frame = this->isr_data_.frame_ready;
  uint32_t frame_bits = this->isr_data_.last_frame;
  if (has_frame) this->isr_data_.frame_ready = false;
  portENABLE_INTERRUPTS();

  if (!has_frame) {
    return;
  }

  this->process_frame_(frame_bits);
}

float TublemetryDisplay::get_setup_priority() const {
  return setup_priority::DATA;
}

/// Process a complete 24-bit frame: extract 3 digits and 3 status bits.
void TublemetryDisplay::process_frame_(uint32_t frame_bits) {
  // Digits, checksum and status bits are decoded by frame_decode.h, which
  // strips the heater flag out of digit 1 (see the comment there).
  const DecodedFrame frame = decode_frame(frame_bits, this->status_layout_);
  const uint8_t *digit_bytes = frame.raw;

  // Checksum gate — p1 bits 6,3,1,0 must be zero in valid frames. With separate
  // Up and Down buttons, p4 bit 0 must also be zero.
  if (!frame.checksum_ok) {
    ESP_LOGW(TAG, "Frame checksum failed (p1=0x%02X p4=0x%X), dropping", digit_bytes[0],
             (unsigned) (frame_bits & 0x07));
    return;
  }

  char decoded[DIGITS_PER_FRAME + 1];
  for (int i = 0; i < DIGITS_PER_FRAME; i++) decoded[i] = frame.chars[i];
  decoded[DIGITS_PER_FRAME] = '\0';

  std::string display_str(decoded, DIGITS_PER_FRAME);

  // Build raw hex string
  char hex_buf[16];
  snprintf(hex_buf, sizeof(hex_buf), "%02X %02X %02X",
           digit_bytes[0], digit_bytes[1], digit_bytes[2]);
  std::string raw_hex(hex_buf);

  // Build digit values (pipe-separated)
  std::string digit_values;
  for (int i = 0; i < DIGITS_PER_FRAME; i++) {
    if (i > 0)
      digit_values += '|';
    digit_values += decoded[i];
  }

  // Calculate decode confidence (percentage of known characters)
  const int known_count = frame.known;
  float confidence = (static_cast<float>(known_count) / DIGITS_PER_FRAME) * 100.0f;

  // Drop partial frames — transitional display states are not actionable
  if (known_count < DIGITS_PER_FRAME) {
    ESP_LOGD(TAG, "Partial frame dropped (raw: %s, confidence: %.0f%%)", raw_hex.c_str(), confidence);
    return;
  }

  // Stability filter — require STABLE_THRESHOLD consecutive identical decoded frames
  if (display_str == this->candidate_display_string_) {
    if (this->stable_count_ < 255) this->stable_count_++;
  } else {
    this->candidate_display_string_ = display_str;
    this->stable_count_ = 1;
  }
  if (this->stable_count_ < STABLE_THRESHOLD) {
    ESP_LOGD(TAG, "Stability: %d/%d for '%s', holding",
             this->stable_count_, STABLE_THRESHOLD, display_str.c_str());
    return;
  }

  // Only publish on change
  bool changed = false;

  if (display_str != this->last_display_string_) {
    this->last_display_string_ = display_str;
    if (this->display_string_sensor_ != nullptr) {
      this->display_string_sensor_->publish_state(display_str);
    }
    changed = true;
    ESP_LOGD(TAG, "Display: '%s' (raw: %s, frame #%lu)",
             display_str.c_str(), raw_hex.c_str(),
             (unsigned long) this->isr_data_.frame_count);
  }

  // Without the heater flag: it can change on every frame while the spa heats
  const uint32_t raw_digits = (frame_bits >> 3) & ~(static_cast<uint32_t>(P1_HEATER_BIT) << 14);
  if (raw_digits != this->last_raw_digits_) {
    this->last_raw_digits_ = raw_digits;
    if (this->raw_hex_sensor_ != nullptr) {
      this->raw_hex_sensor_->publish_state(raw_hex);
    }
    changed = true;
  }

  if (digit_values != this->last_digit_values_) {
    this->last_digit_values_ = digit_values;
    if (this->digit_values_sensor_ != nullptr) {
      this->digit_values_sensor_->publish_state(digit_values);
    }
    changed = true;
  }

  if (this->decode_confidence_sensor_ != nullptr && confidence != this->last_confidence_) {
    this->last_confidence_ = confidence;
    this->decode_confidence_sensor_->publish_state(confidence);
  }

  // Classify display state (temperature, economy, sleep, etc.)
  this->classify_display_state_(display_str);

  // Status bits — heater/pump/light (decoded in frame_decode.h, steadied in status_filter.h)
  const bool heater_changed = this->heater_.feed(frame.heater, millis());
  const bool pump_changed = this->pump_.feed(frame.pump);
  const bool light_changed = this->light_.feed(frame.light);
  if (heater_changed && this->heater_binary_sensor_ != nullptr) {
    this->heater_binary_sensor_->publish_state(this->heater_.on());
  }
  if (pump_changed && this->pump_binary_sensor_ != nullptr) {
    this->pump_binary_sensor_->publish_state(this->pump_.on());
  }
  if (light_changed && this->light_binary_sensor_ != nullptr) {
    this->light_binary_sensor_->publish_state(this->light_.on());
  }
  if (heater_changed || pump_changed || light_changed) {
    ESP_LOGD(TAG, "Status bits: 0x%X (heater %s, pump %s, light %s)", (unsigned) (frame_bits & 0x07),
             this->heater_.on() ? "on" : "off", this->pump_.on() ? "on" : "off",
             this->light_.on() ? "on" : "off");
  }
  if (this->light_switch_ != nullptr) this->light_switch_->feed(frame.light, this->heater_.on());
  if (this->circulation_switch_ != nullptr) this->circulation_switch_->feed(frame.pump, this->heater_.on());

  if (changed) {
    this->publish_timestamp_();
  }
}

/// Classify the display string into a state category.
/// Temperature values are published as raw decoded strings (no unit conversion).
/// HA is responsible for interpreting units.
///
/// Set-mode detection: the controller alternates blank→setpoint→blank when the
/// user holds a button. We detect this pattern and route setpoint flashes to
/// detected_setpoint_sensor_ rather than temperature_sensor_.
void TublemetryDisplay::classify_display_state_(const std::string &display_str) {
  if (this->injector_ != nullptr) {
    this->injector_->note_display();
  }

  std::string stripped;
  for (char c : display_str) {
    if (c != ' ')
      stripped += c;
  }

  std::string state;
  const FaultCode *fault = nullptr;

  // Check if it's a 2-3 digit numeric string (temperature reading)
  bool is_numeric = !stripped.empty() && stripped.length() >= 2 && stripped.length() <= 3;
  if (is_numeric) {
    for (char c : stripped) {
      if (c < '0' || c > '9') {
        is_numeric = false;
        break;
      }
    }
  }

  if (is_numeric) {
    state = "temperature";
    float temp = static_cast<float>(atoi(stripped.c_str()));

    // Check set mode timeout before deciding whether this is a setpoint flash
    if (this->in_set_mode_ && (millis() - this->last_blank_seen_ms_) >= SET_MODE_TIMEOUT_MS) {
      this->in_set_mode_ = false;
      this->set_temp_potential_ = NAN;
      this->setpoint_follower_.end_flashing();
      ESP_LOGD(TAG, "Set mode timeout — returning to normal");
    }

    // Feed raw value to button injector for closed-loop verification
    if (this->injector_ != nullptr) {
      this->injector_->feed_display_temperature(temp);
    }

    if (this->in_set_mode_) {
      // Setpoint flash — record candidate for detected_setpoint_sensor_
      if (temp != this->set_temp_potential_) {  // also true while it is NAN
        if (!std::isnan(this->set_temp_potential_) && this->injector_ != nullptr) {
          this->injector_->note_unconfirmed_number(this->set_temp_potential_);
        }
        this->set_temp_seen_ms_ = millis();
      }
      this->set_temp_potential_ = temp;
      ESP_LOGD(TAG, "Set mode candidate: %.0fF", temp);
    }

    // Water temperature is decided by duration, not by in_set_mode_: the first
    // frame of a flash arrives before any blank. See water_temp_gate.h.
    float water;
    if (this->water_temp_gate_.feed_numeric(temp, millis(), &water)) {
      ESP_LOGD(TAG, "Water temperature: %.0fF", water);
      if (this->temperature_sensor_ != nullptr) {
        this->temperature_sensor_->publish_state(water);
      }
    }
    if (this->water_temp_gate_.maybe_startup_code() && this->injector_ != nullptr) {
      this->injector_->note_startup_number();
    }
  } else if (const FaultCode *code = find_fault(stripped.c_str())) {
    fault = code;
    state = std::strcmp(code->code, "IC") == 0 ? "ICE" : code->code;
  } else if (stripped == "Ec") {
    state = "economy";
  } else if (stripped == "SL" || stripped == "5L") {
    state = "sleep";
  } else if (stripped == "St" || stripped == "5t") {
    state = "standby";
  } else if (stripped == "Pr") {
    state = "priming";
    if (this->injector_ != nullptr) {
      this->injector_->note_priming();
    }
  } else if (stripped == "--" || stripped == "---") {
    state = "startup";
  } else if (stripped.empty()) {
    state = "blank";
    this->in_set_mode_ = true;
    this->last_blank_seen_ms_ = millis();
    ESP_LOGD(TAG, "Set mode entry (blank frame)");
    if (this->injector_ != nullptr) {
      this->injector_->note_blank();
    }

    // Confirmation blank: if we accumulated a candidate, publish detected setpoint
    if (!std::isnan(this->set_temp_potential_)) {
      this->setpoint_follower_.feed_flash(this->set_temp_potential_, this->water_temp_gate_.published(), millis());
      if (std::isnan(this->detected_setpoint_) || this->set_temp_potential_ != this->detected_setpoint_) {
        this->detected_setpoint_ = this->set_temp_potential_;
        if (this->detected_setpoint_sensor_ != nullptr)
          this->detected_setpoint_sensor_->publish_state(this->detected_setpoint_);
        ESP_LOGI(TAG, "Setpoint detected: %.0fF", this->detected_setpoint_);
        this->last_setpoint_capture_ms_ = millis();
      }
      // The sensor publishes changes only, but the injector needs every confirmed
      // flash: a repeat is what proves the panel is already at the target.
      if (this->injector_ != nullptr) {
        this->injector_->set_known_setpoint(this->detected_setpoint_);
        this->injector_->feed_confirmed_setpoint(this->detected_setpoint_, this->set_temp_seen_ms_);
      }
    }
    this->set_temp_potential_ = NAN;
  } else {
    state = "unknown";
  }

  if (fault == nullptr) {
    this->faults_.feed_other(is_numeric, millis());
  } else if (this->stable_count_ >= FaultTracker::STABLE_FRAMES) {
    this->faults_.feed_fault(fault, millis());
  }
  this->publish_fault_();

  if (!is_numeric) {
    this->water_temp_gate_.interrupt(millis(), !stripped.empty());
    if (!stripped.empty()) this->setpoint_follower_.feed_code(millis());
  }

  float followed;
  if (this->follow_panel_ && this->setpoint_number_ != nullptr &&
      this->setpoint_follower_.take(this->injector_ != nullptr && (this->injector_->is_busy() ||
                                                                 this->injector_->temperature_waiting()),
                                    this->setpoint_number_->state, &followed)) {
    ESP_LOGI(TAG, "Setpoint number follows the panel: %.0fF", followed);
    this->setpoint_number_->publish_state(followed);
  }

  if (state != this->last_display_state_) {
    this->last_display_state_ = state;
    if (this->display_state_sensor_ != nullptr) {
      this->display_state_sensor_->publish_state(state);
    }
    ESP_LOGD(TAG, "Display state: %s", state.c_str());
  }
}

void TublemetryDisplay::publish_fault_() {
  if (this->injector_ != nullptr) {
    const FaultCode *holding = this->faults_.holding_buttons(millis());
    this->injector_->note_fault(holding != nullptr ? holding->code : nullptr);
  }

  const FaultCode *fault = this->faults_.fault();
  const std::string text = fault == nullptr ? "No fault" : std::string(fault->code) + ": " + fault->meaning;
  if (text == this->last_fault_) return;
  if (fault != nullptr) {
    ESP_LOGW(TAG, "Spa fault %s", text.c_str());
  } else if (!this->last_fault_.empty()) {
    ESP_LOGI(TAG, "Spa fault is gone");
  }
  this->last_fault_ = text;
  if (this->fault_sensor_ != nullptr) this->fault_sensor_->publish_state(text);
}

/// Publish current timestamp to the last_update sensor.
void TublemetryDisplay::publish_timestamp_() {
  if (this->last_update_sensor_ == nullptr)
    return;

  char buf[32];
  snprintf(buf, sizeof(buf), "uptime:%lu", (unsigned long) millis());
  this->last_update_sensor_->publish_state(std::string(buf));
}

}  // namespace tublemetry_display
}  // namespace esphome
