#pragma once
enum esp_reset_reason_t { ESP_RST_UNKNOWN, ESP_RST_POWERON, ESP_RST_EXT, ESP_RST_SW };
extern esp_reset_reason_t g_reset_reason;
inline esp_reset_reason_t esp_reset_reason() { return g_reset_reason; }
