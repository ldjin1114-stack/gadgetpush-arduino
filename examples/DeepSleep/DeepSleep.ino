// A battery board that wakes up once an hour and asks for new firmware once a day.
// A new firmware is on trial at first. During that time the board asks at every wake-up, so the trial is short.

#include <WiFi.h>
#include <GadgetPush.h>

GadgetPush gadgetpush("https://gadgetpush.app/u/YOUR_DEVICE_KEY", "1.0.0");

RTC_DATA_ATTR int wakeUps = 0;   // survives deep sleep

bool joinWifi() {
  WiFi.setSleep(false);
  WiFi.begin("your Wi-Fi", "its password");
  for (int i = 0; i < 100 && WiFi.status() != WL_CONNECTED; i++) delay(100);   // 10 seconds at most
  return WiFi.status() == WL_CONNECTED;
}

void setup() {
  Serial.begin(115200);
  gadgetpush.printTo(Serial);

  // read your sensor here

  if (wakeUps++ % 24 == 0 || gadgetpush.onTrial()) {
    joinWifi();
    gadgetpush.check();          // also when there is no Wi-Fi: during a trial the misses are counted
  }

  esp_sleep_enable_timer_wakeup(60ULL * 60 * 1000000);   // one hour
  esp_deep_sleep_start();
}

void loop() {}
