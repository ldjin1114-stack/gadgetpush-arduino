/*
  GadgetPush starter: the firmware that https://gadgetpush.app/try puts on an ESP32 from the browser.

  It has no job of its own. Over USB it takes a Wi-Fi name, a password and an update address. Then it joins that Wi-Fi
  and asks the address for newer firmware, so the next firmware, yours, can already come over Wi-Fi.

  The page and the board talk in lines of text that start with "gp ". Names and passwords are written in hex, so that
  any character can be in them. The password goes from the page to the board and nowhere else.

    page to board                         board to page
    gp hello                              gp hello <version> <chip> <none|saved|joined> <name or -> <yes|no: has an address>
    gp networks                           gp network <name> <signal> <open|locked>, once for each, then gp networks done
    gp wifi <name> <password or ->        gp wifi joining, then gp wifi joined, or gp wifi failed <wrong|missing|other>
    gp address <update address>           gp address saved
    gp check                              gp online, gp unreachable <why>, gp unknown, gp installing or gp not installed
    gp forget                             gp forgotten

  When it starts, the board says gp starting <version> <chip>, and gp hello ... as soon as it can take orders.

  Build it yourself: Arduino core 3.3.12 for ESP32, library GadgetPush 0.2.1, partition scheme "Minimal SPIFFS",
  flash mode DIO, and "USB CDC On Boot: Enabled" where the chip has it.

  MIT license, TniveLab.
*/
#include <GadgetPush.h>
#include <Preferences.h>
#include <WiFi.h>
#include <esp_flash.h>
#include <esp_wifi.h>

#define STARTER_VERSION "starter-1.0"

static const uint32_t JOIN_LIMIT_MS = 25000;
static const uint32_t MARK_AT = 0x8F00;   // behind the partition table

// The USB socket of a board is either wired to the chip itself, or to a converter that ends at the pins of UART 0.
// The starter cannot know which, so it speaks and listens on both.
#if ARDUINO_USB_CDC_ON_BOOT
static Stream *const ports[] = {&Serial, &Serial0};
#else
static Stream *const ports[] = {&Serial};
#endif
static const size_t PORTS = sizeof ports / sizeof *ports;

static String address;                    // where this board asks for newer firmware
static GadgetPush *updates = nullptr;     // nullptr while there is no address
static bool addressUnknown = false;
static uint32_t lastLook = 0;
static bool looked = false;

static bool joining = false, asked = false;   // asked: somebody at the page waits for the answer
static uint32_t joinSince = 0, joinAgainAt = 0, offlineSince = 0;
static uint8_t wrongs = 0, absents = 0;
static bool quieter = false;
static uint32_t dropsSeen = 0;
static volatile uint32_t drops = 0;
static volatile uint8_t dropReason = 0;

static bool scanning = false, scanWanted = false;
static uint8_t scanTries = 0;
static uint32_t scanAt = 0;

static void say(const String &line) {
  for (Stream *port : ports) port->println("gp " + line);
}

static String toHex(const String &text) {
  if (text.isEmpty()) return "-";
  String out;
  char two[3];
  for (size_t i = 0; i < text.length(); i++) {
    snprintf(two, sizeof two, "%02x", (uint8_t)text[i]);
    out += two;
  }
  return out;
}

static String fromHex(const String &hex) {
  String out;
  if (hex == "-") return out;
  for (size_t i = 0; i + 1 < hex.length(); i += 2) out += (char)strtoul(hex.substring(i, i + 2).c_str(), nullptr, 16);
  return out;
}

static String savedWifi() {
  wifi_config_t saved = {};
  if (esp_wifi_get_config(WIFI_IF_STA, &saved) != ESP_OK) return "";
  char name[33] = {};
  memcpy(name, saved.sta.ssid, 32);
  return name;
}

static void hello() {
  const String name = savedWifi();
  say("hello " STARTER_VERSION " " CONFIG_IDF_TARGET " " + String(WiFi.isConnected() ? "joined" : name.length() ? "saved" : "none")
      + " " + toHex(name) + (address.length() ? " yes" : " no"));
}

// ---------- updates ----------
static void useAddress(const String &url) {
  delete updates;
  updates = nullptr;
  address = url;
  addressUnknown = looked = false;
  if (address.isEmpty()) return;
  updates = new GadgetPush(address.c_str(), STARTER_VERSION);
  updates->beforeInstall([]() { say("installing"); });
  updates->installFailed([]() { say("not installed"); });
}

