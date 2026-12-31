# GadgetPush for Arduino

[![Check](https://github.com/ldjin1114-stack/gadgetpush-arduino/actions/workflows/check.yml/badge.svg)](https://github.com/ldjin1114-stack/gadgetpush-arduino/actions/workflows/check.yml)

Update your ESP32 boards over Wi-Fi, wherever they are.

You upload one `.bin` file on [gadgetpush.app](https://gadgetpush.app/?utm_source=github&utm_medium=readme&utm_campaign=arduino-library). Every board fetches it by itself, also at a friend's house or behind a router you cannot touch. No port forwarding, no server to run. When a new firmware does not work, the board goes back to the one before.

The Wi-Fi comes from a phone. There is no Wi-Fi name and no password in your code, so one file fits every board and every place.

```cpp
#include <GadgetPush.h>

GadgetPush gadgetpush("https://gadgetpush.app/u/YOUR_DEVICE_KEY", "1.0.0");

void setup() {
  Serial.begin(115200);
  gadgetpush.printTo(Serial);
  gadgetpush.wifiFromPhone("Plant monitor");
}

void loop() {
  gadgetpush.loop();
  // your own code
}
```

![The page on the phone: a list of Wi-Fi networks with a field for the password, and then the word Connected](extras/wifi-page.png)

On the project page you see which board runs what, and you decide how many boards get a new version first:

![A project page: five boards, one of them already on version 1.4.0, the other four still waiting on 1.3.2](extras/project-page.png)

When a board goes offline, a message comes to your phone or computer, on the free plan too. It is sent when the board has missed two checks in a row: with `gadgetpush.every(10)` that is within half an hour. Give the board a name, and the message says `Cafe sign` in place of a MAC address.

## See it on your own board first

Plug an ESP32, ESP32-S3, C3 or C6 into your computer and open **[gadgetpush.app/try](https://gadgetpush.app/try?utm_source=github&utm_medium=readme&utm_campaign=arduino-library)** in Chrome or Edge. The page puts a small starter on the board over USB, joins your Wi-Fi and then sends a new version without the cable. About two minutes, no account, nothing to install. It replaces the firmware that is on the board. If you like it, a free account keeps the board: the same page puts it into your project and takes your own firmware next.

The starter is [one sketch](https://gadgetpush.app/static/starter/starter.ino) with this library. So far it was tried on a real ESP32-C6 and a real ESP32-S3; if it stops on yours, [tell us](https://github.com/ldjin1114-stack/gadgetpush-arduino/issues) which board it is.

## Start

Do you use a coding tool such as Claude Code, Cursor or Codex? Paste this line into it, in the folder of your project:

```text
Follow https://gadgetpush.app/setup.md to add over-the-air updates to this project.
```

It does the steps below. You approve the sign-in and plug the board in once. Before it writes code for your board, it asks which board you have and what is connected to which pin. A photo of the wiring helps, if your tool can read pictures. The answer stays in your GadgetPush project, so you give it once. Not sure which GPIO is D3 or SDA on your board? [Look it up](https://gadgetpush.app/guides/esp32-board-pins?utm_source=github&utm_medium=readme&utm_campaign=arduino-library), no account needed.

By hand:

1. Install the library: search for **GadgetPush** in the Library Manager of the Arduino IDE. With PlatformIO, add `lib_deps = https://github.com/ldjin1114-stack/gadgetpush-arduino.git` to `platformio.ini`.
2. [Create a free account](https://gadgetpush.app/signup?utm_source=github&utm_medium=readme&utm_campaign=arduino-library) (5 boards, no credit card), add a project and copy its update address.
3. Open *File > Examples > GadgetPush > WifiFromPhone*, put in the address, and flash it once over USB. Leave *Tools > Partition Scheme* on the default, or pick one "with OTA".
4. Open the Serial Monitor at 115200. It shows the name and the password of the Wi-Fi that the board has opened. Join it with your phone, pick your own Wi-Fi on the page and type its password.
5. Change something, change `"1.0.0"` to `"1.0.1"`, and use *Sketch > Export Compiled Binary*. Upload the `.bin` on your project page under the same version, `1.0.1`.
6. The board installs it at its next check. The project page shows which board runs which version.

Would you rather keep the Wi-Fi in your code? Use `WiFi.begin()` as always and leave `wifiFromPhone()` out. The example **Basic** does that.

Keep the update address out of public code: whoever has it can download your firmware.

## Wi-Fi from a phone

1. A board that knows no Wi-Fi opens one of its own, for example `Plant monitor-1A2B`.
2. Someone joins it with a phone and picks a Wi-Fi on the page. If the page does not open by itself, it is at `http://4.3.2.1`. It speaks English, Korean, Japanese and Chinese, after the language of the phone.
3. The board tries the password right away and says so when it is wrong. Once it is connected, its own Wi-Fi closes.

What happens later:

- **The board moves.** It remembers five places and joins the strongest one it knows. Where it knows none, it opens its own Wi-Fi again 30 seconds after the start.
- **The router is gone.** After 3 minutes without it the board opens its own Wi-Fi, and keeps looking for the router once a minute. When the router is back, the board joins it and closes its own Wi-Fi.
- **You want to change it now.** Give a pin that is LOW when pressed: `wifiFromPhone("Plant monitor", 9)`. Held for 5 seconds, that button opens the page at any time.
- **Boards that are already out there.** A board that used `WiFi.begin()` before keeps the Wi-Fi it knows. You can move to this with an update.

The password of the board's own Wi-Fi: every board makes up one at its first start and writes it to `printTo()`, so call `printTo()` first. For a product, set your own and print it on the label: `wifiFromPhone("Plant monitor", -1, "sunny-day-42")`. The page has no https. What is typed there travels inside the board's own Wi-Fi, which is why that one always has a password.

It does not work with 5 GHz on chips that only have 2.4 GHz, with a Wi-Fi that wants a company login, or with one that shows a login page first, as in hotels.

**When the sketch gets too big.** The page and its code add about 68 KB, only to sketches that use them. If the Arduino IDE says that the sketch does not fit, pick *Tools > Partition Scheme > Minimal SPIFFS (1.9MB APP with OTA/128KB SPIFFS)*. If your board does not offer that one, as the XIAO ESP32C6, copy [partitions.csv](extras/partitions.csv) into the folder of your sketch and pick *No OTA (2MB APP/2MB SPIFFS)*: the IDE takes the table from the file, which has OTA, and only the size limit from the menu. In PlatformIO it is `board_build.partitions = min_spiffs.csv`. A new table has to go in over USB once.

## What the library does for you

- **It checks the server.** The connection is verified with the root certificates that come with the Arduino core, so a board only takes firmware from the real server.
- **It undoes a bad update.** A new firmware runs on trial until it has reached the server once. If it crashes first, or has no contact for 10 minutes, the board starts the old firmware again. The project page then shows `rolled_back`, the board is not sent that release again, and a release that fails on two boards stops by itself.
- **It keeps the way back open.** A new download would overwrite the last firmware known to work, so a firmware on trial is confirmed before the next one is written.
- **It tells you how the board is doing.** With each check go the time since the start, why the board started, the free memory and the Wi-Fi signal. The project page shows whether the last restart was a crash, a watchdog or a weak power supply, and can send you a message when a board keeps restarting. See [Board health](https://gadgetpush.app/docs#board-health). Was it a crash? Paste the `Guru Meditation Error` into the [crash decoder](https://gadgetpush.app/guides/esp32-crash-decoder?utm_source=github&utm_medium=readme&utm_campaign=arduino-library): it says what went wrong and, with the `.elf` of your build, in which line. No account, and nothing leaves your browser.

## Settings

All of them are optional. Call them in `setup()`.

| Call | What it does |
| --- | --- |
| `wifiFromPhone("name")` | Wi-Fi from a phone, see above. Call it after `printTo()`. |
| `every(60)` | Minutes between two checks. 60 when you do not set it. Take 10 to hear within half an hour that a board is offline. |
| `giveUpAfter(10)` | Minutes a new firmware may stay without contact before the board goes back. 0 turns this off. A crash still leads back. |
| `beforeInstall([]() { ... })` | Runs before a new firmware is written, for example to switch motors off. |
| `installFailed([]() { ... })` | Runs when that did not work and the board goes on with the firmware it has, for example to switch them on again. |
| `printTo(Serial)` | Writes what happens in plain words. |
| `sendHealth(false)` | Does not send how the board is doing. |

| Call | What you get |
| --- | --- |
| `check()` | Asks right now: `GadgetPush::UP_TO_DATE`, `NO_WIFI` or `FAILED`. When there is an update the board installs it and restarts, so the call does not come back. |
| `onTrial()` | `true` until a new firmware has reached the server once. |
| `keep()` | Ends the trial yourself. |
| `lastError()` | Why the last check failed. |
| `wifiSetupOpen()` | `true` while the board's own Wi-Fi is open, for example to blink an LED. |
| `forgetWifi()` | Forgets every saved Wi-Fi, for a board that changes hands. |

A check opens a secure connection, and your `loop()` waits until the answer is there: about 3 seconds on an ESP32-C6. An update of 1.3 MB takes half a minute to a minute and ends with a restart. The library turns Wi-Fi sleep off for that time, which made it three times as fast in our office. With Bluetooth on it leaves the sleep alone. When the server goes quiet in the middle of a download, the board gives up after a minute at most and tries again at its next check.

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
- At each check the board sends what the update library of the Arduino core always sends: its MAC address, the version and checksum of the running firmware, the size of its flash and the version of the core. That is how the server tells boards apart. The library adds how the board is doing.
- For the ESP32 chips with Wi-Fi. Tried on a real XIAO ESP32C6 with Arduino core 3.3.12: an update, a firmware that crashes at the start, one that never gets a connection, `beforeInstall`, a server that goes quiet in the middle of a download, an update and a return in deep sleep, and for `wifiFromPhone` a right and a wrong password, a name that does not exist, restarts, a router that goes away and comes back, and a board that used `WiFi.begin()` before.
- GitHub builds the examples at every change and once a month: for the ESP32, S3, C3 and C6 with core 3.3.12 and 4.0.0, and for the ESP32, S3 and C3 with core 2.0.17. For an ESP8266 use the few lines in the [quickstart](https://gadgetpush.app/docs).

## Help

The board restarts again and again? Paste what the serial monitor prints, for example `rst:0x10 (RTCWDT_RTC_RESET),boot:0x13`, into the [boot log page](https://gadgetpush.app/guides/esp32-boot-log?utm_source=github&utm_medium=readme&utm_campaign=arduino-library). It says what happened and what to look at. The text stays in your browser.

[Quickstart](https://gadgetpush.app/docs) · [When a board does not update](https://gadgetpush.app/docs/troubleshooting) · support@gadgetpush.app

The same for [ESP-IDF](https://components.espressif.com/components/ldjin1114-stack/gadgetpush) and [MicroPython](https://github.com/ldjin1114-stack/gadgetpush-micropython).

MIT license.
