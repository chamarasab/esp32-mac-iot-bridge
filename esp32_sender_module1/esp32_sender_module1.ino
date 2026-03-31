#if defined(ESP32)
#include <WiFi.h>
#include <HTTPClient.h>
#elif defined(ESP8266)
#include <ESP8266WiFi.h>
#include <ESP8266HTTPClient.h>
#else
#error "This sketch supports only ESP32 or ESP8266 boards."
#endif

// Module 1: sender (every 3 seconds)
const char* WIFI_SSID = "Dialog";
const char* WIFI_PASS = "1B3BB4e1";

// MacBook server endpoint
const char* SERVER_URL = "http://192.168.8.134:5050/ingest";
const char* SERVER_HOST = "192.168.8.134";
const uint16_t SERVER_PORT = 5050;

const unsigned long SEND_INTERVAL_MS = 3000;
unsigned long lastSend = 0;
unsigned long counter = 0;

void connectWiFi() {
  WiFi.mode(WIFI_STA);
  WiFi.begin(WIFI_SSID, WIFI_PASS);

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
}

void postMessage() {
  if (WiFi.status() != WL_CONNECTED) {
    Serial.println("Wi-Fi disconnected, reconnecting...");
    connectWiFi();
    return;
  }

  Serial.print("Sending at ms: ");
  Serial.println(millis());

  WiFiClient client;
  if (!client.connect(SERVER_HOST, SERVER_PORT)) {
    Serial.println("TCP connect failed to Mac server");
    client.stop();
    return;
  }

  String message = "M1 packet #" + String(counter++) + " @" + String(millis());
  String payload = "{\"sender\":\"module1\",\"message\":\"" + message + "\"}";

  client.print("POST /ingest HTTP/1.1\r\n");
  client.print("Host: ");
  client.print(SERVER_HOST);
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
    client.stop();
    return;
  }

  String statusLine = client.readStringUntil('\n');
  statusLine.trim();
  Serial.print("HTTP: ");
  Serial.println(statusLine);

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
  connectWiFi();
}

void loop() {
  unsigned long now = millis();
  if (now - lastSend >= SEND_INTERVAL_MS) {
    lastSend = now;
    postMessage();
  }
}
