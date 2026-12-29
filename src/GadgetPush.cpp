#include "GadgetPush.h"
#include "detail/wifi_sleep.h"

#include <HTTPUpdate.h>
#include <WiFi.h>
#include <WiFiClientSecure.h>
#include <esp_ota_ops.h>
#include <esp_partition.h>
#include <esp_timer.h>

// The Arduino core calls every new firmware good before setup() runs. With this function it leaves that to us.
extern "C" bool verifyRollbackLater() { return true; }

// The root certificates that come with the Arduino core. They are in core 2, 3 and 4, only the call differs.
extern const uint8_t gadgetpushRoots[] asm("_binary_x509_crt_bundle_start");
extern const uint8_t gadgetpushRootsEnd[] asm("_binary_x509_crt_bundle_end");

template <class Client>
static auto trustRoots(Client &client, int) -> decltype(client.setCACertBundle(gadgetpushRoots, size_t(1)), void()) {
  client.setCACertBundle(gadgetpushRoots, gadgetpushRootsEnd - gadgetpushRoots);
}
template <class Client>
static auto trustRoots(Client &client, long) -> decltype(client.setCACertBundle(gadgetpushRoots), void()) {
  client.setCACertBundle(gadgetpushRoots);
}

// The updater of the core asks 300 times for more, 100 ms apart, before it gives up a download that has gone quiet.
// In core 2 each of these also waits as long as the client does, 8 seconds: 40 minutes in which loop() stands still.
// With 100 ms here it is one minute. Core 3 and 4 do not wait at this point, so for them nothing changes.
class DownloadClient : public WiFiClientSecure {
 public:
  size_t readBytes(char *buffer, size_t length) override {
    Stream::setTimeout(100);
    return WiFiClientSecure::readBytes(buffer, length);
  }
  size_t readBytes(uint8_t *buffer, size_t length) override { return readBytes(reinterpret_cast<char *>(buffer), length); }
};

static const uint32_t TRIAL_CHECK_MS = 30UL * 1000;   // a firmware on trial asks more often, so the trial is short
static const uint8_t TRIAL_WAKE_UPS = 10;             // for boards that sleep: checks without an answer before going back
RTC_DATA_ATTR static uint8_t missedOnTrial = 0;       // survives deep sleep, starts at 0 after any other restart

void GadgetPush::begin() {
  if (_begun) return;
  _begun = true;
  esp_ota_img_states_t state;
  _onTrial = esp_ota_get_state_partition(esp_ota_get_running_partition(), &state) == ESP_OK
             && state == ESP_OTA_IMG_PENDING_VERIFY;
  _bad = failedFirmware();
  if (_out) _out->printf("GadgetPush: version %s%s\n", _version, _onTrial ? ", on trial" : "");
}

void GadgetPush::loop() {
  begin();
  if (_onTrial && _giveUpMs && millis() > _giveUpMs) goBack();
  if (_wifi && _wifi()) return;   // someone may be setting up Wi-Fi: a check now would hold up their phone
  if (WiFi.status() != WL_CONNECTED) return;
  uint32_t wait = _onTrial ? TRIAL_CHECK_MS : _everyMs;
  if (!_checked || millis() - _lastCheck >= wait) check();
}

GadgetPush::Result GadgetPush::check() {
  begin();
  _checked = true;
  _lastCheck = millis();
  if (WiFi.status() != WL_CONNECTED) return done(NO_WIFI, "not connected to Wi-Fi");

  DownloadClient client;
  trustRoots(client, 0);
  HTTPUpdate updater;   // our own, so that httpUpdate stays free for your sketch
  updater.setFollowRedirects(HTTPC_STRICT_FOLLOW_REDIRECTS);   // the address can be one of your own that forwards here
  const wifi_ps_type_t sleepBefore = WiFi.getSleep();
  bool installing = false;
  updater.onStart([this, &installing]() {
    installing = true;
    // The download goes into the other slot. During a trial that slot holds the last firmware known to work,
    // so this one is kept first: it has just reached the server.
    keep();
    if (_out) _out->println("GadgetPush: installing a new version");
    if (_beforeInstall) _beforeInstall();
    if (gadgetPushMayStayAwake()) WiFi.setSleep(false);
  });
  switch (updater.update(client, address(), _version)) {
    case HTTP_UPDATE_NO_UPDATES:
      keep();
      return done(UP_TO_DATE, "");
    case HTTP_UPDATE_OK:       // not reached: the board restarts inside update()
      return done(UP_TO_DATE, "");
    default:
      break;
  }
  if (WiFi.getSleep() != sleepBefore) WiFi.setSleep(sleepBefore);
  if (installing && _installFailed) _installFailed();
  if (updater.getLastError() == HTTP_UE_SERVER_FILE_NOT_FOUND) return done(FAILED, "the server does not know this update address");
  return done(FAILED, updater.getLastErrorString());
}

