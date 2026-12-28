// Wi-Fi from a phone: GadgetPush::wifiFromPhone(). Sketches that do not call it do not carry any of this.
//
//  - It remembers up to five Wi-Fi networks and joins the strongest one it finds.
//  - When it can join none of them, it opens a Wi-Fi of its own. A phone that joins it gets a page with the networks
//    around, picks one and types its password. No app.
//  - Nothing in here waits. work() is called from loop(), and the page is served by a task of its own.

#include "GadgetPush.h"
#include "detail/wifi_page.h"
#include "detail/wifi_sleep.h"

#include <Preferences.h>
#include <WiFi.h>
#include <esp_http_server.h>
#include <esp_random.h>
#include <esp_wifi.h>
#include <lwip/sockets.h>

#include <atomic>
#include <mutex>
#include <vector>

namespace {

constexpr uint8_t PLACES = 5;                         // Wi-Fi networks it remembers
constexpr uint32_t BOOT_PATIENCE_MS = 30UL * 1000;    // without Wi-Fi for this long after a start, it opens the set-up Wi-Fi
constexpr uint32_t LOST_PATIENCE_MS = 180UL * 1000;   // the same when Wi-Fi was there before: a router needs time to restart
constexpr uint32_t RETRY_MS = 60UL * 1000;            // how often it looks for the saved ones while the set-up Wi-Fi is open
constexpr uint32_t PAGE_IN_USE_MS = 180UL * 1000;     // but not this soon after someone used the page: looking disturbs the phone
constexpr uint32_t UNUSED_MS = 300UL * 1000;          // opened with the button and nobody came: close it
constexpr uint32_t GOODBYE_MS = 15UL * 1000;          // time for the page to say that it worked
constexpr uint32_t JOIN_LIMIT_MS = 20UL * 1000;
constexpr uint32_t BUTTON_HOLD_MS = 5UL * 1000;
constexpr size_t LIST_MAX = 30;
constexpr const char *STORE = "gp_wifi";              // namespace in NVS: s0-s4 names, p0-p4 passwords, h0-h4 hidden, ap, used

// Some phones are said not to open the page by themselves at 192.168.x.x. This one is also easy to type.
const IPAddress HERE(4, 3, 2, 1);
#define PAGE_URL "http://4.3.2.1/"

struct Place {
  String name;
  String pass;
  bool hidden = false;  // does not show up in a scan
};

struct Seen {
  String name;
  int8_t rssi;
  uint8_t channel;
  uint8_t auth;
};

enum Step : uint8_t { RESTING, LOOKING, JOINING, ONLINE };
enum Outcome : uint8_t { NOTHING, TRYING, JOINED, WRONG, ABSENT, NO_ADDRESS, OTHER };
const char *const OUTCOMES[] = {"none", "trying", "joined", "wrong", "absent", "address", "failed"};
const char *const REASONS[] = {"", "", "", "wrong password", "no Wi-Fi with that name in reach", "the router gave no address", "no connection"};

bool passed(uint32_t since, uint32_t span) { return millis() - since >= span; }

String hex(const String &text) {
  String out;
  char two[3];
  for (size_t i = 0; i < text.length(); ++i) {
    snprintf(two, sizeof two, "%02x", (uint8_t)text[i]);
    out += two;
  }
  return out;
}

bool unhex(const char *from, String &to) {
  const size_t length = strlen(from);
  if (length % 2) return false;
  to = "";
  for (size_t i = 0; i < length; i += 2) {
    if (!isxdigit(from[i]) || !isxdigit(from[i + 1])) return false;
    const char two[3] = {from[i], from[i + 1], 0};
    to += (char)strtoul(two, nullptr, 16);
  }
  return true;
}

// A Wi-Fi name can hold any character. Those that could break the page are written as \u00XX.
String quoted(const String &text) {
  String out = "\"";
  char code[7];
  for (size_t i = 0; i < text.length(); ++i) {
    const uint8_t c = text[i];
    if (c < 0x20 || c == '"' || c == '\\' || c == '<' || c == '>' || c == '&' || c == 0x7f) {
      snprintf(code, sizeof code, "\\u%04x", c);
      out += code;
    } else {
      out += (char)c;
    }
  }
  return out + "\"";
}

// 0 no password, 1 password, 2 needs a company login, 3 outdated security. 2 and 3 cannot be used.
// Numbers instead of names, because older cores do not know all of the names of wifi_auth_mode_t.
uint8_t kindOf(uint8_t auth) {
  switch (auth) {
    case 0: case 9: return 0;                               // open, OWE
    case 1: case 2: case 8: return 3;                       // WEP, WPA, WAPI
    case 5: case 10: case 13: case 14: case 15: case 16: return 2;  // the enterprise ones and DPP
    default: return 1;
  }
}

// These two settings are only in newer versions of the web server. Older ones have fixed limits.
template <class Config>
auto roomForHeaders(Config &config, int) -> decltype(config.max_req_hdr_len = 2048, config.max_uri_len = 1024, void()) {
  config.max_req_hdr_len = 2048;
  config.max_uri_len = 1024;
}
template <class Config>
void roomForHeaders(Config &, long) {}

class Portal {
 public:
  Portal(Print *const &out, const char *product, int button, const char *password)
      : out(out), product(product), buttonPin(button), hotspotPass(password ? password : "") {}

