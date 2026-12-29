/*
  GadgetPush: firmware updates over Wi-Fi for ESP32 boards.

  The board asks one address whether there is newer firmware for it. When there is, it installs it and restarts.
  A new firmware runs on trial until it has reached the server once. When it cannot, the board goes back to the
  firmware it had before.

  Get an update address at https://gadgetpush.app (free for 5 boards).

  MIT license, see the file LICENSE.
*/
#pragma once

#ifndef ESP32
#error "This library is for ESP32 boards. For an ESP8266, use the few lines on https://gadgetpush.app/docs"
#endif

#include <Arduino.h>
#include <functional>

#define GADGETPUSH_LIBRARY_VERSION "0.2.1"

class GadgetPush {
 public:
  enum Result {
    UP_TO_DATE,  // the server was reached and has nothing new for this board
    NO_WIFI,     // not connected, so nobody was asked
    FAILED       // see lastError()
  };             // an update that worked restarts the board, so there is no result for it

  // url: the update address of your project, https://gadgetpush.app/u/gp_...
  // version: the version of this build. Publish the build under exactly the same text.
  GadgetPush(const char *url, const char *version) : _url(url), _version(version) {}

  // Call this in loop(). It checks as soon as the board is online, and then once an hour.
  void loop();

  // Checks right now. For boards that sleep, or for a button.
  Result check();

  // Wi-Fi from a phone, instead of WiFi.begin(). Call it once in setup(). Your code then holds no Wi-Fi name and no
  // password, and one build fits every board, wherever it goes. A board that knows no Wi-Fi in reach opens one of its
  // own, "<name>-1A2B". A phone that joins it gets a page where people pick their Wi-Fi. The board remembers five.
  // button: a pin that is LOW when pressed. Held for 5 seconds it opens the set-up at any time. -1: no button.
  // password: of the board's own Wi-Fi, 8 characters or more. Without it every board makes up its own once and
  // writes it to printTo().
  void wifiFromPhone(const char *name, int button = -1, const char *password = nullptr);
  bool wifiSetupOpen() const;                         // true while the board's own Wi-Fi is open, for example to blink a LED
  void forgetWifi();                                  // forgets every saved Wi-Fi, for a board that changes hands

  // Settings. All of them are optional, set them in setup().
  void every(uint32_t minutes);                       // time between two checks, 60 when you do not set it
  void giveUpAfter(uint32_t minutes);                 // how long a new firmware may stay without contact to the
                                                      // server before the board goes back, 10 when not set, 0 = for ever
  void beforeInstall(std::function<void()> callback); // runs before a new firmware is written: switch motors off here
  void installFailed(std::function<void()> callback); // runs when that did not work and the board goes on with the
                                                      // firmware it has: switch them on again here
  void printTo(Print &out) { _out = &out; }           // writes what happens in plain words, for example to Serial
  void sendHealth(bool on) { _health = on; }          // tells the project page at every check how long the board runs, why it
                                                      // started, how much memory is free and how strong Wi-Fi is. On by default

  bool onTrial();                                     // true until a new firmware has reached the server once
  void keep();                                        // ends the trial yourself: this firmware stays
  const String &lastError() const { return _error; }  // why the last check failed
  const char *version() const { return _version; }

 private:
  void begin();
  void goBack();
  Result done(Result result, const String &text);
  String failedFirmware();
  String address();

  const char *_url;
  const char *_version;
  uint32_t _everyMs = 60UL * 60 * 1000;
  uint32_t _giveUpMs = 10UL * 60 * 1000;
  uint32_t _lastCheck = 0;
  bool _checked = false;
  bool _begun = false;
  bool _onTrial = false;
  bool _health = true;
  Print *_out = nullptr;
  bool (*_wifi)() = nullptr;   // the work of wifiFromPhone(). True while the set-up Wi-Fi is open
  String _bad;
  String _error;
  std::function<void()> _beforeInstall;
  std::function<void()> _installFailed;
};