GadgetPush::Result GadgetPush::done(Result result, const String &text) {
  _error = text;
  if (_out) {
    if (result == UP_TO_DATE) _out->println("GadgetPush: checked in, nothing new");
    else _out->printf("GadgetPush: check failed: %s\n", text.c_str());
  }
  // A board that sleeps starts millis() again at every wake-up, so there the missed checks are counted.
  if (result != UP_TO_DATE && _onTrial && _giveUpMs && ++missedOnTrial >= TRIAL_WAKE_UPS
      && esp_reset_reason() == ESP_RST_DEEPSLEEP) goBack();
  return result;
}

bool GadgetPush::onTrial() {
  begin();
  return _onTrial;
}

void GadgetPush::keep() {
  begin();
  if (!_onTrial) return;
  esp_ota_mark_app_valid_cancel_rollback();
  _onTrial = false;
  missedOnTrial = 0;
  if (_out) _out->println("GadgetPush: this firmware reached the server, keeping it");
}

void GadgetPush::goBack() {
  if (_out) _out->println("GadgetPush: no contact to the server, going back to the firmware before");
  delay(100);
  missedOnTrial = 0;
  esp_ota_mark_app_invalid_rollback_and_reboot();
  // Only reached when there is no other firmware to go back to.
  _onTrial = false;
}

void GadgetPush::every(uint32_t minutes) {
  _everyMs = constrain(minutes, 1UL, 30UL * 24 * 60) * 60UL * 1000;
}

void GadgetPush::giveUpAfter(uint32_t minutes) {
  _giveUpMs = min<uint32_t>(minutes, 30UL * 24 * 60) * 60UL * 1000;
}

void GadgetPush::beforeInstall(std::function<void()> callback) {
  _beforeInstall = callback;
}

void GadgetPush::installFailed(std::function<void()> callback) {
  _installFailed = callback;
}

// The update address with everything the board has to say: a firmware that failed here, and how the board is doing.
String GadgetPush::address() {
  String url = _url;
  auto add = [&url](const char *name, const String &value) {
    url += url.indexOf('?') < 0 ? "?" : "&";
    url += name;
    url += "=" + value;
  };
  if (_bad.length()) add("bad", _bad);
  if (_health) {
    add("up", String(uint32_t(esp_timer_get_time() / 1000000)));   // not millis(), which starts again at 0 after 49 days
    add("reset", String(int(esp_reset_reason())));
    add("heap", String(ESP.getFreeHeap()));
    add("low", String(ESP.getMinFreeHeap()));
    add("rssi", String(WiFi.RSSI()));
  }
  return url;
}

// The firmware that failed its trial on this board, as text for the server. Empty when there is none.
String GadgetPush::failedFirmware() {
  const esp_partition_t *bad = esp_ota_get_last_invalid_partition();
  uint8_t sha[32], mine[32];
  if (bad == NULL || esp_partition_get_sha256(bad, sha) != ESP_OK) return "";
  // Not the firmware that runs now: the same file can sit in both slots.
  if (esp_partition_get_sha256(esp_ota_get_running_partition(), mine) == ESP_OK && memcmp(sha, mine, 32) == 0) return "";
  String hex;
  char two[3];
  for (int i = 0; i < 32; i++) {
    snprintf(two, sizeof two, "%02x", sha[i]);
    hex += two;
  }
  return hex;
}
