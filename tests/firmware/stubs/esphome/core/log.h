#pragma once
// Logging is discarded, but the arguments are still type-checked and "used".
// Set stub_show_info to print the INFO lines on stderr.
#include <cstdarg>
#include <cstdio>
inline bool stub_show_info = false;
inline bool stub_show_warnings = false;  // prints INFO and WARNING
inline void stub_info(const char *, const char *format, ...) {
  if (!stub_show_info && !stub_show_warnings) return;
  va_list args;
  va_start(args, format);
  vfprintf(stderr, format, args);
  va_end(args);
  fputc('\n', stderr);
}
inline void stub_log(const char *, const char *, ...) {}
#define ESP_LOGE(tag, ...) stub_log(tag, __VA_ARGS__)
#define ESP_LOGW(tag, ...) (stub_show_warnings ? stub_info(tag, __VA_ARGS__) : stub_log(tag, __VA_ARGS__))
#define ESP_LOGI(tag, ...) stub_info(tag, __VA_ARGS__)
#define ESP_LOGD(tag, ...) stub_log(tag, __VA_ARGS__)
