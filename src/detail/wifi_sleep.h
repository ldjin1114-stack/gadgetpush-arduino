// With Wi-Fi sleep on, which is the default, joining a network can take a minute and an update takes twice as long.
// So the library turns it off while it does one of the two. Wi-Fi may only go without sleep while Bluetooth is off.
#pragma once

#include <WiFi.h>

#if CONFIG_BT_ENABLED && __has_include(<esp_bt.h>)
#include <esp_bt.h>
static inline bool gadgetPushMayStayAwake() { return esp_bt_controller_get_status() == ESP_BT_CONTROLLER_STATUS_IDLE; }
#else
static inline bool gadgetPushMayStayAwake() { return true; }
#endif
