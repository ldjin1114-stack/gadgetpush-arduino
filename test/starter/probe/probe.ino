// Flash reads and small writes only, no Wi-Fi: does the simulated ESP32 stand them?
#include <Preferences.h>
#include <esp_flash.h>
void setup() {
  Serial.begin(115200);
  Serial.println("probe start");
  for (int i = 0; i < 400; i++) {
    uint8_t mark[16];
    esp_flash_read(nullptr, mark, 0x8F00, sizeof mark);
    delay(2);
  }
  Serial.println("probe reads done");
  for (int i = 0; i < 400; i++) {
    Preferences store;
    store.begin("probe");
    store.putUInt("n", i);
    store.end();
    delay(2);
  }
  Serial.println("probe writes done");
}
void loop() { delay(1000); }
