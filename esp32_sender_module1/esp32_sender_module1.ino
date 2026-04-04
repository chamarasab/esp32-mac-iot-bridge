#if defined(ESP32)
#include <WiFi.h>
#include <HTTPClient.h>
#elif defined(ESP8266)
#include <ESP8266WiFi.h>
#include <ESP8266HTTPClient.h>
#else
#error "This sketch supports only ESP32 or ESP8266 boards."
#endif

#include <LiquidCrystal.h>

// 1602A direct 4-bit wiring (no I2C backpack):
// RS->D2, E->D1, D4->D5, D5->D6, D6->D7, D7->D0
const uint8_t LCD_RS = D2;
const uint8_t LCD_EN = D1;
const uint8_t LCD_D4 = D5;
const uint8_t LCD_D5 = D6;
const uint8_t LCD_D6 = D7;
const uint8_t LCD_D7 = D0;
LiquidCrystal lcd(LCD_RS, LCD_EN, LCD_D4, LCD_D5, LCD_D6, LCD_D7);

// Module 2: sender (every 3 seconds)
const char* WIFI_SSID = "Dialog";
const char* WIFI_PASS = "1B3BB4e1";

// MacBook server endpoint.
// Prefer hostname (DHCP changes safe), fallback to known IP if DNS/mDNS fails.
const char* SERVER_HOSTNAME = "MacBookAir.local";
const char* SERVER_FALLBACK_IP = "192.168.8.134";
const uint16_t SERVER_PORT = 5050;
const char* SERVER_PATH = "/ingest";

const unsigned long SEND_INTERVAL_MS = 5000;
unsigned long lastSend = 0;
unsigned long counter = 0;

const char* TEST_TAGS[] = {
  "AUTH",
  "PAY",
  "SYNC",
  "PING",
  "CHECK"
};
const size_t TEST_TAG_COUNT = sizeof(TEST_TAGS) / sizeof(TEST_TAGS[0]);

String lcdLine1 = "Booting...";
String lcdLine2 = "Waiting...";

IPAddress resolvedServerIp;
bool hasResolvedServerIp = false;

String buildRandomSenderMessage() {
  size_t tagIndex = (size_t)random(TEST_TAG_COUNT);
  unsigned long nonce = (unsigned long)random(1000, 9999);
  return "M1 " + String(TEST_TAGS[tagIndex]) + " #" + String(counter++) + " N" + String(nonce);
}

bool resolveServerIp() {
  IPAddress ip;

  if (WiFi.hostByName(SERVER_HOSTNAME, ip)) {
    resolvedServerIp = ip;
    hasResolvedServerIp = true;
    Serial.print("Server resolved by hostname: ");
    Serial.println(resolvedServerIp);
    return true;
  }

  if (WiFi.hostByName(SERVER_FALLBACK_IP, ip)) {
    resolvedServerIp = ip;
    hasResolvedServerIp = true;
    Serial.print("Server resolved by fallback IP: ");
    Serial.println(resolvedServerIp);
    return true;
  }

  hasResolvedServerIp = false;
  Serial.println("Server resolve failed");
  return false;
}

void updateLcd(const String& line1, const String& line2) {
  lcd.clear();
  lcd.setCursor(0, 0);
  lcd.print(line1.substring(0, 16));
  lcd.setCursor(0, 1);
  lcd.print(line2.substring(0, 16));
}

void lcdSelfTest() {
  lcd.begin(16, 2);
  updateLcd("Sender LCD Test", "Starting...");
  delay(1000);
  updateLcd("Line1: OK", "Line2: OK");
  delay(1000);
  updateLcd("WiFi + HTTP", "Diag Ready");
  delay(1000);
}

void connectWiFi() {
  WiFi.mode(WIFI_STA);
  WiFi.begin(WIFI_SSID, WIFI_PASS);

  updateLcd("Wi-Fi", "Connecting...");

  Serial.print("Connecting to Wi-Fi");
  while (WiFi.status() != WL_CONNECTED) {
    delay(500);
    Serial.print(".");
  }
  Serial.println();
  Serial.println("Wi-Fi connected");
  Serial.print("Sender IP: ");
  Serial.println(WiFi.localIP());
  Serial.print("Gateway: ");
  Serial.println(WiFi.gatewayIP());
  Serial.print("DNS: ");
  Serial.println(WiFi.dnsIP());

  lcdLine1 = "WiFi OK";
  lcdLine2 = WiFi.localIP().toString();
  updateLcd(lcdLine1, lcdLine2);

  if (resolveServerIp()) {
    updateLcd("Server IP", resolvedServerIp.toString());
    delay(1000);
  } else {
    updateLcd("Server Resolve", "Failed");
    delay(1000);
  }
}

void postMessage() {
  if (WiFi.status() != WL_CONNECTED) {
    Serial.println("Wi-Fi disconnected, reconnecting...");
    lcdLine1 = "WiFi Lost";
    lcdLine2 = "Reconnecting";
    updateLcd(lcdLine1, lcdLine2);
    connectWiFi();
    return;
  }

  Serial.print("Sending at ms: ");
  Serial.println(millis());

  if (!hasResolvedServerIp && !resolveServerIp()) {
    lcdLine1 = "Server Resolve";
    lcdLine2 = "Failed";
    updateLcd(lcdLine1, lcdLine2);
    return;
  }

  WiFiClient client;
  if (!client.connect(resolvedServerIp, SERVER_PORT)) {
    Serial.println("TCP connect failed to Mac server");
    lcdLine1 = "TCP Connect Fail";
    lcdLine2 = resolvedServerIp.toString();
    updateLcd(lcdLine1, lcdLine2);
    hasResolvedServerIp = false;
    client.stop();
    return;
  }

  String message = buildRandomSenderMessage();
  String payload = "{\"sender\":\"module2\",\"message\":\"" + message + "\"}";

  lcdLine1 = "Sending req...";
  lcdLine2 = "pkt " + String(counter - 1);
  updateLcd(lcdLine1, lcdLine2);

  client.print("POST ");
  client.print(SERVER_PATH);
  client.print(" HTTP/1.1\r\n");
  client.print("Host: ");
  client.print(SERVER_HOSTNAME);
  client.print(":");
  client.print(SERVER_PORT);
  client.print("\r\n");
  client.print("User-Agent: esp-module1\r\n");
  client.print("Connection: close\r\n");
  client.print("Content-Type: application/json\r\n");
  client.print("Content-Length: ");
  client.print(payload.length());
  client.print("\r\n\r\n");
  client.print(payload);

  unsigned long start = millis();
  while (!client.available() && millis() - start < 5000) {
    delay(10);
  }

  if (!client.available()) {
    Serial.println("No HTTP response (timeout)");
    lcdLine1 = "HTTP Timeout";
    lcdLine2 = "No response";
    updateLcd(lcdLine1, lcdLine2);
    client.stop();
    return;
  }

  String statusLine = client.readStringUntil('\n');
  statusLine.trim();
  Serial.print("HTTP: ");
  Serial.println(statusLine);

  lcdLine1 = "HTTP Reply";
  lcdLine2 = statusLine;
  updateLcd(lcdLine1, lcdLine2);

  String response = "";
  while (client.available()) {
    response += client.readStringUntil('\n');
  }
  response.trim();
  Serial.print("Response: ");
  Serial.println(response);

  client.stop();
}

void setup() {
  Serial.begin(115200);
  delay(300);
  randomSeed(micros());
  lcdSelfTest();
  connectWiFi();
}

void loop() {
  unsigned long now = millis();
  if (now - lastSend >= SEND_INTERVAL_MS) {
    lastSend = now;
    postMessage();
  }
}
