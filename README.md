# GadgetPush for Arduino

[![Check](https://github.com/ldjin1114-stack/gadgetpush-arduino/actions/workflows/check.yml/badge.svg)](https://github.com/ldjin1114-stack/gadgetpush-arduino/actions/workflows/check.yml)

Update your ESP32 boards over Wi-Fi, wherever they are.

You upload one `.bin` file on [gadgetpush.app](https://gadgetpush.app/?utm_source=github&utm_medium=readme&utm_campaign=arduino-library). Every board fetches it by itself, also at a friend's house or behind a router you cannot touch. No port forwarding, no server to run. When a new firmware does not work, the board goes back to the one before.

```cpp
#include <WiFi.h>
#include <GadgetPush.h>

GadgetPush gadgetpush("https://gadgetpush.app/u/YOUR_DEVICE_KEY", "1.0.0");

void setup() {
  WiFi.begin("your Wi-Fi", "its password");
}

void loop() {
  gadgetpush.loop();
  // your own code
}
```

On the project page you see which board runs what, and you decide how many boards get a new version first:

![A project page: five boards, one of them already on version 1.4.0, the other four still waiting on 1.3.2](extras/project-page.png)

## Start

1. Install the library: search for **GadgetPush** in the Library Manager of the Arduino IDE. With PlatformIO, add `lib_deps = https://github.com/ldjin1114-stack/gadgetpush-arduino.git` to `platformio.ini`.
2. [Create a free account](https://gadgetpush.app/signup?utm_source=github&utm_medium=readme&utm_campaign=arduino-library) (5 boards, no credit card), add a project and copy its update address.
3. Open *File > Examples > GadgetPush > Basic*, put in the address and your Wi-Fi, and flash it once over USB. In the Arduino IDE pick a partition scheme "with OTA".
4. Change something, change `"1.0.0"` to `"1.0.1"`, and use *Sketch > Export Compiled Binary*. Upload the `.bin` on your project page under the same version, `1.0.1`.
5. The board installs it at its next check. The project page shows which board runs which version.

Keep the update address out of public code: whoever has it can download your firmware.

## What the library does for you

- **It checks the server.** The connection is verified with the root certificates that come with the Arduino core, so a board only takes firmware from the real server.
- **It undoes a bad update.** A new firmware runs on trial until it has reached the server once. If it crashes first, or has no contact for 10 minutes, the board starts the old firmware again. The project page then shows `rolled_back`, the board is not sent that release again, and a release that fails on two boards stops by itself.
- **It keeps the way back open.** A new download would overwrite the last firmware known to work, so a firmware on trial is confirmed before the next one is written.

## Settings

All of them are optional. Call them in `setup()`.

| Call | What it does |
| --- | --- |
| `every(60)` | Minutes between two checks. 60 when you do not set it. |
| `giveUpAfter(10)` | Minutes a new firmware may stay without contact before the board goes back. 0 turns this off. A crash still leads back. |
| `beforeInstall([]() { ... })` | Runs before a new firmware is written, for example to switch motors off. |
| `printTo(Serial)` | Writes what happens in plain words. |

| Call | What you get |
| --- | --- |
| `check()` | Asks right now: `GadgetPush::UP_TO_DATE`, `NO_WIFI` or `FAILED`. When there is an update the board installs it and restarts, so the call does not come back. |
| `onTrial()` | `true` until a new firmware has reached the server once. |
| `keep()` | Ends the trial yourself. |
| `lastError()` | Why the last check failed. |

A check opens a secure connection, and your `loop()` waits until the answer is there: about 3 seconds on an ESP32-C6. An update of 1.2 MB takes about half a minute and ends with a restart.

## Boards that sleep

Call `check()` on some wake-ups instead of `loop()`. See the example **DeepSleep**. Waking from deep sleep does not end a trial. After 10 checks in a row without contact the board goes back.

## An address of your own

Your boards do not have to ask gadgetpush.app itself. Give them an address on your own domain and let your web server send them on, in nginx for example:

```nginx
location = /lamp-x7k2 { return 302 https://gadgetpush.app/u/YOUR_DEVICE_KEY$is_args$args; }
```

If you want to leave one day, change that line. The boards notice nothing. This needs version 0.1.1, and a certificate on your address that is signed by one of the usual authorities. More about what to settle before boards leave your desk: [ESP32 production checklist](https://gadgetpush.app/guides/esp32-production-checklist).

## Good to know

- The library sets `verifyRollbackLater()`. If your sketch has a function with that name, remove it.
- Without GadgetPush the rollback works too, with a few lines of your own: [ESP32 OTA rollback in Arduino](https://gadgetpush.app/guides/esp32-ota-rollback-arduino).
- At each check the board sends what the update library of the Arduino core always sends: its MAC address, the version and checksum of the running firmware, the size of its flash and the version of the core. That is how the server tells boards apart.
- For the ESP32 chips with Wi-Fi. Tried on a real XIAO ESP32C6 with Arduino core 3.3.12: an update, a firmware that crashes at the start, one that never gets a connection, `beforeInstall`, and an update and a return in deep sleep.
- GitHub builds the examples for the ESP32, S3, C3 and C6 with core 3.3.12 and 4.0.0 at every change and once a month. They also build with core 2.0.17 (S3, C3). For an ESP8266 use the few lines in the [quickstart](https://gadgetpush.app/docs).

## Help

[Quickstart](https://gadgetpush.app/docs) · [When a board does not update](https://gadgetpush.app/docs/troubleshooting) · support@gadgetpush.app

MIT license.