  void begin();
  void work();
  void forget();
  bool isOpen() const { return open; }

 private:
  // ---- used by loop() only ----
  Print *const &out;
  const String product;
  const int buttonPin;
  Place places[PLACES];  // the most recent one first
  uint8_t placeCount = 0;
  std::vector<Seen> seen;
  std::vector<Place> queue;  // the ones to try now, one after the other
  size_t turn = 0;
  Place trying;
  bool byPhone = false;        // the one being tried was picked on the phone
  bool listOnly = false;       // this scan is only for the list on the page
  bool joinedByPhone = false;  // the phone's choice worked, the set-up Wi-Fi closes in a moment
  bool awake = false;          // Wi-Fi sleep is off because of us
  wifi_ps_type_t sleepBefore = WIFI_PS_MIN_MODEM;
  Step step = RESTING;
  uint32_t restSince = 0, restFor = 0;
  uint32_t offlineSince = 0, patience = BOOT_PATIENCE_MS;
  uint32_t lostAt = 0, joinSince = 0, joinAgainAt = 0, joinedAt = 0, openedAt = 0;
  uint32_t dropsSeen = 0;
  uint8_t wrongs = 0, absents = 0;
  bool associated = false;
  uint32_t pressedAt = 0;
  String hotspot, hotspotPass;
  httpd_handle_t server = nullptr;

  // ---- written by the Wi-Fi events ----
  std::atomic<uint32_t> drops{0};
  std::atomic<uint8_t> dropReason{0};
  std::atomic<bool> gotAddress{false}, gotLink{false};

  // ---- shared by loop() and the task that serves the page ----
  std::atomic<bool> open{false};
  std::atomic<uint32_t> pageUsedAt{0};  // 0: nobody yet
  std::mutex shared;
  String listJson = "null";
  bool listBusy = false, wantList = false, wantJoin = false;
  Place wanted;
  uint32_t wantedAt = 0;
  Outcome outcome = NOTHING;

  void say(const String &text) {
    if (out) out->println("GadgetPush: Wi-Fi: " + text);
  }

  void setOutcome(Outcome value) {
    std::lock_guard<std::mutex> hold(shared);
    outcome = value;
  }

  void save();
  void remember(const Place &place);
  void load();
  void takeOver();
  void publishList();

  bool fromPhone(httpd_req_t *req);
  esp_err_t refuse(httpd_req_t *req);
  esp_err_t sendJson(httpd_req_t *req, const String &json);
  esp_err_t showPage(httpd_req_t *req);
  esp_err_t showList(httpd_req_t *req);
  esp_err_t lookAgain(httpd_req_t *req);
  esp_err_t takeChoice(httpd_req_t *req);
  esp_err_t showState(httpd_req_t *req);
  esp_err_t sendToPage(httpd_req_t *req);
  void used() {
    const uint32_t now = millis();
    pageUsedAt = now ? now : 1;
  }
  template <esp_err_t (Portal::*ANSWER)(httpd_req_t *)>
  static esp_err_t answer(httpd_req_t *req) {
    return (static_cast<Portal *>(httpd_get_global_user_ctx(req->handle))->*ANSWER)(req);
  }
  static esp_err_t notFound(httpd_req_t *req, httpd_err_code_t) { return answer<&Portal::sendToPage>(req); }

  bool startPage();
  void answerNames();
  void openHotspot(const char *why);
  void closeHotspot();

