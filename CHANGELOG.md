# Changes

## 0.2.1

- New: `installFailed()`. It runs when a new firmware could not be installed and the board goes on with the one it has, for example to switch on again what `beforeInstall()` switched off.
- Fixed, for Arduino core 2: when the server went quiet in the middle of a download but kept the connection open, `loop()` stood still for up to 40 minutes. Now the board gives up after a minute and tries again at its next check. With core 3 and 4 it was half a minute already.

## 0.2.0

- Wi-Fi from a phone: `wifiFromPhone("Plant monitor")` in place of `WiFi.begin()`. The board opens a Wi-Fi of its own with a page where people pick theirs, so the code holds no Wi-Fi name and no password. It remembers five places. A board that used `WiFi.begin()` before keeps the Wi-Fi it knows. New example: WifiFromPhone.
- Updates come in faster: Wi-Fi sleep is off while the board fetches one, unless Bluetooth is on. On a XIAO ESP32C6 in a busy office, 1.3 MB took 34 to 59 seconds in place of 129 to 154.
- The project page can show how a board is doing. With every check the library sends the time since the start, why the board started (power, crash, watchdog, low supply voltage), the free memory and the Wi-Fi signal. `sendHealth(false)` turns that off.

## 0.1.1

The update address can be one of your own that forwards to gadgetpush.app: the library follows the answers 301, 302, 303 and 307.

## 0.1.0

First version: check on a timer or on request, verified connection, trial and rollback, report of a firmware that failed, deep sleep.
