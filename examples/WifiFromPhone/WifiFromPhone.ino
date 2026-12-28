// Wi-Fi from a phone and updates over Wi-Fi, together in a few lines.
// There is no Wi-Fi name and no password in this sketch, so the same build fits every board and every place.
//
// 1. Get your update address at https://gadgetpush.app: sign up, add a project, copy the address.
// 2. Flash this once over USB and open the Serial Monitor at 115200.
// 3. The board opens a Wi-Fi of its own. Join it with your phone, pick your Wi-Fi on the page and type its password.
//
// If the IDE says that the sketch does not fit: Tools > Partition Scheme > Minimal SPIFFS (1.9MB APP with OTA).

#include <GadgetPush.h>

// Change the version in every build, and publish the build under exactly the same text.
GadgetPush gadgetpush("https://gadgetpush.app/u/YOUR_DEVICE_KEY", "1.0.0");

void setup() {
  Serial.begin(115200);
  gadgetpush.printTo(Serial);                 // shows the password of the board's own Wi-Fi
  gadgetpush.every(5);                        // minutes. Good on your desk, use 60 or more in real use
  gadgetpush.wifiFromPhone("Plant monitor");  // the name people see on their phone
}

void loop() {
  gadgetpush.loop();

  // your own code. Do not use long delays while gadgetpush.wifiSetupOpen() is true: the phone would have to wait
}
