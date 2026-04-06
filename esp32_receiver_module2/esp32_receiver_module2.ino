#if defined(ESP32)
#include <WiFi.h>
#include <WebServer.h>
#include <HTTPClient.h>
using HttpServer = WebServer;
#elif defined(ESP8266)
#include <ESP8266WiFi.h>
#include <ESP8266WebServer.h>
#include <ESP8266HTTPClient.h>
using HttpServer = ESP8266WebServer;
#else
#error "This sketch supports only ESP32 or ESP8266 boards."
#endif
#include <Wire.h>
#include <Adafruit_GFX.h>
#include <Adafruit_SSD1306.h>

// Module 2: listener + OLED display
const char* WIFI_SSID = "Dialog";
const char* WIFI_PASS = "1B3BB4e1";

const int SERVER_PORT = 8080;
const char* ENDPOINT = "/notify";

// Mac server discovery for receiver registration.
const char* SERVER_HOSTNAME = "MacBookAir.local";
const char* SERVER_FALLBACK_IP = "192.168.8.134";
const uint16_t SERVER_API_PORT = 5050;
const char* REGISTER_PATH = "/register_receiver";

// Local buzzer for failed-transaction alert.
const uint8_t BUZZER_PIN = D5;

#define SCREEN_WIDTH 128
#define SCREEN_HEIGHT 64
#define OLED_RESET -1

Adafruit_SSD1306 display(SCREEN_WIDTH, SCREEN_HEIGHT, &Wire, OLED_RESET);
HttpServer server(SERVER_PORT);

String latestMessage = "--";
IPAddress serverIp;
bool hasServerIp = false;
unsigned long lastRegisterAttemptMs = 0;

String extractJsonString(const String& body, const String& key) {
  String token = "\"" + key + "\"";
  int keyPos = body.indexOf(token);
  if (keyPos < 0) return "";

  int colonPos = body.indexOf(':', keyPos);
  if (colonPos < 0) return "";

  int firstQuote = body.indexOf('"', colonPos + 1);
  if (firstQuote < 0) return "";

  int secondQuote = body.indexOf('"', firstQuote + 1);
  if (secondQuote < 0) return "";

  return body.substring(firstQuote + 1, secondQuote);
}

String extractMessageFromJson(const String& body) {
  return extractJsonString(body, "message");
}

String trimTo(const String& text, size_t maxChars) {
  if (text.length() <= maxChars) {
    return text;
  }
  if (maxChars <= 3) {
    return text.substring(0, maxChars);
  }
  return text.substring(0, maxChars - 3) + "...";
}

void beepFailedAlert() {
  const uint16_t toneHz = 2200;
  const uint16_t onMs = 140;
  const uint16_t offMs = 90;

  for (uint8_t i = 0; i < 3; i++) {
    tone(BUZZER_PIN, toneHz);
    delay(onMs);
    noTone(BUZZER_PIN);
    delay(offMs);
  }
}

void beepConnectionAlert() {
  const uint16_t toneHz = 1800;
  const uint16_t onMs = 160;
  tone(BUZZER_PIN, toneHz);
  delay(onMs);
  noTone(BUZZER_PIN);
}

void drawScreen(const String& line1, const String& line2 = "", const String& line3 = "") {
  display.clearDisplay();
  display.setTextColor(SSD1306_WHITE);
  display.setTextSize(1);
  // Keep first row in top band, move the rest well below color split for readability.
  display.setCursor(0, 2);
  display.println(line1);
  if (line2.length() > 0) {
    display.setCursor(0, 24);
    display.println(line2);
  }
  if (line3.length() > 0) {
    display.setCursor(0, 40);
    display.println(line3);
  }
  display.display();
}

