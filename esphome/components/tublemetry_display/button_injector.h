#pragma once

#include "esphome/core/component.h"
#include "esphome/core/gpio.h"
#include "esphome/components/text_sensor/text_sensor.h"
#include "esphome/components/number/number.h"
#include "esphome/components/sensor/sensor.h"

#include <string>

namespace esphome {
namespace tublemetry_display {

/// The panel's buttons, by what they do. Which pin each one is on depends on the
/// panel and is decided once, in panel_layout.py.
enum class PanelButton : uint8_t {
  TEMP_UP = 0,  // two-Temp-button panels
  TEMP_DOWN,    // two-Temp-button panels
  TEMP,         // single-Temp-button panels
  LIGHT,
  JETS,
};

/// State machine phases for button injection sequence.
enum class InjectorPhase : uint8_t {
  IDLE = 0,       // No sequence in progress
  PROBING,        // One down press to reveal current setpoint from display
  ADJUSTING,      // Pressing up or down to reach target from known setpoint
  VERIFYING,      // Waiting for display stream to confirm setpoint
  RETRYING,       // Backoff wait before re-probe attempt
  COOLDOWN,       // Brief pause after sequence before accepting new requests
  TEST_PRESS,     // Single raw press for hardware testing (bypasses sequence)
  REFRESHING,     // Net-zero two-press sequence (down then up) to force setpoint flash
  BUTTON_PRESS,   // Single Light or Jets press
  WAITING,        // Waiting for the normal display before pressing Temp
  FINDING_DIRECTION,  // Single Temp button: one press to see which way it moves
};

/// Result of the last completed sequence.
enum class InjectorResult : uint8_t {
  NONE = 0,           // No sequence has run yet
  SUCCESS,            // Display confirmed target temperature
  TIMEOUT,            // Verification timed out waiting for display confirmation
  ABORTED,            // Sequence was aborted (e.g. new request while verifying)
  FAILED,             // All retries exhausted
  BUDGET_EXCEEDED,    // Attempt exceeded press budget (triggers retry)
};

/// Non-blocking button injection via photorelay GPIO outputs.
///
/// Strategy:
///   - If the panel is verified to be at the target already: succeed at once,
///     without pressing anything (see trusted_setpoint_).
///   - If the current setpoint is known (cached from last success): calculate
///     the exact delta and press up or down accordingly. No sweep.
///   - If the setpoint is unknown (first boot or reset): press down once to
///     reveal the setpoint on the display (PROBING), then adjust from there.
///
/// Single Temp button (temp_pin set): the panel picks the direction, keeps it while
/// the setpoint flashes, and reverses it next time. So every command
///   1. waits for the normal display, so it never joins someone else's session,
///   2. presses once to reveal the setpoint (PROBING),
///   3. presses once more and reads which way it moved (FINDING_DIRECTION),
///   4. right way: sends the rest in one run and verifies; wrong way: back to 1.
/// The approach follows kgstorm/Balboa-GS5xx (MIT).
///
/// All timing is non-blocking — call loop() from the parent component's loop.
class ButtonInjector {
 public:
  // --- Configuration (called from codegen) ---
  void set_temp_up_pin(GPIOPin *pin) { this->temp_up_pin_ = pin; }
  void set_temp_down_pin(GPIOPin *pin) { this->temp_down_pin_ = pin; }

  void set_temp_pin(GPIOPin *pin) { this->temp_pin_ = pin; }
  void set_light_pin(GPIOPin *pin) { this->light_pin_ = pin; }
  void set_jets_pin(GPIOPin *pin) { this->jets_pin_ = pin; }

  /// Press duration in milliseconds (how long the relay closes).
  void set_press_duration_ms(uint32_t ms) { this->press_duration_ms_ = ms; }

  /// Delay between presses in milliseconds (relay open between presses).
  void set_inter_press_delay_ms(uint32_t ms) { this->inter_press_delay_ms_ = ms; }

  /// Verification timeout in milliseconds (how long to wait for display confirmation).
  void set_verify_timeout_ms(uint32_t ms) { this->verify_timeout_ms_ = ms; }

  /// Cooldown period after sequence completes before accepting new requests.
  void set_cooldown_ms(uint32_t ms) { this->cooldown_ms_ = ms; }

  // --- Diagnostic sensor setters ---
  void set_injection_state_sensor(text_sensor::TextSensor *s) { this->injection_state_sensor_ = s; }
  void set_last_command_result_sensor(text_sensor::TextSensor *s) { this->last_command_result_sensor_ = s; }
  void set_injection_phase_sensor(text_sensor::TextSensor *s) { this->injection_phase_sensor_ = s; }
  void set_retry_count_sensor(sensor::Sensor *s) { this->retry_count_sensor_ = s; }

