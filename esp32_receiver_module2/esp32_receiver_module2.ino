#if defined(ESP32)
#include <WiFi.h>
#include <WebServer.h>
using HttpServer = WebServer;
#elif defined(ESP8266)
#include <ESP8266WiFi.h>
#include <ESP8266WebServer.h>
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

#define SCREEN_WIDTH 128
#define SCREEN_HEIGHT 64
#define OLED_RESET -1

Adafruit_SSD1306 display(SCREEN_WIDTH, SCREEN_HEIGHT, &Wire, OLED_RESET);
HttpServer server(SERVER_PORT);

String latestMessage = "--";

String extractMessageFromJson(const String& body) {
  int keyPos = body.indexOf("\"message\"");
  if (keyPos < 0) return "";

  int colonPos = body.indexOf(':', keyPos);
  if (colonPos < 0) return "";

  int firstQuote = body.indexOf('"', colonPos + 1);
  if (firstQuote < 0) return "";

  int secondQuote = body.indexOf('"', firstQuote + 1);
  if (secondQuote < 0) return "";

  return body.substring(firstQuote + 1, secondQuote);
}

void drawScreen(const String& line1, const String& line2 = "") {
  display.clearDisplay();
  display.setTextColor(SSD1306_WHITE);
  display.setTextSize(1);
  display.setCursor(0, 0);
  display.println(line1);
  if (line2.length() > 0) {
    display.setCursor(0, 14);
    display.println(line2);
  }
  display.display();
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
  if (message.length() == 0) {
    server.send(400, "application/json", "{\"error\":\"Expected JSON key: message\"}");
    return;
  }

  latestMessage = message;
  drawScreen("Received:", latestMessage);

  server.send(200, "application/json", "{\"status\":\"ok\"}");
}

void setup() {
  Serial.begin(115200);
  delay(300);

  Wire.begin();
  if (!display.begin(SSD1306_SWITCHCAPVCC, 0x3C)) {
    Serial.println("OLED init failed");
  }

  drawScreen("Booting...");
  connectWiFi();

  drawScreen("Receiver Ready", WiFi.localIP().toString());
  delay(2000);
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
}
