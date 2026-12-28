#pragma once
namespace esphome {
namespace switch_ {
struct Switch {
  bool state{};
  int publishes{0};
  void publish_state(bool v) {
    if (publishes > 0 && v == state) return;  // ESPHome drops repeats too
    state = v;
    publishes++;
  }
  void control(bool v) { write_state(v); }

 protected:
  virtual ~Switch() = default;
  virtual void write_state(bool) = 0;
};
}  // namespace switch_
}  // namespace esphome