  // --- Deferred setpoint publish (D-14) ---
  void set_setpoint_number(number::Number *n) { this->setpoint_number_ = n; }
  void set_last_confirmed_setpoint(float sp) { this->last_confirmed_setpoint_ = sp; }

  // --- Setup (called once from parent setup) ---
  void setup();

  // --- Runtime ---

  /// Request a temperature change. Returns true if accepted, false if rejected
  /// (out of range, sequence in progress, no pins configured).
  bool request_temperature(float target);

  /// The same, once the target has stopped changing for SETTLE_MS: the arrows on
  /// HA's number box send every step. During a sequence the newest target waits
  /// for its end instead of being refused.
  bool request_temperature_when_settled(float target);
  /// A target is waiting to settle, or for the current sequence to end.
  bool temperature_waiting() const { return !std::isnan(this->queued_target_); }

  /// Fire a single raw button press for hardware validation. Only works when IDLE, or
  /// while a temperature change is held for the startup.
  void press_once(bool temp_up) { this->press_once(temp_up ? PanelButton::TEMP_UP : PanelButton::TEMP_DOWN); }

  /// Press one named button once. Temp presses only work when IDLE, or while a
  /// temperature change is held for the startup.
  ///
  /// Temp followed by Light changes the heating mode, and Temp followed by Jets
  /// opens filter programming. So Light and Jets wait until the panel is quiet
  /// (see panel_quiet_), whoever pressed Temp, and are dropped after
  /// AUX_WAIT_MS. Asking again for a button that is still waiting changes nothing.
  void press_once(PanelButton button);

  /// For the Light and Jets switches: the same waiting press, which can still be
  /// taken back. Returns false if this panel has no pin for it.
  bool request_press(PanelButton button);
  /// Take back a request_press() that is still waiting. A press that press_once()
  /// also asked for stays.
  void cancel_press(PanelButton button);
  bool press_waiting(PanelButton button) const;
  /// Light or Jets presses made since boot.
  uint32_t press_count(PanelButton button) const;

  /// Fire a net-zero two-press sequence (down then up) to force the display to flash
  /// the current setpoint. Rejected if busy or not configured. Does NOT modify
  /// known_setpoint_. Use for auto-refresh keepalive.
  /// A single Temp button only needs the first press: it reveals without changing.
  void refresh();
  /// Single Temp button: press it once to make the setpoint flash, if nothing at all
  /// speaks against it. Returns false, without logging, if this is not the moment.
  bool reveal_setpoint();
  /// A temperature change is waiting or running.
  bool changing_temperature() const;

  /// Drive the state machine. Call every loop() iteration.
  void loop();

  /// Feed the current display temperature from the decode pipeline.
  /// Informational only: at idle this is the WATER temperature, so it must never
  /// be used as the setpoint.
  void feed_display_temperature(float temp);

  /// Feed a CONFIRMED setpoint (captured via the panel's set-mode flash). Call it
  /// for EVERY confirmed flash, including repeats of the same value: otherwise a
  /// command for the setpoint the panel already has can never be verified.
  /// seen_ms is when the number itself first appeared, not when the blank after
  /// it confirmed it; a late blank would otherwise vouch for a pre-press value.
  /// PROBING and VERIFYING use this as their sole source of truth.
  void feed_confirmed_setpoint(float temp, uint32_t seen_ms);

  /// Tell the injector the display just went blank. At idle, well after our own
  /// last press, that means someone else is using the panel, so nothing we
  /// remember about the setpoint can be relied on.
  void note_blank();

  /// Tell the injector a readable frame arrived. Call before anything else that
  /// frame feeds.
  void note_display();

  /// Tell the injector the display shows Pr. A Temp press would end priming early,
  /// so commands wait until it is over. Light and Jets still work, also meanwhile.
  void note_priming();
  /// Tell the injector which fault the display shows, nullptr for none. On several of
  /// them any button restarts a spa that shut itself down, so nothing is pressed until
  /// it is gone. Commands are refused, not kept: a fault can last for days.
  void note_fault(const char *code);
  /// The same for a number that may be one of those shown before Pr.
  void note_startup_number();

  /// Tell the injector a set-mode number was replaced by another number with no
  /// blank between them, so it was never confirmed. After one of our sequences
  /// the panel shows only the verified setpoint and then the water temperature;
  /// anything else means someone changed the setpoint and left set mode early.
  void note_unconfirmed_number(float temp);

