#include "button_injector.h"
#include "esphome/core/log.h"
#include "esphome/core/hal.h"

#include <cmath>

namespace esphome {
namespace tublemetry_display {

static const char *const TAG = "button_injector";

// --- String helpers ---

const char *ButtonInjector::phase_to_string(InjectorPhase phase) {
  switch (phase) {
    case InjectorPhase::IDLE:       return "idle";
    case InjectorPhase::PROBING:    return "probing";
    case InjectorPhase::ADJUSTING:  return "adjusting";
    case InjectorPhase::VERIFYING:  return "verifying";
    case InjectorPhase::RETRYING:   return "retrying";
    case InjectorPhase::COOLDOWN:   return "cooldown";
    case InjectorPhase::TEST_PRESS: return "test_press";
    case InjectorPhase::REFRESHING: return "refreshing";
    case InjectorPhase::BUTTON_PRESS: return "button_press";
    case InjectorPhase::WAITING:    return "waiting";
    case InjectorPhase::FINDING_DIRECTION: return "finding_direction";
    default:                        return "unknown";
  }
}

const char *ButtonInjector::result_to_string(InjectorResult result) {
  switch (result) {
    case InjectorResult::NONE:            return "none";
    case InjectorResult::SUCCESS:         return "success";
    case InjectorResult::TIMEOUT:         return "timeout";
    case InjectorResult::ABORTED:         return "aborted";
    case InjectorResult::FAILED:          return "failed";
    case InjectorResult::BUDGET_EXCEEDED: return "budget_exceeded";
    default:                              return "unknown";
  }
}

const char *ButtonInjector::button_to_string(PanelButton button) {
  switch (button) {
    case PanelButton::TEMP_UP:   return "temp_up";
    case PanelButton::TEMP_DOWN: return "temp_down";
    case PanelButton::TEMP:      return "temp";
    case PanelButton::LIGHT:     return "light";
    case PanelButton::JETS:      return "jets";
    default:                     return "unknown";
  }
}

// --- Setup ---

void ButtonInjector::setup() {
  // Ensure relays start open (pins LOW = relay off for AQY212EH)
  for (GPIOPin *pin : {this->temp_up_pin_, this->temp_down_pin_, this->temp_pin_, this->light_pin_, this->jets_pin_}) {
    if (pin != nullptr) {
      pin->setup();
      pin->digital_write(false);
    }
  }

  if (!this->is_configured()) {
    ESP_LOGW(TAG, "Temp button pins not configured — setpoint is read-only");
    return;
  }

  ESP_LOGI(TAG, "Button injection ready — pins configured");
  ESP_LOGI(TAG, "Timing: press=%dms, gap=%dms, verify_timeout=%dms, cooldown=%dms",
           (int) this->press_duration_ms_, (int) this->inter_press_delay_ms_,
           (int) this->verify_timeout_ms_, (int) this->cooldown_ms_);

  this->publish_state_();
}

// --- Request temperature ---

bool ButtonInjector::request_temperature(float target) {
  if (!this->is_configured()) {
    ESP_LOGW(TAG, "Cannot set temperature — injection pins not configured");
    return false;
  }
  if (this->refused_for_fault_("Temp")) return false;

  if (this->phase_ == InjectorPhase::BUTTON_PRESS && target >= TEMP_FLOOR && target <= TEMP_CEILING) {
    this->queued_target_ = target;  // half a second at most; loop() picks it up
    this->queued_wait_ms_ = 0;
    return true;
  }

  if (this->is_busy()) {
    ESP_LOGW(TAG, "Cannot set temperature — sequence in progress (phase: %s)",
             phase_to_string(this->phase_));
    return false;
  }

  // Safety clamp
  if (target < TEMP_FLOOR || target > TEMP_CEILING) {
    ESP_LOGW(TAG, "Target %.0fF outside safe range (%.0f-%.0fF) — rejected",
             target, TEMP_FLOOR, TEMP_CEILING);
    return false;
  }

  target = roundf(target);
  this->target_temp_ = target;
  this->sequence_count_++;
  this->held_ = false;
  this->retry_count_ = 0;
  this->restarts_ = 0;
  this->presses_consumed_ = 0;

  if (this->known_setpoint_ == target) {
    if (this->panel_verified_at_(target)) {
      ESP_LOGI(TAG, "Sequence #%lu: panel already verified at %.0fF -- nothing to press",
               (unsigned long) this->sequence_count_, target);
      this->finish_sequence_(InjectorResult::SUCCESS);
      return true;
    }
    // Believed, but not verified recently enough: look at the panel instead.
    this->forget_setpoint_();
  }

  // A Temp press right after Light or Jets is kept apart from it
  const bool after_aux = this->last_aux_press_ms_ != 0 && millis() - this->last_aux_press_ms_ < PANEL_QUIET_MS;
  if (this->single_temp_() || after_aux || this->starting_up_()) {
    ESP_LOGI(TAG, "Starting sequence #%lu: target %.0fF — waiting for the normal display",
             (unsigned long) this->sequence_count_, target);
    this->transition_to_(InjectorPhase::WAITING);
  } else {
    this->start_attempt_();
  }
  return true;
}

void ButtonInjector::start_attempt_() {
  this->direction_known_ = false;
  if (!this->single_temp_() && !std::isnan(this->known_setpoint_)) {
    // Setpoint is known — go directly to adjusting (no probe needed)
    ESP_LOGI(TAG, "Starting sequence #%lu: %.0fF -> %.0fF (known setpoint)",
             (unsigned long) this->sequence_count_,
             this->known_setpoint_, this->target_temp_);
    this->start_adjusting_(this->known_setpoint_);
  } else {
    // Setpoint unknown — probe with one press to discover it
    ESP_LOGI(TAG, "Starting sequence #%lu: target %.0fF — probing setpoint",
             (unsigned long) this->sequence_count_, this->target_temp_);
    this->probed_setpoint_ = NAN;
    this->transition_to_(InjectorPhase::PROBING);
  }
}

// --- Single press ---

void ButtonInjector::press_once(PanelButton button) {
  const char *name = button_to_string(button);
  if (this->pin_for_(button) == nullptr) {
    ESP_LOGW(TAG, "Cannot press %s — this panel has no pin for it", name);
    return;
  }
  if (WaitingPress *press = this->waiting_press_(button)) {
    this->request_press(button);
    press->keep = true;
    return;
  }
  if (this->refused_for_fault_(name)) return;
  if (this->is_busy() && !this->holding_()) {
    ESP_LOGW(TAG, "Cannot press %s — sequence in progress (phase: %s)", name, phase_to_string(this->phase_));
    return;
  }
  this->press_button_ = button;
  this->forget_setpoint_();  // test press changes real setpoint — probe on next sequence
  ESP_LOGI(TAG, "Test press: %s (setpoint cache cleared)", name);
  this->resume_waiting_ = this->holding_();
  this->transition_to_(InjectorPhase::TEST_PRESS);
}

ButtonInjector::WaitingPress *ButtonInjector::waiting_press_(PanelButton button) {
  for (WaitingPress &press : this->waiting_presses_) {
    if (press.button == button) return &press;
  }
  return nullptr;  // a Temp button: those never wait
}

const ButtonInjector::WaitingPress *ButtonInjector::waiting_press_(PanelButton button) const {
  return const_cast<ButtonInjector *>(this)->waiting_press_(button);
}

bool ButtonInjector::request_press(PanelButton button) {
  WaitingPress *press = this->waiting_press_(button);
  if (press == nullptr || this->pin_for_(button) == nullptr) {
    ESP_LOGW(TAG, "Cannot press %s — this panel has no pin for it", button_to_string(button));
    return false;
  }
  if (this->refused_for_fault_(button_to_string(button))) return false;
  if (!press->waiting) {  // loop_waiting_presses_() takes it from here
    press->waiting = true;
    press->keep = false;
    press->since_ms = millis();
    ESP_LOGI(TAG, "%s press requested", button_to_string(button));
  }
  return true;
}

void ButtonInjector::cancel_press(PanelButton button) {
  WaitingPress *press = this->waiting_press_(button);
  if (press != nullptr && press->waiting && !press->keep) {
    press->waiting = false;
    ESP_LOGI(TAG, "%s press no longer needed", button_to_string(button));
  }
}

bool ButtonInjector::press_waiting(PanelButton button) const {
  const WaitingPress *press = this->waiting_press_(button);
  return press != nullptr && press->waiting;
}

uint32_t ButtonInjector::press_count(PanelButton button) const {
  const WaitingPress *press = this->waiting_press_(button);
  return press != nullptr ? press->count : 0;
}

// --- Refresh (net-zero keepalive) ---

void ButtonInjector::refresh() {
  if (!this->is_configured()) {
    ESP_LOGW(TAG, "Cannot refresh — injection pins not configured");
    return;
  }

  if (this->refused_for_fault_("Temp")) return;

  if (this->is_busy()) {
    ESP_LOGW(TAG, "Cannot refresh — sequence in progress (phase: %s)",
             phase_to_string(this->phase_));
    return;
  }

  if (this->starting_up_()) {
    ESP_LOGW(TAG, "Cannot refresh — the spa is starting up");
    return;
  }

  if (this->single_temp_()) {
    if (!this->panel_quiet_()) {
      ESP_LOGW(TAG, "Cannot refresh — another Temp press now would change the setpoint");
      return;
    }
    this->presses_remaining_ = 1;
    this->presses_total_ = 1;
    this->adjusting_up_ = false;
    ESP_LOGI(TAG, "Refresh: one press to reveal the setpoint");
    this->transition_to_(InjectorPhase::REFRESHING);
    return;
  }

  // Set up two presses: first down (presses_remaining_==2), then up (presses_remaining_==1).
  // adjusting_up_ starts false so first press is down.
  // known_setpoint_ is intentionally NOT touched.
  this->presses_remaining_ = 2;
  this->presses_total_ = 2;
  this->adjusting_up_ = false;
  ESP_LOGI(TAG, "Refresh: triggering net-zero REFRESHING phase (down+up)");
  this->transition_to_(InjectorPhase::REFRESHING);
}

bool ButtonInjector::reveal_setpoint() {
  const bool after_aux = this->last_aux_press_ms_ != 0 && millis() - this->last_aux_press_ms_ < PANEL_QUIET_MS;
  bool waiting = this->temperature_waiting();
  for (const WaitingPress &press : this->waiting_presses_) waiting |= press.waiting;
  if (!this->single_temp_() || this->fault_ != nullptr || this->is_busy() || waiting || after_aux ||
      this->starting_up_() || !this->panel_quiet_()) {
    return false;
  }
  this->refresh();
  return true;
}

bool ButtonInjector::changing_temperature() const {
  return this->temperature_waiting() ||
         (this->is_busy() && this->phase_ != InjectorPhase::COOLDOWN && this->phase_ != InjectorPhase::TEST_PRESS &&
          this->phase_ != InjectorPhase::REFRESHING && this->phase_ != InjectorPhase::BUTTON_PRESS);
}

// --- start_adjusting_ helper ---

void ButtonInjector::start_adjusting_(float from_setpoint) {
  int delta = static_cast<int>(roundf(this->target_temp_)) - static_cast<int>(roundf(from_setpoint));
  uint8_t abs_delta = static_cast<uint8_t>(std::abs(delta));
  this->press_budget_ = abs_delta + 2;  // D-06: N+2 budget
  this->presses_consumed_ = 0;

  if (delta == 0) {
    // Already at target — skip straight to verify
    ESP_LOGI(TAG, "Already at %.0fF — skipping adjust, verifying", this->target_temp_);
    this->transition_to_(InjectorPhase::VERIFYING);
    return;
  }

  this->adjusting_up_ = (delta > 0);
  this->presses_remaining_ = abs_delta;
  this->presses_total_ = this->presses_remaining_;

  ESP_LOGI(TAG, "Adjusting: %d %s-presses from %.0fF to %.0fF",
           (int) this->presses_total_,
           this->adjusting_up_ ? "up" : "down",
           from_setpoint, this->target_temp_);
  this->transition_to_(InjectorPhase::ADJUSTING);
}

// --- Main loop ---

bool ButtonInjector::request_temperature_when_settled(float target) {
  if (!this->is_configured() || this->fault_ != nullptr || target < TEMP_FLOOR || target > TEMP_CEILING) {
    return this->request_temperature(target);  // refuses it, and logs why
  }
  if (this->is_busy()) {
    ESP_LOGI(TAG, "Will change to %.0fF after the current change (phase: %s)", target, phase_to_string(this->phase_));
  }
  this->queued_target_ = target;
  this->queued_ms_ = millis();
  this->queued_wait_ms_ = SETTLE_MS;
  return true;
}

void ButtonInjector::loop() {
  if (this->phase_ == InjectorPhase::IDLE && this->temperature_waiting() &&
      millis() - this->queued_ms_ >= this->queued_wait_ms_) {
    const float target = this->queued_target_;
    this->queued_target_ = NAN;
    this->request_temperature(target);
  }
  this->loop_waiting_presses_();
  switch (this->phase_) {
    case InjectorPhase::IDLE:
      return;
    case InjectorPhase::WAITING:
      this->loop_waiting_();
      break;
    case InjectorPhase::PROBING:
      this->loop_probing_();
      break;
    case InjectorPhase::FINDING_DIRECTION:
      this->loop_finding_direction_();
      break;
    case InjectorPhase::ADJUSTING:
      this->loop_adjusting_();
      break;
    case InjectorPhase::VERIFYING:
      this->loop_verifying_();
      break;
    case InjectorPhase::RETRYING:
      this->loop_retrying_();
      break;
    case InjectorPhase::COOLDOWN:
      this->loop_cooldown_();
      break;
    case InjectorPhase::TEST_PRESS:
    case InjectorPhase::BUTTON_PRESS:
      this->loop_button_press_();
      break;
    case InjectorPhase::REFRESHING:
      this->loop_refreshing_();
      break;
  }
}

// --- Phase loops ---

void ButtonInjector::log_held_(uint32_t now) {
  const bool priming = this->priming_();
  if (this->held_ && priming == this->held_for_priming_ && now - this->held_logged_ms_ < HELD_LOG_MS) return;
  this->held_ = true;
  this->held_for_priming_ = priming;
  this->held_logged_ms_ = now;
  ESP_LOGI(TAG, "Holding the change to %.0fF on purpose: %s. It will go ahead when that is over.",
           this->target_temp_,
           priming ? "the spa is priming (Pr), and pressing Temp would end that early"
                   : "the spa or the ESP32 has just started, so numbers on the display may be startup codes");
}

void ButtonInjector::loop_waiting_() {
  const uint32_t now = millis();
  if (this->starting_up_()) this->log_held_(now);
  if (this->priming_()) {
    this->phase_start_ms_ = now;  // takes minutes, and is not a failure
    return;
  }
  const bool after_aux = this->last_aux_press_ms_ != 0 && now - this->last_aux_press_ms_ < PANEL_QUIET_MS;
  if (this->panel_quiet_() && !after_aux && !this->starting_up_()) {
    if (this->held_) {
      this->held_ = false;
      ESP_LOGI(TAG, "Startup is over: going ahead with the change to %.0fF", this->target_temp_);
    }
    this->start_attempt_();
  } else if (now - this->phase_start_ms_ >= WAIT_TIMEOUT_MS) {
    this->finish_sequence_(InjectorResult::TIMEOUT, "panel never went quiet");
  }
}

void ButtonInjector::loop_finding_direction_() {
  const uint32_t now = millis();
  const uint32_t elapsed = now - this->last_action_ms_;

  if (this->pin_active_) {
    if (elapsed >= this->press_duration_ms_) {
      this->release_pin_(this->temp_pin_);
      this->pin_active_ = false;
      this->last_action_ms_ = now;
    }
    return;
  }

  if (this->phase_start_ms_ == this->last_action_ms_) {  // not pressed yet
    if (elapsed < this->inter_press_delay_ms_) {
      return;
    }
    if (this->flash_may_be_over_()) {
      this->finish_sequence_(InjectorResult::TIMEOUT, "too slow, flashing may have ended");
      return;
    }
    this->press_pin_(this->temp_pin_);
    this->pin_active_ = true;
    this->last_action_ms_ = now;
    this->probe_press_ms_ = now;
    return;
  }

  const bool fresh = !std::isnan(this->confirmed_setpoint_) &&
                     static_cast<int32_t>(this->confirmed_setpoint_seen_ms_ - this->probe_press_ms_) > 0;
  // An unchanged reading may just be from before the panel reacted: keep looking.
  if (!fresh || this->confirmed_setpoint_ == this->probed_setpoint_) {
    const bool at_limit = this->probed_setpoint_ <= TEMP_FLOOR || this->probed_setpoint_ >= TEMP_CEILING;
    if (at_limit && now - this->last_press_ms_ >= OWN_FLASH_MS) {
      this->restart_("already at the end of the range, so probably the wrong way");
    } else if (now - this->phase_start_ms_ >= this->verify_timeout_ms_) {
      this->finish_sequence_(InjectorResult::TIMEOUT, "Temp press did not move the setpoint");
    }
    return;
  }

  const float reading = this->confirmed_setpoint_;
  const float moved = reading - this->probed_setpoint_;
  if (std::fabs(moved) != 1.0f) {
    this->finish_sequence_(InjectorResult::TIMEOUT, "unexpected setpoint change");
    return;
  }

  const bool up = moved > 0;
  ESP_LOGI(TAG, "Temp button is moving %s: %.0fF -> %.0fF", up ? "up" : "down", this->probed_setpoint_, reading);
  if (reading == this->target_temp_) {
    this->finish_sequence_(InjectorResult::SUCCESS);
  } else if (up != (this->target_temp_ > reading)) {
    this->restart_("Temp button is moving the wrong way");
  } else {
    this->direction_known_ = true;
    this->start_adjusting_(reading);
  }
}

void ButtonInjector::loop_probing_() {
  uint32_t now = millis();
  uint32_t elapsed = now - this->last_action_ms_;

  if (this->pin_active_) {
    // Press is active — wait for press duration then release
    if (elapsed >= this->press_duration_ms_) {
      this->release_pin_(this->temp_pin_for_(false));
      this->pin_active_ = false;
      this->last_action_ms_ = now;
    }
  } else if (std::isnan(this->probed_setpoint_)) {
    if (elapsed < this->inter_press_delay_ms_) {
      // Still waiting after release for display to update
      return;
    }

    // Time to fire the probe press or read the result
    if (this->phase_start_ms_ == this->last_action_ms_) {
      if (this->single_temp_() && !this->panel_quiet_()) {
        this->transition_to_(InjectorPhase::WAITING);  // someone just started using the panel
        return;
      }
      // Haven't pressed yet — fire the probe press (down, if there is a choice)
      this->press_pin_(this->temp_pin_for_(false));
      this->pin_active_ = true;
      this->last_action_ms_ = now;
      this->probe_press_ms_ = now;
    } else {
      // Press has been released and we've waited — use the setpoint the panel
      // flashes in response. The plain display reading is NOT good enough: until
      // the flash starts it is still the water temperature.
      if (!std::isnan(this->confirmed_setpoint_) &&
          static_cast<int32_t>(this->confirmed_setpoint_seen_ms_ - this->probe_press_ms_) > 0) {
        this->probed_setpoint_ = this->confirmed_setpoint_;
        ESP_LOGI(TAG, "Probed setpoint: %.0fF (flash after probe press)", this->probed_setpoint_);
        if (this->single_temp_() && this->probed_setpoint_ != this->target_temp_) {
          this->transition_to_(InjectorPhase::FINDING_DIRECTION);
        } else {
          this->start_adjusting_(this->probed_setpoint_);
        }
      } else {
        // No flash yet — keep waiting (verify timeout will catch runaway)
        uint32_t total_elapsed = now - this->phase_start_ms_;
        if (total_elapsed >= this->verify_timeout_ms_) {
          this->finish_sequence_(InjectorResult::TIMEOUT, "probe: no setpoint flash");
        }
      }
    }
  }
}

void ButtonInjector::loop_adjusting_() {
  uint32_t now = millis();
  uint32_t elapsed = now - this->last_action_ms_;
  GPIOPin *pin = this->temp_pin_for_(this->adjusting_up_);

  if (this->pin_active_) {
    if (elapsed >= this->press_duration_ms_) {
      this->release_pin_(pin);
      this->pin_active_ = false;
      this->last_action_ms_ = now;
      this->presses_remaining_--;
      this->presses_consumed_++;

      // D-06: Budget enforcement
      if (this->presses_consumed_ > this->press_budget_) {
        ESP_LOGW(TAG, "Press budget exceeded (%d/%d) -- aborting attempt",
                 (int)this->presses_consumed_, (int)this->press_budget_);
        this->release_all_pins_();
        this->attempt_failed_(/* budget_exceeded = */ true);
        return;
      }

      uint8_t completed = this->presses_total_ - this->presses_remaining_;
      ESP_LOGD(TAG, "Adjust press %d/%d complete (%s)",
               (int) completed, (int) this->presses_total_,
               this->adjusting_up_ ? "up" : "down");

      if (this->presses_remaining_ == 0) {
        ESP_LOGI(TAG, "Adjust complete — verifying display shows %.0fF", this->target_temp_);
        this->transition_to_(InjectorPhase::VERIFYING);
      }
    }
  } else {
    if (elapsed >= this->inter_press_delay_ms_) {
      if (this->single_temp_() && this->flash_may_be_over_()) {
        this->finish_sequence_(InjectorResult::TIMEOUT, "too slow, flashing may have ended");
        return;
      }
      this->press_pin_(pin);
      this->pin_active_ = true;
      this->last_action_ms_ = now;
    }
  }
}

void ButtonInjector::loop_verifying_() {
  uint32_t now = millis();
  uint32_t elapsed = now - this->phase_start_ms_;

  // Verification MUST use a CONFIRMED setpoint captured during THIS verify window
  // (set-mode flash). Raw display temperature is the idle WATER temperature in
  // normal mode and can coincidentally equal the target -> false success (Defect 2).
  bool have_fresh_confirm =
      !std::isnan(this->confirmed_setpoint_) &&
      static_cast<int32_t>(this->confirmed_setpoint_seen_ms_ - this->phase_start_ms_) >= 0;

  if (have_fresh_confirm) {
    if (this->confirmed_setpoint_ == this->target_temp_) {
      ESP_LOGI(TAG, "Verified: confirmed setpoint %.0fF == target -- success", this->target_temp_);
      this->finish_sequence_(InjectorResult::SUCCESS);
      return;
    }

    // Panel is short of (or past) target -- e.g. the Balboa wake/flash press was
    // consumed without changing the setpoint (Defect 1). Drive the remaining delta
    // within the N+2 budget. This closed loop is immune to the wake press.
    int remaining = static_cast<int>(roundf(this->target_temp_)) -
                    static_cast<int>(roundf(this->confirmed_setpoint_));
    if (this->single_temp_() && (!this->direction_known_ || (remaining > 0) != this->adjusting_up_)) {
      this->restart_("setpoint is past the target");  // cannot turn around while it flashes
      return;
    }
    if (remaining != 0 && this->presses_consumed_ < this->press_budget_) {
      uint8_t budget_left = this->press_budget_ - this->presses_consumed_;
      uint8_t more = static_cast<uint8_t>(std::abs(remaining));
      if (more > budget_left) more = budget_left;
      this->adjusting_up_ = (remaining > 0);
      this->presses_remaining_ = more;
      this->presses_total_ = more;  // keep presses_consumed_/press_budget_ intact
      ESP_LOGW(TAG, "Setpoint short: confirmed %.0fF, target %.0fF -- %d more %s-press(es)",
               this->confirmed_setpoint_, this->target_temp_, (int) more,
               this->adjusting_up_ ? "up" : "down");
      this->transition_to_(InjectorPhase::ADJUSTING);
      return;
    }

    // The panel says it is NOT at the target and no presses are left to fix it.
    // Start over now: waiting longer only gives a stray water-temperature
    // reading the chance to pass for a match.
    ESP_LOGW(TAG, "Confirmed %.0fF, target %.0fF, press budget used up -- attempt failed",
             this->confirmed_setpoint_, this->target_temp_);
    this->finish_sequence_(InjectorResult::BUDGET_EXCEEDED, "wrong setpoint, press budget used up");
    return;
  }

  if (elapsed >= this->verify_timeout_ms_) {
    ESP_LOGW(TAG, "Verification timeout after %dms -- confirmed setpoint %.0fF, expected %.0fF",
             (int) elapsed,
             std::isnan(this->confirmed_setpoint_) ? -1.0f : this->confirmed_setpoint_,
             this->target_temp_);
    this->finish_sequence_(InjectorResult::TIMEOUT, "verification timeout");
  }
}

void ButtonInjector::loop_cooldown_() {
  uint32_t now = millis();
  uint32_t elapsed = now - this->phase_start_ms_;

  if (elapsed >= this->cooldown_ms_) {
    ESP_LOGD(TAG, "Cooldown complete — ready for next sequence");
    this->transition_to_(InjectorPhase::IDLE);
  }
}

void ButtonInjector::loop_waiting_presses_() {
  const uint32_t now = millis();
  // Our own temperature change is worth waiting for, as long as it is going well.
  // One that is held for the startup is not: that takes minutes.
  const bool holding = this->holding_();
  const bool our_turn =
      this->is_busy() && !holding && this->phase_ != InjectorPhase::RETRYING && this->retry_count_ == 0;
  for (WaitingPress &press : this->waiting_presses_) {
    if (!press.waiting) {
      continue;
    }
    if (our_turn) {
      press.since_ms = now;
    } else if (now - press.since_ms >= AUX_WAIT_MS) {
      press.waiting = false;
      ESP_LOGW(TAG, "Dropped %s press — the panel was busy or unreadable for %ds", button_to_string(press.button),
               (int) (AUX_WAIT_MS / 1000));
    } else if ((this->phase_ == InjectorPhase::IDLE || this->holding_()) && this->panel_quiet_()) {
      this->resume_waiting_ = holding;
      this->press_button_ = press.button;
      ESP_LOGI(TAG, "Pressing %s", button_to_string(press.button));
      this->transition_to_(InjectorPhase::BUTTON_PRESS);
    }
  }
}

void ButtonInjector::loop_button_press_() {
  uint32_t now = millis();
  uint32_t elapsed = now - this->last_action_ms_;
  GPIOPin *pin = this->pin_for_(this->press_button_);

  if (this->pin_active_) {
    if (elapsed >= this->press_duration_ms_) {
      this->release_pin_(pin);
      this->pin_active_ = false;
      ESP_LOGI(TAG, "Press complete (%s)", button_to_string(this->press_button_));
      // No cooldown after Light or Jets: a temperature change keeps its own distance
      this->press_done_(this->phase_ == InjectorPhase::BUTTON_PRESS ? InjectorPhase::IDLE : InjectorPhase::COOLDOWN);
    }
  } else {
    if (elapsed >= this->inter_press_delay_ms_) {
      if (this->phase_ == InjectorPhase::BUTTON_PRESS) {
        WaitingPress *press = this->waiting_press_(this->press_button_);
        // Taken back, or someone pressed Temp on the panel since it was accepted.
        // In that case it is still waiting, so it is tried again.
        if (!press->waiting || !this->panel_quiet_()) {
          this->press_done_(InjectorPhase::IDLE);
          return;
        }
        press->waiting = false;
        press->count++;
      }
      this->press_pin_(pin);
      this->pin_active_ = true;
      this->last_action_ms_ = now;
    }
  }
}

void ButtonInjector::press_done_(InjectorPhase next) {
  // The held change keeps its own distance from the press, see loop_waiting_()
  this->transition_to_(this->resume_waiting_ ? InjectorPhase::WAITING : next);
}

// --- Fresh start (single Temp button) ---

void ButtonInjector::restart_(const std::string &reason) {
  this->forget_setpoint_();
  if (this->restarts_ >= MAX_RESTARTS) {
    if (!std::isnan(this->confirmed_setpoint_)) {
      this->last_confirmed_setpoint_ = this->confirmed_setpoint_;  // report where the panel really is
    }
    this->finish_sequence_(InjectorResult::FAILED, reason);
    return;
  }
  this->restarts_++;
  ESP_LOGI(TAG, "Fresh start %d/%d: %s", (int) this->restarts_, (int) MAX_RESTARTS, reason.c_str());
  this->transition_to_(InjectorPhase::WAITING);
}

bool ButtonInjector::flash_may_be_over_() const { return millis() - this->last_press_ms_ > FLASH_SAFE_MS; }

// --- Retry logic ---

void ButtonInjector::loop_retrying_() {
  uint32_t now = millis();
  uint32_t elapsed = now - this->phase_start_ms_;

  if (elapsed >= this->retry_backoff_ms_) {
    ESP_LOGI(TAG, "Retry %d/%d: backoff complete (%dms), re-probing",
             (int)this->retry_count_, (int)this->max_retries_,
             (int)this->retry_backoff_ms_);
    // D-01: Always re-probe from scratch -- invalidate cache
    this->forget_setpoint_();
    this->probed_setpoint_ = NAN;
    this->transition_to_(this->single_temp_() || this->starting_up_() ? InjectorPhase::WAITING : InjectorPhase::PROBING);
  }
}

void ButtonInjector::attempt_failed_(bool budget_exceeded) {
  if (this->retry_count_ < this->max_retries_) {
    this->retry_count_++;
    this->retry_backoff_ms_ = this->calculate_backoff_ms_(this->retry_count_);
    ESP_LOGW(TAG, "Attempt failed (%s) -- retry %d/%d in %dms",
             budget_exceeded ? "budget exceeded" : "timeout",
             (int)this->retry_count_, (int)this->max_retries_,
             (int)this->retry_backoff_ms_);
    this->forget_setpoint_();  // D-01
    this->transition_to_(InjectorPhase::RETRYING);
  } else {
    ESP_LOGE(TAG, "All %d retries exhausted -- marking FAILED",
             (int)this->max_retries_);
    this->finish_sequence_(InjectorResult::FAILED,
                           budget_exceeded ? "budget exceeded, retries exhausted"
                                           : "timeout, retries exhausted");
  }
}

uint32_t ButtonInjector::calculate_backoff_ms_(uint8_t retry_num) {
  // D-03: 5s, 15s, 45s exponential backoff
  static const uint32_t BACKOFF_TABLE[] = {5000, 15000, 45000};
  if (retry_num == 0 || retry_num > 3) return 5000;
  return BACKOFF_TABLE[retry_num - 1];
}

// --- Feed display temperature ---

void ButtonInjector::loop_refreshing_() {
  uint32_t now = millis();
  uint32_t elapsed = now - this->last_action_ms_;

  // Direction: first press (presses_remaining_==2) is DOWN, second (presses_remaining_==1) is UP.
  // adjusting_up_ starts false (set in refresh()); flip to true after first press completes.
  GPIOPin *pin = this->temp_pin_for_(this->adjusting_up_);

  if (this->pin_active_) {
    if (elapsed >= this->press_duration_ms_) {
      this->release_pin_(pin);
      this->pin_active_ = false;
      this->last_action_ms_ = now;
      this->presses_remaining_--;

      ESP_LOGD(TAG, "Refresh press complete (%s), %d remaining",
               this->adjusting_up_ ? "up" : "down",
               (int) this->presses_remaining_);

      if (this->presses_remaining_ == 0) {
        ESP_LOGI(TAG, "Refresh complete -- net-zero, transitioning to COOLDOWN");
        // known_setpoint_ is intentionally NOT modified here
        this->transition_to_(InjectorPhase::COOLDOWN);
        return;
      }

      // Flip direction for the next press (down->up)
      this->adjusting_up_ = !this->adjusting_up_;
    }
  } else {
    if (elapsed >= this->inter_press_delay_ms_) {
      // Re-read pin after possible direction flip
      GPIOPin *next_pin = this->temp_pin_for_(this->adjusting_up_);
      this->press_pin_(next_pin);
      this->pin_active_ = true;
      this->last_action_ms_ = now;
    }
  }
}

void ButtonInjector::feed_display_temperature(float temp) {
  this->last_display_temp_ = temp;
}

void ButtonInjector::feed_confirmed_setpoint(float temp, uint32_t seen_ms) {
  this->confirmed_setpoint_ = temp;
  this->confirmed_setpoint_seen_ms_ = seen_ms;
  // A repeat of the verified value renews the trust; nothing else grants it.
  if (temp == this->trusted_setpoint_) {
    this->trusted_ms_ = millis();
  }
}

// --- What we know about the panel ---

void ButtonInjector::set_known_setpoint(float sp) {
  const bool ours = this->phase_ != InjectorPhase::IDLE && this->phase_ != InjectorPhase::WAITING && this->phase_ != InjectorPhase::COOLDOWN &&
                    this->phase_ != InjectorPhase::TEST_PRESS && this->phase_ != InjectorPhase::BUTTON_PRESS;
  if (ours) {
    this->known_setpoint_ = sp;
  } else if (sp != this->known_setpoint_) {
    this->forget_setpoint_();
  }
}

void ButtonInjector::note_display() {
  const uint32_t now = millis();
  if (now - this->last_frame_ms_ > DISPLAY_GAP_MS) {
    this->quiet_since_ms_ = now;
  }
  this->last_frame_ms_ = now;
}

void ButtonInjector::note_fault(const char *code) {
  const bool started = this->fault_ == nullptr && code != nullptr;
  this->fault_ = code;
  if (!started) return;
  bool waiting = this->temperature_waiting();
  for (const WaitingPress &press : this->waiting_presses_) waiting |= press.waiting;
  if (waiting || (this->is_busy() && this->phase_ != InjectorPhase::COOLDOWN)) {
    ESP_LOGW(TAG, "Stopping all button presses: the spa shows fault %s", code);
    this->abort();
  }
}

bool ButtonInjector::refused_for_fault_(const char *what) {
  if (this->fault_ == nullptr) return false;
  ESP_LOGW(TAG, "Not pressing %s on purpose: the spa shows fault %s, and a press could reset it. Check the spa first.",
           what, this->fault_);
  if (this->last_command_result_sensor_ != nullptr) this->last_command_result_sensor_->publish_state("spa_fault");
  return true;
}

void ButtonInjector::note_priming() { this->priming_ms_ = millis(); }

bool ButtonInjector::priming_() const {
  return this->priming_ms_ != 0 && millis() - this->priming_ms_ < STARTUP_OVER_MS;
}

void ButtonInjector::note_startup_number() { this->startup_number_ms_ = millis(); }

bool ButtonInjector::starting_up_() const {
  return this->priming_() ||
         (this->startup_number_ms_ != 0 && millis() - this->startup_number_ms_ < STARTUP_OVER_MS);
}

bool ButtonInjector::holding_() const { return this->phase_ == InjectorPhase::WAITING && this->starting_up_(); }

bool ButtonInjector::panel_quiet_() const {
  const uint32_t now = millis();
  return now - this->last_frame_ms_ <= DISPLAY_GAP_MS && now - this->quiet_since_ms_ >= PANEL_QUIET_MS &&
         now - this->last_press_ms_ >= PANEL_QUIET_MS;
}

void ButtonInjector::note_blank() {
  this->quiet_since_ms_ = millis();
  if (this->phase_ == InjectorPhase::IDLE && millis() - this->last_press_ms_ > OWN_FLASH_MS) {
    this->forget_setpoint_();
  }
}

void ButtonInjector::note_unconfirmed_number(float temp) {
  const bool resting = this->phase_ == InjectorPhase::IDLE || this->phase_ == InjectorPhase::COOLDOWN;
  if (resting && temp != this->trusted_setpoint_) {
    this->forget_setpoint_();
  }
}

bool ButtonInjector::panel_verified_at_(float target) const {
  return this->trusted_setpoint_ == target && millis() - this->trusted_ms_ < TRUST_MS;
}

void ButtonInjector::forget_setpoint_() {
  this->known_setpoint_ = NAN;
  this->trusted_setpoint_ = NAN;
}

// --- Abort ---

void ButtonInjector::abort() {
  this->queued_target_ = NAN;
  for (WaitingPress &press : this->waiting_presses_) {
    press.waiting = false;
  }
  if (this->phase_ == InjectorPhase::IDLE) {
    return;
  }

  ESP_LOGW(TAG, "Aborting sequence in phase: %s", phase_to_string(this->phase_));
  this->release_all_pins_();
  this->finish_sequence_(InjectorResult::ABORTED, "manually aborted");
}

// --- Internal helpers ---

void ButtonInjector::transition_to_(InjectorPhase new_phase) {
  ESP_LOGD(TAG, "Phase: %s -> %s", phase_to_string(this->phase_), phase_to_string(new_phase));
  this->phase_ = new_phase;
  this->phase_start_ms_ = millis();
  this->last_action_ms_ = millis();
  this->pin_active_ = false;
  if (new_phase == InjectorPhase::PROBING || new_phase == InjectorPhase::VERIFYING ||
      new_phase == InjectorPhase::FINDING_DIRECTION) {
    this->confirmed_setpoint_ = NAN;  // only a flash from this phase counts
  }
  this->publish_state_();
}

GPIOPin *ButtonInjector::temp_pin_for_(bool up) const {
  if (this->single_temp_()) {
    return this->temp_pin_;
  }
  return up ? this->temp_up_pin_ : this->temp_down_pin_;
}

GPIOPin *ButtonInjector::pin_for_(PanelButton button) const {
  switch (button) {
    case PanelButton::TEMP_UP:   return this->temp_up_pin_;
    case PanelButton::TEMP_DOWN: return this->temp_down_pin_;
    case PanelButton::TEMP:      return this->temp_pin_;
    case PanelButton::LIGHT:     return this->light_pin_;
    case PanelButton::JETS:      return this->jets_pin_;
    default:                     return nullptr;
  }
}

void ButtonInjector::press_pin_(GPIOPin *pin) {
  if (pin != nullptr) {
    pin->digital_write(true);
    const bool aux = pin == this->light_pin_ || pin == this->jets_pin_;
    (aux ? this->last_aux_press_ms_ : this->last_press_ms_) = millis();
  }
}

void ButtonInjector::release_pin_(GPIOPin *pin) {
  if (pin != nullptr) {
    pin->digital_write(false);
  }
}

void ButtonInjector::release_all_pins_() {
  this->release_pin_(this->temp_up_pin_);
  this->release_pin_(this->temp_down_pin_);
  this->release_pin_(this->temp_pin_);
  this->release_pin_(this->light_pin_);
  this->release_pin_(this->jets_pin_);
  this->pin_active_ = false;
}

void ButtonInjector::publish_state_() {
  if (this->injection_state_sensor_ != nullptr) {
    std::string state = phase_to_string(this->phase_);
    if (this->phase_ != InjectorPhase::IDLE && this->phase_ != InjectorPhase::BUTTON_PRESS && this->target_temp_ > 0) {
      char buf[32];
      snprintf(buf, sizeof(buf), "%s:%.0f", state.c_str(), this->target_temp_);
      state = std::string(buf);
    }
    this->injection_state_sensor_->publish_state(state);
  }

  // injection_phase sensor (clean phase name without target suffix)
  if (this->injection_phase_sensor_ != nullptr) {
    this->injection_phase_sensor_->publish_state(phase_to_string(this->phase_));
  }

  // retry_count sensor
  if (this->retry_count_sensor_ != nullptr) {
    this->retry_count_sensor_->publish_state(static_cast<float>(this->retry_count_));
  }
}

void ButtonInjector::finish_sequence_(InjectorResult result, const std::string &error) {
  this->release_all_pins_();
  this->last_result_ = result;
  this->last_error_ = error;

  if (result == InjectorResult::SUCCESS) {
    this->success_count_++;
    this->known_setpoint_ = this->target_temp_;
    if (this->phase_ == InjectorPhase::VERIFYING || this->phase_ == InjectorPhase::FINDING_DIRECTION) {  // not when nothing was pressed
      this->trusted_setpoint_ = this->target_temp_;
      this->trusted_ms_ = millis();
    }
    this->last_confirmed_setpoint_ = this->target_temp_;

    // D-14: Publish confirmed setpoint
    if (this->setpoint_number_ != nullptr) {
      this->setpoint_number_->publish_state(this->target_temp_);
    }
  } else if (result == InjectorResult::TIMEOUT || result == InjectorResult::BUDGET_EXCEEDED) {
    // Route through retry logic
    this->forget_setpoint_();
    this->attempt_failed_(result == InjectorResult::BUDGET_EXCEEDED);
    // attempt_failed_ handles transition (RETRYING or COOLDOWN+FAILED)

    // Publish result sensor
    if (this->last_command_result_sensor_ != nullptr) {
      this->last_command_result_sensor_->publish_state(result_to_string(this->last_result_));
    }
    return;  // attempt_failed_ already handled transition
  } else if (result == InjectorResult::FAILED) {
    this->forget_setpoint_();

    // D-14: Revert setpoint to last known on FAILED
    if (this->setpoint_number_ != nullptr && !std::isnan(this->last_confirmed_setpoint_)) {
      this->setpoint_number_->publish_state(this->last_confirmed_setpoint_);
    }
  } else {
    // ABORTED
    this->forget_setpoint_();
  }

  ESP_LOGI(TAG, "Sequence #%lu finished: %s (total: %lu success, %lu total)",
           (unsigned long) this->sequence_count_,
           result_to_string(result),
           (unsigned long) this->success_count_,
           (unsigned long) this->sequence_count_);

  if (!error.empty()) {
    ESP_LOGW(TAG, "Last error: %s", error.c_str());
  }

  // Publish result sensor
  if (this->last_command_result_sensor_ != nullptr) {
    this->last_command_result_sensor_->publish_state(result_to_string(result));
  }

  this->transition_to_(InjectorPhase::COOLDOWN);
}

}  // namespace tublemetry_display
}  // namespace esphome
