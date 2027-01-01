#pragma once
// One stored value is enough here. It survives a simulated reboot, like flash.
#include <cstdint>
namespace esphome {
struct StoredFloat {
  bool valid{false};
  float value{0};
  int writes{0};
};
extern StoredFloat g_flash;
struct ESPPreferenceObject {
  bool load(float *out) {
    if (g_flash.valid) *out = g_flash.value;
    return g_flash.valid;
  }
  bool save(const float *in) {
    g_flash.valid = true;
    g_flash.value = *in;
    g_flash.writes++;
    return true;
  }
};
struct ESPPreferences {
  template<typename T> ESPPreferenceObject make_preference(uint32_t) { return {}; }
  bool sync() { return true; }
};
extern ESPPreferences *global_preferences;
inline uint32_t fnv1_hash(const char *) { return 1; }
}  // namespace esphome