  /// Abort any in-progress sequence and return to IDLE.
  void abort();

  /// Feed the display-detected setpoint so PROBING phase can be skipped. Outside
  /// one of our own sequences it can only invalidate the cache, not establish it:
  /// any number between two blanks looks like a flash, even the water temperature.
  void set_known_setpoint(float sp);

  // --- Status queries ---
  InjectorPhase phase() const { return this->phase_; }
  InjectorResult last_result() const { return this->last_result_; }
  float target_temperature() const { return this->target_temp_; }
  bool is_busy() const { return this->phase_ != InjectorPhase::IDLE; }
  bool is_configured() const { 
    return this->single_temp_() || (this->temp_up_pin_ != nullptr && this->temp_down_pin_ != nullptr);
  }

  // --- Constants ---
  /// How long a target from HA must stay unchanged before anything is pressed.
  static constexpr uint32_t SETTLE_MS = 2000;
  static constexpr float TEMP_FLOOR = 80.0f;
  static constexpr float TEMP_CEILING = 104.0f;
  /// How long a verified setpoint may be trusted without looking at the panel.
  static constexpr uint32_t TRUST_MS = 12UL * 60UL * 60UL * 1000UL;
  /// Our own set-mode flashing lasts ~4.25 s after the last press; a blank later
  /// than this was not caused by us.
  static constexpr uint32_t OWN_FLASH_MS = 5000;

  /// The setpoint blinks at least once a second while it flashes, so this long
  /// without a blank or a Temp press means the flashing is over.
  static constexpr uint32_t PANEL_QUIET_MS = 3000;
  /// How long a Light or Jets press waits for someone at the panel, or for a
  /// display that cannot be read. Our own temperature change does not count
  /// unless it has already had to retry.
  static constexpr uint32_t AUX_WAIT_MS = 30000;
  /// Longer than this without a frame and a blank could have been missed.
  static constexpr uint32_t DISPLAY_GAP_MS = 500;
  /// Startup is over once Pr or its numbers have been gone this long.
  static constexpr uint32_t STARTUP_OVER_MS = 1000;
  /// How often to log that a command is being held: priming takes minutes, and
  /// someone may open the log half way through.
  static constexpr uint32_t HELD_LOG_MS = 30000;

  /// How long to wait for the panel to go quiet before giving up on an attempt.
  static constexpr uint32_t WAIT_TIMEOUT_MS = 20000;
  /// Single Temp button: Balboa's guide says the setpoint flashes for about 3 s.
  /// After a longer gap than this the next press might only wake the panel, and
  /// the ones after it would then go the wrong way.
  static constexpr uint32_t FLASH_SAFE_MS = 2500;
  /// Single Temp button: fresh starts allowed per command after moving the wrong
  /// way. Each wrong start costs 1F, so this also limits how far it can stray.
  static constexpr uint8_t MAX_RESTARTS = 3;

  // --- String helpers ---
  static const char *button_to_string(PanelButton button);
  static const char *phase_to_string(InjectorPhase phase);
  static const char *result_to_string(InjectorResult result);

 protected:
  // GPIO pins (nullptr = not configured = read-only mode)
  GPIOPin *temp_up_pin_{nullptr};
  GPIOPin *temp_down_pin_{nullptr};
  GPIOPin *temp_pin_{nullptr};
  GPIOPin *light_pin_{nullptr};
  GPIOPin *jets_pin_{nullptr};

  // Timing configuration (defaults)
  uint32_t press_duration_ms_{200};
  uint32_t inter_press_delay_ms_{300};
  uint32_t verify_timeout_ms_{10000};
  uint32_t cooldown_ms_{1000};

  // State machine
  InjectorPhase phase_{InjectorPhase::IDLE};
  InjectorResult last_result_{InjectorResult::NONE};

