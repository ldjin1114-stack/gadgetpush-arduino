// Switches a relay off before new firmware is written, and lets a button ask for an update.
// Writing takes some seconds and ends with a restart, so nothing should be running meanwhile.
// When it does not work, for example because the Wi-Fi went away, the relay is as it was before.

#include <WiFi.h>
#include <GadgetPush.h>

const int RELAY = 5;
const int BUTTON = 0;   // the BOOT button on many boards
bool relayWasOn = false;

GadgetPush gadgetpush("https://gadgetpush.app/u/YOUR_DEVICE_KEY", "1.0.0");

void setup() {
  Serial.begin(115200);
  pinMode(RELAY, OUTPUT);
  pinMode(BUTTON, INPUT_PULLUP);

  gadgetpush.printTo(Serial);
  gadgetpush.every(12 * 60);    // twice a day
  gadgetpush.beforeInstall([]() {
    relayWasOn = digitalRead(RELAY);
    digitalWrite(RELAY, LOW);
  });
  gadgetpush.installFailed([]() { digitalWrite(RELAY, relayWasOn); });

  WiFi.setSleep(false);
  WiFi.begin("your Wi-Fi", "its password");
}

void loop() {
  gadgetpush.loop();

  if (digitalRead(BUTTON) == LOW) {
    gadgetpush.check();         // asks right now
    delay(500);
  }
}
