// WiFi provisioning. Joins the network saved in NVS; if that isn't possible, opens
// an unsecured access point with a captive portal (portal_page.h) for choosing one.

#include <atomic>
#include <functional>
#include <DNSServer.h>
#include "portal_page.h"

// Upper case because the matrix font is easiest to read that way, and what scrolls
// past should match what the phone lists. portal_page.h mentions this name too.
#define PORTAL_SSID              "MATRIX-SETUP"

#define WIFI_BOOT_TIMEOUT_MS     20000
#define WIFI_REQUEST_TIMEOUT_MS  20000
#define WIFI_RETRY_TIMEOUT_MS    10000
#define WIFI_RETRY_INTERVAL_MS   30000
#define PORTAL_SUCCESS_LINGER_MS 10000
#define WIFI_FRAME_MS            50

// Not the default 192.168.4.1: some home routers (e.g. eero) use that subnet, and the
// portal couldn't report success with both interfaces on the same one.
const IPAddress PORTAL_IP(192, 168, 16, 1);

// Top half of the matrix. Digits are the order in which the parts light up.
const char* const WIFI_ICON[8] = {
  "...3333333333...",
  "..3..........3..",
  ".3...222222...3.",
  "....2......2....",
  "......1111......",
  ".....1....1.....",
  ".......00.......",
  ".......00.......",
};

class WifiPortal {
  enum class State { Idle, Connecting, Failed, Connected };

  DNSServer dns;
  String savedSsid, savedPass;

  // The HTTP handlers run on the async_tcp task, everything else on the main loop.
  // The strings are only written by the side that `state` says owns them.
  std::atomic<State> state{State::Idle};
  std::atomic<bool>  requested{false};
  std::atomic<bool>  radioBusy{false};   // joining a network, so scanning would fail
  String reqSsid, reqPass;               // written by the handler before `requested`
  String failMessage, joinedIp;          // written by the main loop before `state`

  std::atomic<uint8_t> lastReason{0};    // why the last join was refused, 0 = it wasn't
  std::atomic<uint8_t> failures{0};

  String   message;                      // ScrollingMsg keeps a pointer into this
  CRGB     iconColor;

public:
  // Returns once connected. If the portal has to open, it ends in a restart instead.
  void connect() {
    WiFi.persistent(false);   // we store credentials ourselves, once they're proven
    WiFi.onEvent([this](WiFiEvent_t, WiFiEventInfo_t info) {
      uint8_t reason = info.wifi_sta_disconnected.reason;
      if (reason == WIFI_REASON_ASSOC_LEAVE) return;   // we hung up ourselves
      lastReason = reason;
      failures++;
    }, ARDUINO_EVENT_WIFI_STA_DISCONNECTED);

    loadCredentials();
    if (savedSsid.length() > 0) {
      Serial.printf("Connecting to WiFi \"%s\"\n", savedSsid.c_str());
      WiFi.mode(WIFI_STA);
      showStatus("CONNECTING", CRGB::Blue);
      if (join(savedSsid, savedPass, WIFI_BOOT_TIMEOUT_MS, []() { return false; })) {
        Serial.println("Connected to WiFi");
        return;
      }
      Serial.printf("Could not connect: %s\n", describeFailure().c_str());
    }
    runPortal();
  }

private:
  void loadCredentials() {
    prefs.begin("wifi", true);
    savedSsid = prefs.getString("ssid", "");
    savedPass = prefs.getString("pass", "");
    prefs.end();
  }

  void saveCredentials(const String& ssid, const String& pass) {
    prefs.begin("wifi", false);
    prefs.putString("ssid", ssid);
    prefs.putString("pass", pass);
    prefs.end();
  }

  // Animates the matrix until connected, giveUp() returns true, or time runs out.
  bool join(const String& ssid, const String& pass, uint32_t timeoutMs, std::function<bool()> giveUp) {
    lastReason = 0;
    failures = 0;
    WiFi.setAutoReconnect(true);   // retry refusals, some routers drop the first attempt
    WiFi.begin(ssid.c_str(), pass.c_str());
    uint32_t start = millis();
    while (millis() - start < timeoutMs && !giveUp()) {
      if (WiFi.status() == WL_CONNECTED) return true;
      animate();
    }
    WiFi.setAutoReconnect(false);  // a station that keeps retrying blocks scanning
    WiFi.disconnect();
    return false;
  }

