# ESP32/ESP8266 <-> Mac IoT Bridge

This project implements a 3-part bridge:

1. Module 1 (sender) posts JSON to the Mac server every 3 seconds.
2. Mac server stores each message in MySQL.
3. Mac server forwards each message to Module 2 (OLED receiver) if `RECEIVER_URL` is set.

The sketches support both ESP32 and ESP8266, and this setup has been verified on ESP8266 NodeMCU boards.

## Architecture

- `esp32_sender_module1/esp32_sender_module1.ino`
  - Periodic sender (3s)
  - Uses raw `WiFiClient` HTTP POST to `/ingest`
- `esp32_receiver_module2/esp32_receiver_module2.ino`
  - HTTP listener on `:8080/notify`
  - Displays latest message on SSD1306 OLED
- `mac_server/server.py`
  - Flask app served by Waitress
  - Stores in MySQL table `received_messages`
  - Endpoints: `GET /health`, `POST /ingest`, `GET /latest`

## 1) Mac Server Setup

### Install dependencies

```bash
cd /Users/chamara/Projects/IOT/esp32listneingport/esp32-mac-iot-bridge/mac_server
python3 -m venv .venv
source .venv/bin/activate
pip install -r requirements.txt
```

### Configure `.env`

```bash
cp .env.example .env
```

Set values (example):

```env
DB_HOST=127.0.0.1
DB_PORT=3306
DB_USER=root
DB_PASSWORD=6526560
DB_NAME=iot_bridge

SERVER_HOST=0.0.0.0
SERVER_PORT=5050

RECEIVER_URL=http://192.168.8.173:8080/notify
FORWARD_TIMEOUT_SECONDS=2.5
```

### Start MySQL

```bash
brew services start mysql
```

### Run server

```bash
cd /Users/chamara/Projects/IOT/esp32listneingport/esp32-mac-iot-bridge/mac_server
source .venv/bin/activate
python server.py
```

Waitress should start on `0.0.0.0:5050`.

## 2) Flash Module 1 (Sender)

Set values in `esp32_sender_module1/esp32_sender_module1.ino`:

- `WIFI_SSID`
- `WIFI_PASS`
- `SERVER_HOST`
- `SERVER_PORT`
- `SERVER_URL`

Compile and upload (ESP8266 NodeMCU v2):

```bash
cd /Users/chamara/Projects/IOT/esp32listneingport/esp32-mac-iot-bridge
PORT=$(ls /dev/cu.* 2>/dev/null | grep -Ei 'usbserial|wch|SLAB|ACM|usbmodem' | head -n 1)
arduino-cli compile --fqbn esp8266:esp8266:nodemcuv2 esp32_sender_module1
arduino-cli upload -p "$PORT" --fqbn esp8266:esp8266:nodemcuv2 esp32_sender_module1
```

## 3) Flash Module 2 (Receiver + OLED)

Set Wi-Fi values in `esp32_receiver_module2/esp32_receiver_module2.ino`.

Compile and upload (ESP8266 NodeMCU v2):

```bash
cd /Users/chamara/Projects/IOT/esp32listneingport/esp32-mac-iot-bridge
PORT=$(ls /dev/cu.* 2>/dev/null | grep -Ei 'usbserial|wch|SLAB|ACM|usbmodem' | head -n 1)
arduino-cli compile --fqbn esp8266:esp8266:nodemcuv2 esp32_receiver_module2
arduino-cli upload -p "$PORT" --fqbn esp8266:esp8266:nodemcuv2 esp32_receiver_module2
```

Receiver listens on:

- `POST http://<receiver-ip>:8080/notify`

Expected body:

```json
{"message":"text to display"}
```

## 4) Verify End-to-End

### Check server health

```bash
curl -s http://127.0.0.1:5050/health
```

### Send manual test through server (store + forward)

```bash
curl -s -X POST http://127.0.0.1:5050/ingest \
  -H "Content-Type: application/json" \
  -d '{"sender":"bridge-check","message":"hello-display"}'
```

### Watch latest DB row

```bash
curl -s http://127.0.0.1:5050/latest
```

## 5) Network Notes

- Mac, sender, and receiver must be on the same Wi-Fi network.
- `SERVER_URL` in sender must use Mac LAN IP, not `127.0.0.1`.
- Find Mac LAN IP:

```bash
ipconfig getifaddr en0
```

## 6) Cable Limitation (One Data Cable)

If you only have one micro-USB data cable:

- Flash and monitor one module at a time.
- Keep the other module on power-only cable for normal operation.
- Verify flow from the Mac side using `/latest` and `/ingest` responses.

## 7) Current Role Mapping

- Module 1 = sender
- Module 2 = OLED receiver/listener
