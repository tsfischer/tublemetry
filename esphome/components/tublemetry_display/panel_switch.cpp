#include "panel_switch.h"
#include "esphome/core/log.h"
#include "esphome/core/hal.h"

namespace esphome {
namespace tublemetry_display {

static const char *const TAG = "panel_switch";

void PanelSwitch::feed(bool on, bool heater) {
  if (this->stable_ == 0 || on != this->candidate_) {
    this->candidate_ = on;
    this->stable_ = 1;
  } else if (this->stable_ < STABLE_FRAMES) {
    this->stable_++;
  }
  if (this->stable_ < STABLE_FRAMES) {
    return;
  }
  this->on_ = on;
  this->heater_ = heater;
  this->seen_ms_ = millis();
  this->known_ = true;
  this->publish_state(on);  // sends changes only
}

void PanelSwitch::write_state(bool state) {
  // The state is not published here: the panel decides what it is.
  // Asking again for what is already under way must not start it over.
  this->requested_ = this->step_ == Step::IDLE || state != this->target_;
  this->wanted_ = state;
}

bool PanelSwitch::readable_() const {
  return this->known_ && millis() - this->seen_ms_ < ButtonInjector::DISPLAY_GAP_MS;
}

bool PanelSwitch::no_press_needed_() const {
  if (this->on_ == this->target_) {
    return true;
  }
  // Only before the first press: after it the pump is on high, and it takes the
  // second press to bring it back down.
  return this->is_pump_() && !this->target_ && this->heater_ && this->presses_ == 0;
}

void PanelSwitch::decide_(ButtonInjector *injector) {
  const char *name = ButtonInjector::button_to_string(this->button_);
  if (!this->readable_()) {
    if (millis() - this->step_ms_ >= ButtonInjector::AUX_WAIT_MS) {
      ESP_LOGW(TAG, "%s: gave up, the display could not be read", name);
      this->step_ = Step::IDLE;
    }
    return;
  }
  if (this->no_press_needed_()) {
    if (this->on_ != this->target_) {
      ESP_LOGI(TAG, "%s: left on, the spa is heating", name);
    }
    this->step_ = Step::IDLE;
    return;
  }
  if (this->presses_ >= this->max_presses_()) {
    ESP_LOGW(TAG, "%s: still %s after %d press(es)", name, this->on_ ? "on" : "off", (int) this->presses_);
    this->step_ = Step::IDLE;
    return;
  }
  this->press_count_ = injector->press_count(this->button_);
  this->step_ = injector->request_press(this->button_) ? Step::PRESSING : Step::IDLE;
}

void PanelSwitch::loop(ButtonInjector *injector) {
  if (!this->is_busy()) {
    return;
  }
  if (injector == nullptr) {
    ESP_LOGW(TAG, "Read-only mode: no button to press");
    this->requested_ = false;
    return;
  }

  if (this->step_ == Step::PRESSING && injector->press_count(this->button_) != this->press_count_) {
    this->presses_++;
    this->step_ = Step::SETTLING;
    this->step_ms_ = millis();
  }

  // Once a button has been pressed, finish first: a pump left halfway through
  // "off" would be on high.
  if (this->requested_ && (this->step_ == Step::IDLE || this->presses_ == 0)) {
    if (this->step_ == Step::PRESSING) {
      injector->cancel_press(this->button_);
    }
    this->requested_ = false;
    this->target_ = this->wanted_;
    this->presses_ = 0;
    this->step_ = Step::DECIDING;
    this->step_ms_ = millis();
  }

  switch (this->step_) {
    case Step::IDLE:
      break;
    case Step::DECIDING:
      this->decide_(injector);
      break;
    case Step::PRESSING:
      if (!injector->press_waiting(this->button_)) {
        this->step_ = Step::IDLE;  // dropped; the injector said why
      } else if (this->readable_() && this->no_press_needed_()) {
        // It changed while the press was waiting, so pressing would undo it
        injector->cancel_press(this->button_);
        this->step_ = Step::DECIDING;
        this->step_ms_ = millis();
      }
      break;
    case Step::SETTLING:
      if (millis() - this->step_ms_ >= SETTLE_MS) {
        this->step_ = Step::DECIDING;
        this->step_ms_ = millis();
      }
      break;
  }
}

}  // namespace tublemetry_display
}  // namespace esphome