  String describeFailure() {
    uint8_t reason = lastReason;
    switch (reason) {
      case 0:
        return "The network didn't respond in time.";
      case WIFI_REASON_NO_AP_FOUND:
        return "Network not found.";
      case WIFI_REASON_AUTH_FAIL:
      case WIFI_REASON_4WAY_HANDSHAKE_TIMEOUT:
      case WIFI_REASON_HANDSHAKE_TIMEOUT:
        return "The network refused the connection. Check the password.";
      default:
        return String("Could not connect (") + WiFi.disconnectReasonName((wifi_err_reason_t)reason) +
               "). Check the password and try again.";
    }
  }

  void runPortal() {
    WiFi.mode(WIFI_AP_STA);
    // The last argument has DHCP name us as the DNS server, which the captive portal relies on.
    WiFi.softAPConfig(PORTAL_IP, PORTAL_IP, IPAddress(255, 255, 255, 0), IPAddress(), PORTAL_IP);
    WiFi.softAP(PORTAL_SSID);
    dns.start();   // answers every name with our IP, so phones notice they're behind a portal
    registerRoutes();
    server.begin();
    Serial.printf("WiFi setup: join \"%s\" and open http://%s/\n", PORTAL_SSID, PORTAL_IP.toString().c_str());
    showPortalOpen();

    uint32_t idleSince = millis();
    while (true) {
      animate();
      // Phones can drop off for a moment while we scan, so give them time to come back.
      if (WiFi.softAPgetStationNum() > 0) idleSince = millis();

      if (requested.exchange(false)) {
        handleRequest();
        idleSince = millis();
      } else if (savedSsid.length() > 0 && millis() - idleSince > WIFI_RETRY_INTERVAL_MS) {
        retrySaved();
        idleSince = millis();
      }
    }
  }

  // After a power cut the router may just be slower to boot than we are.
  void retrySaved() {
    radioBusy = true;
    if (join(savedSsid, savedPass, WIFI_RETRY_TIMEOUT_MS,
             []() { return WiFi.softAPgetStationNum() > 0; })) {
      restart();
    }
    radioBusy = false;
  }

  void handleRequest() {
    radioBusy = true;
    showStatus("CONNECTING", CRGB::Blue);
    animateFor(300);   // let the HTTP response out before the radio changes channel
    while (WiFi.scanComplete() == WIFI_SCAN_RUNNING) animate();

    Serial.printf("Trying WiFi \"%s\"\n", reqSsid.c_str());
    if (join(reqSsid, reqPass, WIFI_REQUEST_TIMEOUT_MS,
             [this]() { return failures >= 2 || lastReason == WIFI_REASON_AUTH_FAIL; })) {
      saveCredentials(reqSsid, reqPass);
      joinedIp = WiFi.localIP().toString();
      state = State::Connected;
      Serial.printf("Joined, address %s. Restarting.\n", joinedIp.c_str());
      showStatus(joinedIp, CRGB::Green);
      animateFor(PORTAL_SUCCESS_LINGER_MS);   // time for the page to pick up the address
      restart();
    }

    failMessage = describeFailure();
    Serial.println(failMessage);
    state = State::Failed;
    radioBusy = false;
    showPortalOpen();
  }

  void restart() {
    FastLED.clear(true);
    ESP.restart();
  }

  // ---- HTTP (async_tcp task) ----

  void registerRoutes() {
    server.on("/", HTTP_GET, [](AsyncWebServerRequest *request) {
      request->send(200, "text/html", portalPage);
    });
    server.on("/api/wifi/scan", HTTP_GET, [this](AsyncWebServerRequest *request) {
      request->send(200, "application/json", scanJson(request->hasParam("fresh")));
    });
    server.on("/api/wifi/status", HTTP_GET, [this](AsyncWebServerRequest *request) {
      request->send(200, "application/json", statusJson());
    });
    server.on("/api/wifi/connect", HTTP_POST, [this](AsyncWebServerRequest *request) {
      handleConnectPost(request);
    });
    // Phones probe for internet access with various URLs; a redirect makes them show the page.
    server.onNotFound([](AsyncWebServerRequest *request) {
      request->redirect("http://" + PORTAL_IP.toString() + "/");
    });
  }