// Somebody who has just plugged the board in is looking at the page, so at first it asks often.
static uint32_t betweenLooks() {
  const uint32_t minute = 60UL * 1000;
  if (addressUnknown) return 60 * minute;
  return millis() < 20 * minute ? 5000 : millis() < 24 * 60 * minute ? 5 * minute : 60 * minute;
}

// Whenever the page writes the starter, it puts 16 new bytes of chance at MARK_AT. An address that was saved under other
// ones belongs to an earlier life of the board, and could bring it an update before the page has said a word.
static String savedAddress() {
  uint8_t mark[16] = {}, known[16] = {};
  esp_flash_read(nullptr, mark, MARK_AT, sizeof mark);
  Preferences store;
  store.begin("gpstarter");
  if (store.isKey("mark")) store.getBytes("mark", known, sizeof known);
  if (memcmp(mark, known, sizeof mark)) {
    store.clear();
    store.putBytes("mark", mark, sizeof mark);
  }
  const String url = store.isKey("address") ? store.getString("address") : String();
  store.end();
  return url;
}

static void look() {
  switch (updates->check()) {              // an update that works restarts the board in here
    case GadgetPush::UP_TO_DATE:
      say("online");
      break;
    case GadgetPush::FAILED:
      addressUnknown = updates->lastError().indexOf("does not know") >= 0;
      say(addressUnknown ? String("unknown") : "unreachable " + updates->lastError());
      break;
    case GadgetPush::NO_WIFI:
      break;
  }
  looked = true;
  lastLook = millis();
}

// ---------- Wi-Fi ----------
static void onWifi(arduino_event_id_t id, arduino_event_info_t info) {
  if (id != ARDUINO_EVENT_WIFI_STA_DISCONNECTED) return;
  const uint8_t reason = info.wifi_sta_disconnected.reason;
  if (reason == WIFI_REASON_ASSOC_LEAVE || reason == 36) return;   // the board left by itself (36: STA_LEAVING)
  dropReason = reason;
  drops = drops + 1;
}

static void startJoin() {
  dropsSeen = drops;
  wrongs = absents = 0;
  joinAgainAt = 0;
  joinSince = millis();
  joining = true;
}

static void join(const String &name, const String &password) {
  WiFi.setAutoReconnect(false);
  WiFi.disconnect();
  asked = true;
  say("wifi joining");
  WiFi.begin(name.c_str(), password.length() ? password.c_str() : nullptr);   // the core keeps both in the flash
  startJoin();
}

static void joinEnded(const char *how) {
  joining = false;
  if (asked) say(String("wifi ") + how);
  asked = false;
  offlineSince = millis();
}

static void watchWifi() {
  if (joining) {
    if (WiFi.isConnected()) {
      WiFi.setAutoReconnect(true);
      asked = true;                        // also after a restart: the page likes to know
      return joinEnded("joined");
    }
    if (drops != dropsSeen) {
      dropsSeen = drops;
      joinAgainAt = millis() + 300;
      switch ((uint8_t)dropReason) {
        case WIFI_REASON_MIC_FAILURE:
        case WIFI_REASON_4WAY_HANDSHAKE_TIMEOUT:
        case WIFI_REASON_HANDSHAKE_TIMEOUT:
        case WIFI_REASON_AUTH_FAIL:
          if (++wrongs >= 2) return joinEnded("failed wrong");
          break;
        case WIFI_REASON_NO_AP_FOUND:
        case 210: case 211: case 212:      // the same with a reason: security, or a signal that is too weak
          if (++absents >= 2) return joinEnded("failed missing");
          break;
      }
    }
    // Some small boards with a C3 only join when they transmit with less power. To them a right password can look wrong.
#if CONFIG_IDF_TARGET_ESP32C3
    const bool doubtful = wrongs;
#else
    const bool doubtful = false;
#endif
    if (!quieter && (doubtful || (!wrongs && !absents && millis() - joinSince > 10000))) {
      quieter = WiFi.setTxPower(WIFI_POWER_8_5dBm);
      joinAgainAt = millis() + 300;
    }
    if (millis() - joinSince > JOIN_LIMIT_MS) return joinEnded(wrongs ? "failed wrong" : absents ? "failed missing" : "failed other");
    if (joinAgainAt && (int32_t)(millis() - joinAgainAt) >= 0) {
      joinAgainAt = 0;
      esp_wifi_connect();
    }
  } else if (WiFi.isConnected()) {
    offlineSince = millis();
  } else if (!scanning && !scanWanted && millis() - offlineSince > 30000 && savedWifi().length()) {   // the router may be back by now
    WiFi.begin();
    startJoin();
  }
}

