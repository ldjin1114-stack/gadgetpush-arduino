// Updates over Wi-Fi in a few lines.
// Get your update address at https://gadgetpush.app: sign up, add a project, copy the address.

#include <WiFi.h>
#include <GadgetPush.h>

// Change the version in every build, and publish the build under exactly the same text.
GadgetPush gadgetpush("https://gadgetpush.app/u/YOUR_DEVICE_KEY", "1.0.0");

void setup() {
  Serial.begin(115200);
  gadgetpush.printTo(Serial);   // writes what happens. Leave it out when you do not need it
  gadgetpush.every(5);          // minutes. Good on your desk, use 60 or more in real use

  WiFi.setSleep(false);         // joins the Wi-Fi faster. Leave it out if your sketch uses Bluetooth
  WiFi.begin("your Wi-Fi", "its password");
}

void loop() {
  gadgetpush.loop();

  // your own code
}