  // "busy" = ask again for a fresh scan, "scanning" = poll for the result, "done" = here it is.
  String scanJson(bool fresh) {
    if (radioBusy) return "{\"state\":\"busy\"}";
    int n = WiFi.scanComplete();
    if (n != WIFI_SCAN_RUNNING && (fresh || n == WIFI_SCAN_FAILED)) {
      n = WiFi.scanNetworks(true);
      if (n == WIFI_SCAN_FAILED) return "{\"state\":\"busy\"}";
    }
    if (n < 0) return "{\"state\":\"scanning\"}";

    String json = "{\"state\":\"done\",\"networks\":[";
    bool first = true;
    for (int i = 0; i < n; i++) {
      String ssid = WiFi.SSID(i);
      if (ssid.length() == 0) continue;   // hidden
      if (!first) json += ',';
      first = false;
      json += "{\"ssid\":\"" + jsonEscape(ssid) + "\",\"rssi\":" + String(WiFi.RSSI(i)) +
              ",\"secure\":" + (WiFi.encryptionType(i) == WIFI_AUTH_OPEN ? "false" : "true") + "}";
    }
    return json + "]}";
  }

  String statusJson() {
    switch (state.load()) {
      case State::Connecting: return "{\"state\":\"connecting\"}";
      case State::Failed:     return "{\"state\":\"failed\",\"message\":\"" + jsonEscape(failMessage) + "\"}";
      case State::Connected:  return "{\"state\":\"connected\",\"ip\":\"" + joinedIp + "\"}";
      default:                return "{\"state\":\"idle\"}";
    }
  }

  void handleConnectPost(AsyncWebServerRequest *request) {
    State s = state;
    if (s == State::Connecting || s == State::Connected) {
      request->send(409, "text/plain", "Already connecting.");
      return;
    }
    String ssid = request->hasParam("ssid", true)     ? request->getParam("ssid", true)->value()     : String();
    String pass = request->hasParam("password", true) ? request->getParam("password", true)->value() : String();
    if (ssid.length() == 0 || ssid.length() > 32) {
      request->send(400, "text/plain", "The network name must be 1 to 32 characters.");
      return;
    }
    if (pass.length() != 0 && (pass.length() < 8 || pass.length() > 64)) {
      request->send(400, "text/plain", "WiFi passwords are 8 to 64 characters.");
      return;
    }
    reqSsid = ssid;
    reqPass = pass;
    state = State::Connecting;
    requested = true;
    request->send(202, "text/plain", "Connecting.");
  }

  static String jsonEscape(const String& in) {
    String out;
    for (size_t i = 0; i < in.length(); i++) {
      char c = in[i];
      if (c == '"' || c == '\\') {
        out += '\\';
        out += c;
      } else if ((uint8_t)c < 0x20) {
        char buf[7];
        snprintf(buf, sizeof(buf), "\\u%04x", c);
        out += buf;
      } else {
        out += c;
      }
    }
    return out;
  }

  // ---- Matrix: WiFi symbol on the top half, scrolling text on the bottom ----

  void showPortalOpen() {
    showStatus("JOIN WIFI: " PORTAL_SSID, CRGB::OrangeRed);
  }

  void showStatus(const String& text, CRGB color) {
    message = "   " + text;   // start off the right-hand edge
    iconColor = color;
    FastLED.clear();
    ScrollingMsg.SetFont(MatriseFontData);
    ScrollingMsg.Init(&leds, leds.Width(), ScrollingMsg.FontHeight() + 1, 0, 0);
    ScrollingMsg.SetScrollDirection(SCROLL_LEFT);
    ScrollingMsg.SetTextColrOptions(COLR_RGB | COLR_SINGLE, 0xff, 0xff, 0xff);
    restartText();
  }

  void restartText() {
    ScrollingMsg.SetText((unsigned char *)message.c_str(), message.length());
  }

  // Draws one frame. The delay also paces the loops that call this.
  void animate() {
    if (ScrollingMsg.UpdateText() == -1) restartText();
    drawIcon();
    FastLED.show();
    delay(WIFI_FRAME_MS);
  }

  void animateFor(uint32_t ms) {
    uint32_t start = millis();
    while (millis() - start < ms) animate();
  }

  void drawIcon() {
    uint8_t lit = (millis() / 400) % 5;   // grows outwards, then holds for a beat
    CRGB dim = iconColor;
    dim.nscale8(40);
    for (uint8_t row = 0; row < 8; row++) {
      for (uint8_t x = 0; x < MATRIX_WIDTH; x++) {
        char part = WIFI_ICON[row][x];
        if (part == '.') continue;
        leds(x, MATRIX_HEIGHT - 1 - row) = (part - '0' <= lit) ? iconColor : dim;
      }
    }
  }
};