  void onWifi(arduino_event_id_t id, const arduino_event_info_t &info);
  void rest(uint32_t span);
  void look(bool only);
  void collect(int count);
  void startJoin(const Place &place, bool phone);
  void sleepAsBefore();
  void nextInQueue();
  void planQueue();
  void joinFailed(Outcome why);
  void joinWorked();
  void watchJoin();
  void watchLine();
  void watchButton();
  void answerPhone();
};

Portal *portal = nullptr;

// ---- remembering ----

void Portal::save() {
  Preferences store;
  if (!store.begin(STORE, false)) return;
  char key[3] = "s0";
  for (uint8_t i = 0; i < placeCount; ++i) {
    key[1] = '0' + i;
    key[0] = 's';
    store.putString(key, places[i].name);
    key[0] = 'p';
    store.putString(key, places[i].pass);
    key[0] = 'h';
    store.putBool(key, places[i].hidden);
  }
  store.end();
}

// Puts it first. When there are five already, the one that was not used for the longest time goes.
void Portal::remember(const Place &place) {
  uint8_t at = 0;
  while (at < placeCount && places[at].name != place.name) ++at;
  if (at == 0 && placeCount && places[0].pass == place.pass && places[0].hidden == place.hidden) return;
  if (at == placeCount) at = placeCount < PLACES ? placeCount++ : PLACES - 1;
  for (; at > 0; --at) places[at] = places[at - 1];
  places[0] = place;
  save();
}

void Portal::load() {
  Preferences store;
  store.begin(STORE, false);
  char key[3] = "s0";
  for (uint8_t i = 0; i < PLACES; ++i) {
    key[1] = '0' + i;
    key[0] = 's';
    if (!store.isKey(key)) break;
    Place place;
    place.name = store.getString(key, "");
    if (place.name.isEmpty()) break;
    key[0] = 'p';
    place.pass = store.getString(key, "");
    key[0] = 'h';
    place.hidden = store.getBool(key, false);
    places[placeCount++] = place;
  }
  const bool firstStart = !store.isKey("used");
  if (firstStart) store.putBool("used", true);
  if (hotspotPass.length() < 8 || hotspotPass.length() > 63) {
    if (hotspotPass.length()) say("the password of the set-up Wi-Fi needs 8 to 63 characters, so the board uses one of its own");
    hotspotPass = store.isKey("ap") ? store.getString("ap", "") : String();
    if (hotspotPass.length() < 8) {
      // No letters that look alike. Wi-Fi is on by now, so esp_random() gives real random numbers.
      static const char LETTERS[] = "abcdefghjkmnpqrstuvwxyz23456789";
      hotspotPass = "";
      for (uint8_t i = 0; i < 10; ++i) hotspotPass += LETTERS[esp_random() % (sizeof LETTERS - 1)];
      store.putString("ap", hotspotPass);
    }
  }
  store.end();
  if (firstStart && !placeCount) takeOver();
}

// The very first start with wifiFromPhone(). A board that has been joining Wi-Fi with WiFi.begin() keeps that Wi-Fi,
// so boards that are already out there can move to this with an update.
void Portal::takeOver() {
  wifi_config_t before = {};
  if (esp_wifi_get_config(WIFI_IF_STA, &before) != ESP_OK || !before.sta.ssid[0]) return;
  Place place;
  for (size_t i = 0; i < sizeof before.sta.ssid && before.sta.ssid[i]; ++i) place.name += (char)before.sta.ssid[i];
  for (size_t i = 0; i < sizeof before.sta.password && before.sta.password[i]; ++i) place.pass += (char)before.sta.password[i];
  remember(place);
  say("keeping the Wi-Fi this board used before");
}

void Portal::forget() {
  Preferences store;
  if (store.begin(STORE, false)) {
    char key[3] = "s0";
    for (uint8_t i = 0; i < PLACES; ++i) {
      key[1] = '0' + i;
      for (const char kind : {'s', 'p', 'h'}) {
        key[0] = kind;
        if (store.isKey(key)) store.remove(key);
      }
    }
    store.end();
  }
  for (Place &place : places) place = Place();
  placeCount = 0;
  queue.clear();
  trying = Place();
  say("forgot every saved Wi-Fi");
  WiFi.setAutoReconnect(false);
  WiFi.disconnect();
  lostAt = 0;
  offlineSince = millis();
  patience = 0;
  look(false);
}

// ---- the list for the page ----

void Portal::publishList() {
  String json = "{\"name\":" + quoted(product) + ",\"me\":" + quoted(hotspot) + ",\"on\":\"";
  if (WiFi.isConnected()) json += hex(WiFi.SSID());
  json += "\"";
#if SOC_WIFI_SUPPORT_5G
  json += ",\"five\":1";
#endif
  json += ",\"nets\":[";
  bool first = true;
  for (const Seen &net : seen) {
    bool saved = false;
    for (uint8_t i = 0; i < placeCount; ++i) saved |= places[i].name == net.name;
    if (!first) json += ',';
    first = false;
    json += "{\"id\":\"" + hex(net.name) + "\",\"n\":" + quoted(net.name) + ",\"r\":" + String(net.rssi) + ",\"k\":" + String(kindOf(net.auth))
            + ",\"s\":" + (saved ? "1" : "0") + "}";
  }
  json += "]}";
  std::lock_guard<std::mutex> hold(shared);
  listJson = json;
  listBusy = false;
}

// ---- the page ----

// Only for phones on the set-up Wi-Fi, not for others on a Wi-Fi the board has joined.
// 127.0.0.1 is the board itself, for tests. Nobody can come in from outside with it.
bool Portal::fromPhone(httpd_req_t *req) {
  sockaddr_storage me = {};
  socklen_t size = sizeof me;
  if (getsockname(httpd_req_to_sockfd(req), reinterpret_cast<sockaddr *>(&me), &size) != 0) return false;
  uint32_t ip = 0;
  if (me.ss_family == AF_INET) {
    ip = reinterpret_cast<sockaddr_in *>(&me)->sin_addr.s_addr;
  } else {
    ip = reinterpret_cast<sockaddr_in6 *>(&me)->sin6_addr.un.u32_addr[3];
  }
  return ip == (uint32_t)HERE || ip == (uint32_t)IPAddress(127, 0, 0, 1);
}

esp_err_t Portal::refuse(httpd_req_t *req) {
  httpd_resp_set_status(req, "403 Forbidden");
  return httpd_resp_sendstr(req, "");
}

esp_err_t Portal::sendJson(httpd_req_t *req, const String &json) {
  httpd_resp_set_type(req, "application/json");
  httpd_resp_set_hdr(req, "Cache-Control", "no-store");
  return httpd_resp_send(req, json.c_str(), json.length());
}

esp_err_t Portal::showPage(httpd_req_t *req) {
  if (!fromPhone(req)) return refuse(req);
  used();
  httpd_resp_set_type(req, "text/html; charset=utf-8");
  httpd_resp_set_hdr(req, "Content-Encoding", "gzip");
  httpd_resp_set_hdr(req, "Cache-Control", "no-store");
  return httpd_resp_send(req, reinterpret_cast<const char *>(WIFI_PAGE), sizeof WIFI_PAGE);
}

esp_err_t Portal::showList(httpd_req_t *req) {
  if (!fromPhone(req)) return refuse(req);
  String list;
  {
    std::lock_guard<std::mutex> hold(shared);
    list = listBusy || wantList ? String("{\"busy\":1}") : listJson;
  }
  return sendJson(req, list);
}

esp_err_t Portal::lookAgain(httpd_req_t *req) {
  if (!fromPhone(req)) return refuse(req);
  used();
  {
    std::lock_guard<std::mutex> hold(shared);
    wantList = true;
  }
  return sendJson(req, "{\"busy\":1}");
}

// Body: n=<name in hex>&p=<password in hex>&h=<1 for a hidden name>
esp_err_t Portal::takeChoice(httpd_req_t *req) {
  if (!fromPhone(req)) return refuse(req);
  used();
  char body[256] = "", field[132] = "";
  size_t got = 0;
  while (got < req->content_len && got < sizeof body - 1) {
    const int n = httpd_req_recv(req, body + got, sizeof body - 1 - got);
    if (n == HTTPD_SOCK_ERR_TIMEOUT) continue;
    if (n <= 0) return ESP_FAIL;
    got += n;
  }
  body[got] = 0;
  Place choice;
  bool fine = req->content_len < sizeof body;
  fine = fine && httpd_query_key_value(body, "n", field, sizeof field) == ESP_OK && unhex(field, choice.name);
  field[0] = 0;
  fine = fine && httpd_query_key_value(body, "p", field, sizeof field) != ESP_ERR_HTTPD_RESULT_TRUNC && unhex(field, choice.pass);
  field[0] = 0;
  httpd_query_key_value(body, "h", field, sizeof field);
  choice.hidden = field[0] == '1';
  const size_t length = choice.pass.length();
  fine = fine && choice.name.length() >= 1 && choice.name.length() <= 32 && (length == 0 || (length >= 8 && length <= 64));
  if (!fine) {
    httpd_resp_set_status(req, "400 Bad Request");
    return sendJson(req, "{\"st\":\"failed\"}");
  }
  {
    std::lock_guard<std::mutex> hold(shared);
    wanted = choice;
    wantedAt = millis();
    wantJoin = true;
    outcome = TRYING;
  }
  return sendJson(req, "{\"st\":\"trying\"}");
}

esp_err_t Portal::showState(httpd_req_t *req) {
  if (!fromPhone(req)) return refuse(req);
  Outcome now;
  {
    std::lock_guard<std::mutex> hold(shared);
    now = outcome;
  }
  return sendJson(req, String("{\"st\":\"") + OUTCOMES[now] + "\"}");
}

// A phone that has joined a Wi-Fi opens some address to see whether there is internet. When all of them lead to
// the page, the phone takes this for a Wi-Fi with a login and opens the page by itself. An iPhone needs some text.
esp_err_t Portal::sendToPage(httpd_req_t *req) {
  if (!fromPhone(req)) return refuse(req);
  httpd_resp_set_status(req, "302 Found");
  httpd_resp_set_hdr(req, "Location", PAGE_URL);
  httpd_resp_set_hdr(req, "Cache-Control", "no-store");
  return httpd_resp_sendstr(req, "Wi-Fi: " PAGE_URL);
}

bool Portal::startPage() {
  httpd_config_t config = HTTPD_DEFAULT_CONFIG();
  config.stack_size = 6144;
  config.lru_purge_enable = true;  // phones keep connections open that they do not use
  config.ctrl_port = 32790;        // not the default, so that a web server of your sketch can run too
  config.global_user_ctx = this;
  config.global_user_ctx_free_fn = [](void *) {};  // this object stays when the server stops
  roomForHeaders(config, 0);
  if (httpd_start(&server, &config) != ESP_OK) {
    server = nullptr;
    return false;
  }
  const httpd_uri_t pages[] = {
      {"/", HTTP_GET, answer<&Portal::showPage>, nullptr},       {"/list", HTTP_GET, answer<&Portal::showList>, nullptr},
      {"/look", HTTP_POST, answer<&Portal::lookAgain>, nullptr}, {"/join", HTTP_POST, answer<&Portal::takeChoice>, nullptr},
      {"/state", HTTP_GET, answer<&Portal::showState>, nullptr},
  };
  for (const httpd_uri_t &page : pages) httpd_register_uri_handler(server, &page);
  httpd_register_err_handler(server, HTTPD_404_NOT_FOUND, notFound);
  return true;
}

// Whatever name the phone asks for, the answer is this board. That is how the phone finds the page by itself.
// Runs in a task of its own, for as long as the set-up Wi-Fi is open.
void Portal::answerNames() {
  static const uint8_t ANSWER[] = {0xC0, 12, 0, 1, 0, 1, 0, 0, 0, 1, 0, 4, 4, 3, 2, 1};  // this name, an address, for 1 second: 4.3.2.1
  const int port = socket(AF_INET, SOCK_DGRAM, 0);
  if (port < 0) return;
  const timeval patience = {0, 500000};
  setsockopt(port, SOL_SOCKET, SO_RCVTIMEO, &patience, sizeof patience);
  sockaddr_in here = {};
  here.sin_family = AF_INET;
  here.sin_port = htons(53);
  while (open && bind(port, reinterpret_cast<sockaddr *>(&here), sizeof here) != 0) delay(100);  // the task before this one may not be done yet
  uint8_t packet[300];
  while (open) {
    sockaddr_in phone = {};
    socklen_t size = sizeof phone;
    const int got = recvfrom(port, packet, sizeof packet - sizeof ANSWER, 0, reinterpret_cast<sockaddr *>(&phone), &size);
    if (got < 17 || (packet[2] & 0xF8) || packet[4] || packet[5] != 1) continue;  // only plain questions for one name
    int end = 12;
    while (end < got && packet[end]) end += packet[end] + 1;
    if (end + 5 > got) continue;
    const bool address = packet[end + 1] == 0 && packet[end + 2] == 1;
    end += 5;
    packet[2] |= 0x84;  // this is the answer, from the one in charge of the name
    packet[3] = 0;
    memset(packet + 6, 0, 6);
    if (address) {  // for IPv6 and the rest: there is nothing
      packet[7] = 1;
      memcpy(packet + end, ANSWER, sizeof ANSWER);
      end += sizeof ANSWER;
    }
    sendto(port, packet, end, 0, reinterpret_cast<sockaddr *>(&phone), size);
  }
  close(port);
}

void Portal::openHotspot(const char *why) {
  if (open) return;
  // People mostly pick the strongest Wi-Fi. On the same channel the phone is less likely to drop off when the board joins it.
  uint8_t channel = seen.empty() ? 1 : seen.front().channel;
  if (channel > 13) channel = 1;
  publishList();
  setOutcome(NOTHING);
  pageUsedAt = 0;
  joinedByPhone = false;
  WiFi.mode(WIFI_AP_STA);
#if ESP_ARDUINO_VERSION_MAJOR >= 3
  bool good = WiFi.softAPConfig(HERE, HERE, IPAddress(255, 255, 255, 0), IPAddress((uint32_t)0), HERE);
#else
  bool good = WiFi.softAPConfig(HERE, HERE, IPAddress(255, 255, 255, 0));
#endif
  good = good && WiFi.softAP(hotspot.c_str(), hotspotPass.c_str(), channel);
  if (!good) say("could not open the set-up Wi-Fi");
  if (good && !startPage()) {
    good = false;
    say("could not start the set-up page. Does your sketch have a web server on port 80?");
  }
  if (!good) {
    WiFi.softAPdisconnect(true);
    return;
  }
#if ESP_ARDUINO_VERSION_MAJOR >= 3
  WiFi.AP.enableDhcpCaptivePortal();
#endif
  openedAt = millis();
  open = true;
  xTaskCreate([](void *me) {
    static_cast<Portal *>(me)->answerNames();
    vTaskDelete(nullptr);
  }, "gp_names", 3072, this, 2, nullptr);
  say(String(why) + ". Join \"" + hotspot + "\" with your phone, password: " + hotspotPass + " . The page opens by itself. If not, open " PAGE_URL);
}

void Portal::closeHotspot() {
  if (!open) return;
  if (server) httpd_stop(server);
  server = nullptr;
  WiFi.softAPdisconnect(true);
  open = false;
  joinedByPhone = false;
  say("the set-up Wi-Fi is closed");
}

// ---- looking and joining ----

void Portal::onWifi(arduino_event_id_t id, const arduino_event_info_t &info) {
  if (id == ARDUINO_EVENT_WIFI_STA_CONNECTED) {
    gotLink = true;
  } else if (id == ARDUINO_EVENT_WIFI_STA_GOT_IP) {
    gotAddress = true;
  } else if (id == ARDUINO_EVENT_WIFI_STA_DISCONNECTED) {
    const uint8_t reason = info.wifi_sta_disconnected.reason;
    if (reason == WIFI_REASON_ASSOC_LEAVE || reason == 36) return;  // we left ourselves (36: STA_LEAVING)
    dropReason = reason;
    ++drops;
  }
}

void Portal::rest(uint32_t span) {
  step = RESTING;
  restSince = millis();
  restFor = span;
}

void Portal::look(bool only) {
  listOnly = only;
  {
    std::lock_guard<std::mutex> hold(shared);
    listBusy = true;
    wantList = false;
  }
  if (!WiFi.isConnected()) WiFi.disconnect();  // no scan is possible while it tries to join
  if (WiFi.scanNetworks(true, false) == WIFI_SCAN_FAILED) {
    publishList();
    rest(1000);
    return;
  }
  step = LOOKING;
}

void Portal::collect(int count) {
  seen.clear();
  for (int i = 0; i < count && seen.size() < LIST_MAX; ++i) {
    const String name = WiFi.SSID(i);
    if (name.isEmpty() || name == hotspot) continue;
    bool twice = false;  // several routers with one name: only the strongest, and the strongest comes first
    for (const Seen &net : seen) twice |= net.name == name;
    if (!twice) seen.push_back({name, (int8_t)WiFi.RSSI(i), (uint8_t)WiFi.channel(i), (uint8_t)WiFi.encryptionType(i)});
  }
  WiFi.scanDelete();
  publishList();
}

void Portal::startJoin(const Place &place, bool phone) {
  trying = place;
  byPhone = phone;
  WiFi.setAutoReconnect(false);  // for now the next try is up to this file
  WiFi.disconnect();
  if (!awake && gadgetPushMayStayAwake()) {
    sleepBefore = WiFi.getSleep();
    awake = sleepBefore != WIFI_PS_NONE && WiFi.setSleep(false);
  }
  gotAddress = gotLink = false;
  dropsSeen = drops;
  wrongs = absents = 0;
  associated = false;
  joinAgainAt = 0;
  joinSince = millis();
  step = JOINING;
  WiFi.begin(trying.name.c_str(), trying.pass.length() ? trying.pass.c_str() : nullptr);
}

void Portal::sleepAsBefore() {
  if (awake) WiFi.setSleep(sleepBefore);
  awake = false;
}

void Portal::nextInQueue() {
  const bool late = !open && passed(offlineSince, patience);
  if (turn < queue.size() && !late) {
    startJoin(queue[turn++], false);
  } else {
    rest(open ? RETRY_MS : patience == LOST_PATIENCE_MS ? 15000 : 2000);
  }
}

void Portal::planQueue() {
  queue.clear();
  turn = 0;
  for (const Seen &net : seen) {
    for (uint8_t i = 0; i < placeCount; ++i) {
      if (places[i].name == net.name) queue.push_back(places[i]);
    }
  }
  for (uint8_t i = 0; i < placeCount; ++i) {
    bool there = false;
    for (const Seen &net : seen) there |= net.name == places[i].name;
    if (places[i].hidden && !there) queue.push_back(places[i]);
  }
}

void Portal::joinFailed(Outcome why) {
  WiFi.disconnect();
  sleepAsBefore();
  say(String(byPhone ? "could not join the one you picked: " : "could not join a saved one: ") + REASONS[why]);
  if (byPhone) {
    setOutcome(why);
    rest(RETRY_MS);
  } else {
    nextInQueue();
  }
}

void Portal::joinWorked() {
  step = ONLINE;
  lostAt = 0;
  sleepAsBefore();
  WiFi.setAutoReconnect(true);
  remember(trying);
  say("connected");
  if (!open) return;
  if (byPhone) {
    publishList();
    setOutcome(JOINED);
    joinedByPhone = true;
    joinedAt = millis();
  } else {
    closeHotspot();
  }
}

void Portal::watchJoin() {
  if (gotAddress && WiFi.isConnected()) return joinWorked();
  if (gotLink) associated = true;

  if (drops != dropsSeen) {
    dropsSeen = drops;
    associated = gotLink = false;
    switch ((uint8_t)dropReason) {
      case WIFI_REASON_MIC_FAILURE:
      case WIFI_REASON_4WAY_HANDSHAKE_TIMEOUT:
      case WIFI_REASON_HANDSHAKE_TIMEOUT:
      case WIFI_REASON_AUTH_FAIL:
        if (++wrongs >= 2) return joinFailed(WRONG);
        break;
      case WIFI_REASON_NO_AP_FOUND:
      case 210: case 211: case 212:  // the same with a reason: security, or a signal that is too weak
        if (++absents >= 2) return joinFailed(ABSENT);
        break;
    }
    joinAgainAt = millis() + 300;
  }
  if (passed(joinSince, JOIN_LIMIT_MS)) return joinFailed(associated ? NO_ADDRESS : wrongs ? WRONG : OTHER);
  if (joinAgainAt && (int32_t)(millis() - joinAgainAt) >= 0) {
    joinAgainAt = 0;
    esp_wifi_connect();
  }
}

void Portal::watchLine() {
  if (WiFi.isConnected()) {
    lostAt = 0;
    return;
  }
  const uint32_t now = millis();
  if (!lostAt) {
    lostAt = now ? now : 1;
    offlineSince = now;
    patience = LOST_PATIENCE_MS;
    say("lost, trying again");
  }
  // For 20 seconds the core tries the same one again. After that all the saved ones are looked for.
  if (passed(lostAt, 20000)) {
    WiFi.setAutoReconnect(false);
    lostAt = 0;
    look(false);
  }
}

void Portal::watchButton() {
  if (buttonPin < 0) return;
  if (digitalRead(buttonPin) != LOW) {
    pressedAt = 0;
    return;
  }
  const uint32_t now = millis();
  if (!pressedAt) pressedAt = now ? now : 1;
  if (!open && passed(pressedAt, BUTTON_HOLD_MS) && step != LOOKING) {
    openHotspot("the button was held");
    if (step == ONLINE || step == RESTING) look(true);
  }
}

void Portal::answerPhone() {
  bool join = false, list = false;
  Place choice;
  {
    std::lock_guard<std::mutex> hold(shared);
    // First give the phone time to receive the answer "connecting".
    if (wantJoin && step != LOOKING && passed(wantedAt, 300)) {
      join = true;
      choice = wanted;
      wanted = Place();
      wantJoin = false;
    } else if (wantList && (step == RESTING || step == ONLINE)) {
      list = true;
    }
  }
  if (join) {
    // Picked a saved one and left the password empty: use the saved password.
    for (uint8_t i = 0; i < placeCount && choice.pass.isEmpty(); ++i) {
      if (places[i].name == choice.name) choice.pass = places[i].pass;
    }
    startJoin(choice, true);
  } else if (list) {
    look(true);
  }
}

void Portal::begin() {
  if (buttonPin >= 0) pinMode(buttonPin, INPUT_PULLUP);
  WiFi.onEvent([this](arduino_event_id_t id, arduino_event_info_t info) { onWifi(id, info); });
  WiFi.mode(WIFI_STA);
  WiFi.setAutoReconnect(false);
  WiFi.setScanMethod(WIFI_ALL_CHANNEL_SCAN);  // several routers with one name: join the strongest

  uint8_t mac[6] = {};
  char tail[6];
  WiFi.macAddress(mac);
  snprintf(tail, sizeof tail, "-%02X%02X", mac[4], mac[5]);
  size_t room = min<size_t>(product.length(), 32 - strlen(tail));
  while (room && room < product.length() && ((uint8_t)product[room] & 0xC0) == 0x80) --room;  // do not cut a letter in half
  hotspot = product.substring(0, room) + tail;

  load();
  esp_wifi_set_storage(WIFI_STORAGE_RAM);  // this file remembers, the Wi-Fi driver does not have to
  say(String(placeCount) + " saved, looking around");
  offlineSince = millis();
  patience = placeCount ? BOOT_PATIENCE_MS : 0;
  look(false);
}

void Portal::work() {
  watchButton();
  if (open) {
    answerPhone();
  }

  switch (step) {
    case LOOKING: {
      int16_t count = WiFi.scanComplete();
      // The core looks at two flags, one after the other. A scan that ends in between is called failed. So ask again.
      if (count == WIFI_SCAN_FAILED) count = WiFi.scanComplete();
      if (count == WIFI_SCAN_RUNNING) break;
      if (count >= 0) {
        collect(count);
      } else {
        publishList();  // the list from before is better than none
      }
      if (WiFi.isConnected()) {
        step = ONLINE;
      } else if (listOnly) {
        rest(RETRY_MS);
      } else {
        planQueue();
        nextInQueue();
      }
      break;
    }
    case JOINING:
      watchJoin();
      break;
    case ONLINE:
      watchLine();
      break;
    case RESTING: {
      const uint32_t usedAt = pageUsedAt;
      const bool inUse = open && usedAt && !passed(usedAt, PAGE_IN_USE_MS);
      if (!open && passed(offlineSince, patience)) {
        openHotspot(placeCount ? "no saved Wi-Fi could be joined" : "no Wi-Fi saved yet");
        rest(RETRY_MS);
      } else if (passed(restSince, restFor) && !inUse) {
        look(false);
      }
      break;
    }
  }

  if (open && step == ONLINE && WiFi.isConnected()) {
    const uint32_t usedAt = pageUsedAt;
    if (joinedByPhone ? passed(joinedAt, GOODBYE_MS) : passed(openedAt, UNUSED_MS) && (!usedAt || passed(usedAt, UNUSED_MS))) {
      closeHotspot();
    }
  }
}

}  // namespace

void GadgetPush::wifiFromPhone(const char *name, int button, const char *password) {
  if (portal) return;
  portal = new Portal(_out, name && *name ? name : "GadgetPush", button, password);
  portal->begin();
  _wifi = []() {
    portal->work();
    return portal->isOpen();
  };
}

bool GadgetPush::wifiSetupOpen() const { return portal && portal->isOpen(); }

void GadgetPush::forgetWifi() {
  if (portal) portal->forget();
}
