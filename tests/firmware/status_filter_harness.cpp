// Host-side harness for esphome/components/tublemetry_display/status_filter.h.
//
// Compiled and driven by tests/test_status_filter.py. argv[1] is "heater" or
// "bit". Reads "<ms> <0|1>" per line and prints the state after each one:
// "?" while unknown, then 0 or 1, with "*" added when it changed.

#include <cstdint>
#include <cstdio>
#include <iostream>
#include <string>

#include "status_filter.h"

using namespace esphome::tublemetry_display;

int main(int argc, char **argv) {
  const bool heater = argc > 1 && std::string(argv[1]) == "heater";
  HeaterBit h;
  StableBit b;
  uint32_t ms;
  int on;
  while (std::cin >> ms >> on) {
    const bool changed = heater ? h.feed(on != 0, ms) : b.feed(on != 0);
    const bool known = heater ? h.known() : b.known();
    const bool state = heater ? h.on() : b.on();
    std::printf("%s%s\n", known ? (state ? "1" : "0") : "?", changed ? "*" : "");
  }
  return 0;
}