bool resolveServerIp() {
  IPAddress ip;

  if (WiFi.hostByName(SERVER_HOSTNAME, ip)) {
    serverIp = ip;
    hasServerIp = true;
    Serial.print("Mac server via hostname: ");
    Serial.println(serverIp);
    return true;
  }

  if (WiFi.hostByName(SERVER_FALLBACK_IP, ip)) {
    serverIp = ip;
    hasServerIp = true;
    Serial.print("Mac server via fallback: ");
    Serial.println(serverIp);
    return true;
  }

  hasServerIp = false;
  Serial.println("Mac server resolve failed");
  return false;
}

void registerToMacServer() {
  lastRegisterAttemptMs = millis();

  if (!hasServerIp && !resolveServerIp()) {
    return;
  }

  WiFiClient client;
  HTTPClient http;
  String url = "http://" + serverIp.toString() + ":" + String(SERVER_API_PORT) + REGISTER_PATH;
  if (!http.begin(client, url)) {
    Serial.println("Register begin failed");
    hasServerIp = false;
    return;
  }

  http.addHeader("Content-Type", "application/json");
  String payload = "{\"port\":" + String(SERVER_PORT) + ",\"path\":\"" + String(ENDPOINT) + "\",\"name\":\"receiver_module2\"}";
  int code = http.POST(payload);
  Serial.print("Register HTTP code: ");
  Serial.println(code);
  http.end();

  if (code < 200 || code >= 300) {
    hasServerIp = false;
  }
}

void connectWiFi() {
  WiFi.mode(WIFI_STA);
  WiFi.begin(WIFI_SSID, WIFI_PASS);

  Serial.print("Connecting to Wi-Fi");
  while (WiFi.status() != WL_CONNECTED) {
    delay(500);
    Serial.print(".");
  }
  Serial.println();
  Serial.print("Receiver IP: ");
  Serial.println(WiFi.localIP());
}

void handleNotify() {
  if (server.method() != HTTP_POST) {
    server.send(405, "application/json", "{\"error\":\"Use POST\"}");
    return;
  }

  if (!server.hasArg("plain")) {
    server.send(400, "application/json", "{\"error\":\"Missing JSON body\"}");
    return;
  }

  String body = server.arg("plain");
  String message = extractMessageFromJson(body);
  String status = extractJsonString(body, "status");
  String trcode = extractJsonString(body, "trcode");
  if (message.length() == 0) {
    server.send(400, "application/json", "{\"error\":\"Expected JSON key: message\"}");
    return;
  }

  latestMessage = message;
  String line1 = trimTo(message, 21);
  String line2 = trimTo("Status: " + (status.length() ? status : "-"), 21);
  String line3 = trimTo("TrCode: " + (trcode.length() ? trcode : "-"), 21);
  drawScreen(line1, line2, line3);

  if (message == "Transaction Failed") {
    beepFailedAlert();
  } else if (message == "Connection Failed") {
    beepConnectionAlert();
  }

  String response = "{\"status\":\"ok\",\"shown\":\"" + latestMessage + "\"}";
  server.send(200, "application/json", response);
}

void setup() {
  Serial.begin(115200);
  delay(300);

  pinMode(BUZZER_PIN, OUTPUT);
  digitalWrite(BUZZER_PIN, LOW);

  Wire.begin();
  if (!display.begin(SSD1306_SWITCHCAPVCC, 0x3C)) {
    Serial.println("OLED init failed");
  }

  drawScreen("Booting...");
  connectWiFi();

  drawScreen("Receiver Ready", WiFi.localIP().toString());
  delay(2000);
  registerToMacServer();
  drawScreen("Waiting...", latestMessage);

  server.on(ENDPOINT, HTTP_POST, handleNotify);
  server.begin();

  Serial.print("Listening on http://");
  Serial.print(WiFi.localIP());
  Serial.print(":");
  Serial.print(SERVER_PORT);
  Serial.println(ENDPOINT);
}

void loop() {
  server.handleClient();

  if (WiFi.status() == WL_CONNECTED && millis() - lastRegisterAttemptMs > 60000UL) {
    registerToMacServer();
  }
}