static void wantScan(uint32_t wait) {
  scanWanted = true;
  scanAt = millis() + wait;
}

static void watchScan() {
  if (scanWanted && (int32_t)(millis() - scanAt) >= 0) {
    scanWanted = false;
    scanning = WiFi.scanNetworks(true) != WIFI_SCAN_FAILED;
    // Right after the board stopped joining a network, a scan does not start yet.
    if (!scanning && ++scanTries < 15) wantScan(300);
    else if (!scanning) say("networks done");
  }
  if (!scanning) return;
  int16_t count = WiFi.scanComplete();
  if (count == WIFI_SCAN_FAILED) count = WiFi.scanComplete();   // core 3.3.12 says "failed" for a moment when it is done
  if (count == WIFI_SCAN_RUNNING) return;
  scanning = false;
  if (count <= 0 && scanTries < 15) {      // the first look after a start sometimes finds nothing
    scanTries = 15;
    return wantScan(300);
  }
  for (int i = 0; i < count && i < 40; i++) {
    const String name = WiFi.SSID(i);
    bool twice = name.isEmpty();
    for (int j = 0; j < i; j++) twice |= WiFi.SSID(j) == name;   // several routers, one name: the strongest comes first
    if (!twice) say("network " + toHex(name) + " " + String(WiFi.RSSI(i)) + (WiFi.encryptionType(i) == WIFI_AUTH_OPEN ? " open" : " locked"));
  }
  WiFi.scanDelete();
  say("networks done");
}

// ---------- what the page asks for ----------
static void obey(const String &line) {
  if (!line.startsWith("gp ")) return;
  const int first = line.indexOf(' ', 3);
  const String what = first < 0 ? line.substring(3) : line.substring(3, first);
  const String rest = first < 0 ? String() : line.substring(first + 1);
  if (what == "hello") {
    hello();
  } else if (what == "networks") {
    if (!WiFi.isConnected()) {
      WiFi.disconnect();                   // no scan is possible while the board tries to join
      joining = asked = false;
    }
    scanTries = 0;
    if (!scanning) wantScan(100);
  } else if (what == "wifi") {
    const int space = rest.indexOf(' ');
    if (space > 0) join(fromHex(rest.substring(0, space)), fromHex(rest.substring(space + 1)));
  } else if (what == "address" && rest.startsWith("http") && rest.length() < 200) {
    Preferences store;
    store.begin("gpstarter");
    store.putString("address", rest);
    store.end();
    useAddress(rest);
    say("address saved");
  } else if (what == "check") {
    addressUnknown = looked = false;
  } else if (what == "forget") {
    Preferences store;
    store.begin("gpstarter");
    store.clear();
    store.end();
    useAddress("");
    joining = asked = false;
    WiFi.disconnect(false, true);
    say("forgotten");
  }
}

static void listen() {
  static String lines[PORTS];
  for (size_t i = 0; i < PORTS; i++) {
    while (ports[i]->available()) {
      const char c = ports[i]->read();
      if (c == '\n' || c == '\r') {
        obey(lines[i]);
        lines[i] = "";
      } else if (lines[i].length() < 400) {
        lines[i] += c;
      }
    }
  }
}

void setup() {
#if ARDUINO_USB_CDC_ON_BOOT
  Serial.setRxBufferSize(512);
  Serial.setTxTimeoutMs(20);
  Serial0.setRxBufferSize(512);
  Serial0.begin(115200);
#else
  Serial.setRxBufferSize(512);
#endif
  Serial.begin(115200);
  say("starting " STARTER_VERSION " " CONFIG_IDF_TARGET);

  WiFi.onEvent(onWifi);
  WiFi.mode(WIFI_STA);
  WiFi.setAutoReconnect(false);
  WiFi.setSleep(false);                    // with sleep on, joining can take a minute
  WiFi.setScanMethod(WIFI_ALL_CHANNEL_SCAN);
  WiFi.setSortMethod(WIFI_CONNECT_AP_BY_SIGNAL);

  useAddress(savedAddress());
  if (savedWifi().length()) {
    WiFi.begin();
    startJoin();
  }
  hello();
}

void loop() {
  listen();
  watchScan();
  watchWifi();
  if (updates && WiFi.isConnected() && !joining && !scanning && !scanWanted && (!looked || millis() - lastLook > betweenLooks())) look();
  // A new firmware that never reaches the server makes place for the one before. Not before the first look above, which
  // would then happen in here, and the page would not hear of it.
  if (updates && (looked || !WiFi.isConnected())) updates->loop();
  delay(5);
}