  // Sequence state
  float target_temp_{0.0f};
  float known_setpoint_{NAN};      // cached setpoint after successful sequences; NAN = unknown
  uint8_t presses_remaining_{0};
  uint8_t presses_total_{0};
  bool pin_active_{false};         // true = relay is currently closed (button pressed)
  bool adjusting_up_{true};        // direction for ADJUSTING phase
  PanelButton press_button_{PanelButton::TEMP_DOWN};  // button for TEST_PRESS and BUTTON_PRESS
  uint32_t phase_start_ms_{0};     // millis() when current phase began
  uint32_t last_action_ms_{0};     // millis() of last pin state change
  float last_display_temp_{NAN};   // last temperature fed from display stream
  float probed_setpoint_{NAN};     // setpoint captured during PROBING phase
  uint32_t probe_press_ms_{0};     // millis() of the PROBING or FINDING_DIRECTION press
  bool direction_known_{false};    // single Temp button: adjusting_up_ was seen on the panel
  uint8_t restarts_{0};            // single Temp button: fresh starts used by this command
  uint32_t last_press_ms_{0};      // millis() of our last Temp press, any phase
  uint32_t last_aux_press_ms_{0};  // millis() of our last Light or Jets press
  struct WaitingPress {
    PanelButton button;
    bool waiting{false};
    uint32_t since_ms{0};
    bool keep{false};  // asked for by press_once(): cancel_press() leaves it alone
    uint32_t count{0};
  };
  WaitingPress waiting_presses_[2]{{PanelButton::LIGHT}, {PanelButton::JETS}};
  float queued_target_{NAN};       // temperature that has not been started yet
  uint32_t queued_ms_{0};          // millis() when queued_target_ was last set
  uint32_t queued_wait_ms_{0};     // how long it must stay unchanged
  uint32_t last_frame_ms_{0};      // millis() of the last readable frame
  uint32_t quiet_since_ms_{0};     // start of unbroken frames with no blank
  const char *fault_{nullptr};     // fault code that stops all presses
  uint32_t priming_ms_{0};         // millis() when Pr was last on the display, 0 = never
  uint32_t startup_number_ms_{0};  // the same for a possible startup number
  bool held_{false};               // this command has been held for the startup
  bool resume_waiting_{false};     // set at the start of each press: go back to WAITING after it
  bool held_for_priming_{false};   // the reason that was last logged
  uint32_t held_logged_ms_{0};     // when that was last logged
  // The setpoint the injector itself last VERIFIED on the panel, and when it was
  // last confirmed. Only this may short-circuit a command. NAN = nothing trusted.
  float trusted_setpoint_{NAN};
  uint32_t trusted_ms_{0};
  // Confirmed setpoint (set-mode flash) used for closed-loop verification.
  float confirmed_setpoint_{NAN};
  uint32_t confirmed_setpoint_seen_ms_{0};

  // Diagnostics
  uint32_t sequence_count_{0};
  uint32_t success_count_{0};
  std::string last_error_;

  // Retry state
  uint8_t retry_count_{0};
  uint8_t max_retries_{3};          // D-02: 3 retries = 4 total attempts
  uint32_t retry_backoff_ms_{0};    // Current backoff delay

  // Press budget (D-06)
  uint8_t press_budget_{0};         // N+2 for current attempt
  uint8_t presses_consumed_{0};     // Presses fired in current ADJUSTING phase

  // Deferred setpoint publish (D-14)
  number::Number *setpoint_number_{nullptr};
  float last_confirmed_setpoint_{NAN};

  // Diagnostic sensors
  text_sensor::TextSensor *injection_state_sensor_{nullptr};
  text_sensor::TextSensor *last_command_result_sensor_{nullptr};
  text_sensor::TextSensor *injection_phase_sensor_{nullptr};
  sensor::Sensor *retry_count_sensor_{nullptr};

  // Internal methods
  void transition_to_(InjectorPhase new_phase);
  void start_adjusting_(float from_setpoint);
  bool panel_verified_at_(float target) const;
  void forget_setpoint_();
  bool single_temp_() const { return this->temp_pin_ != nullptr; }
  GPIOPin *temp_pin_for_(bool up) const;
  void start_attempt_();
  void log_held_(uint32_t now);
  void restart_(const std::string &reason);
  bool flash_may_be_over_() const;
  void loop_waiting_();
  void loop_probing_();
  void loop_finding_direction_();
  void loop_adjusting_();
  void loop_verifying_();
  void loop_retrying_();
  void loop_cooldown_();
  void loop_waiting_presses_();
  void loop_button_press_();
  void loop_refreshing_();
  GPIOPin *pin_for_(PanelButton button) const;
  WaitingPress *waiting_press_(PanelButton button);
  const WaitingPress *waiting_press_(PanelButton button) const;
  bool panel_quiet_() const;
  bool priming_() const;
  bool refused_for_fault_(const char *what);
  bool starting_up_() const;
  bool holding_() const;
  void press_done_(InjectorPhase next);
  void press_pin_(GPIOPin *pin);
  void release_pin_(GPIOPin *pin);
  void release_all_pins_();
  void publish_state_();
  void finish_sequence_(InjectorResult result, const std::string &error = "");
  void attempt_failed_(bool budget_exceeded);
  uint32_t calculate_backoff_ms_(uint8_t retry_num);
};

}  // namespace tublemetry_display
}  // namespace esphome
