import json
import os
import random
import shutil
import subprocess
import threading
from datetime import datetime
from time import time
from typing import Optional

import mysql.connector
import requests
from dotenv import load_dotenv
from flask import Flask, jsonify, request

load_dotenv()

DB_HOST = os.getenv("DB_HOST", "127.0.0.1")
DB_PORT = int(os.getenv("DB_PORT", "3306"))
DB_USER = os.getenv("DB_USER", "root")
DB_PASSWORD = os.getenv("DB_PASSWORD", "6526560")
DB_NAME = os.getenv("DB_NAME", "iot_bridge")

SERVER_HOST = os.getenv("SERVER_HOST", "0.0.0.0")
SERVER_PORT = int(os.getenv("SERVER_PORT", "5000"))

RECEIVER_URL = os.getenv("RECEIVER_URL", "").strip()
RECEIVER_URLS_RAW = os.getenv("RECEIVER_URLS", "").strip()
FORWARD_TIMEOUT_SECONDS = float(os.getenv("FORWARD_TIMEOUT_SECONDS", "2.5"))
TEST_RANDOM_RESPONSES = os.getenv("TEST_RANDOM_RESPONSES", "1") == "1"
BLUETOOTH_SPEAKER_NAME = os.getenv("BLUETOOTH_SPEAKER_NAME", "Baseus AeQur VO20").strip()
ENABLE_FAILED_TTS = os.getenv("ENABLE_FAILED_TTS", "1") == "1"
SPEAK_ON_INGEST = os.getenv("SPEAK_ON_INGEST", "0") == "1"
RECEIVER_REGISTRATION_TTL_SECONDS = int(os.getenv("RECEIVER_REGISTRATION_TTL_SECONDS", "900"))

dynamic_receiver_urls = {}
dynamic_receiver_lock = threading.Lock()

app = Flask(__name__)


@app.before_request
def log_request():
    print(f"{datetime.utcnow().isoformat()}Z {request.remote_addr} {request.method} {request.path}")


def db_connection(database: Optional[str] = None):
    return mysql.connector.connect(
        host=DB_HOST,
        port=DB_PORT,
        user=DB_USER,
        password=DB_PASSWORD,
        database=database,
        autocommit=True,
    )


def ensure_database_and_table() -> None:
    conn = db_connection(database=None)
    try:
        cur = conn.cursor()
        cur.execute(f"CREATE DATABASE IF NOT EXISTS {DB_NAME}")
        cur.close()
    finally:
        conn.close()

    conn = db_connection(database=DB_NAME)
    try:
        cur = conn.cursor()
        cur.execute(
            """
            CREATE TABLE IF NOT EXISTS received_messages (
              id BIGINT AUTO_INCREMENT PRIMARY KEY,
              sender VARCHAR(64) NOT NULL DEFAULT 'module1',
              message TEXT NOT NULL,
              source_ip VARCHAR(64) NOT NULL,
              created_at TIMESTAMP NOT NULL DEFAULT CURRENT_TIMESTAMP
            )
            """
        )
        cur.close()
    finally:
        conn.close()


def store_message(sender: str, message: str, source_ip: str) -> int:
    conn = db_connection(database=DB_NAME)
    try:
        cur = conn.cursor()
        cur.execute(
            "INSERT INTO received_messages(sender, message, source_ip) VALUES (%s, %s, %s)",
            (sender, message, source_ip),
        )
        inserted_id = cur.lastrowid
        cur.close()
        return int(inserted_id)
    finally:
        conn.close()


def get_receiver_urls():
    now = time()
    with dynamic_receiver_lock:
        expired = [
            url
            for url, last_seen in dynamic_receiver_urls.items()
            if now - last_seen > RECEIVER_REGISTRATION_TTL_SECONDS
        ]
        for url in expired:
            dynamic_receiver_urls.pop(url, None)

    urls = []
    if RECEIVER_URLS_RAW:
        urls.extend([item.strip() for item in RECEIVER_URLS_RAW.split(",") if item.strip()])
    if RECEIVER_URL and RECEIVER_URL not in urls:
        urls.append(RECEIVER_URL)

    with dynamic_receiver_lock:
        for url in dynamic_receiver_urls.keys():
            if url not in urls:
                urls.append(url)

    return urls


def register_receiver_url(url: str) -> None:
    if not url:
        return
    with dynamic_receiver_lock:
        dynamic_receiver_urls[url] = time()


def forward_to_receivers(payload: dict):
    receiver_urls = get_receiver_urls()
    if not receiver_urls:
        return {
            "forwarded": False,
            "reason": "No receiver configured",
            "targets": [],
        }

    results = []
    for url in receiver_urls:
        try:
            response = requests.post(
                url,
                json=payload,
                timeout=FORWARD_TIMEOUT_SECONDS,
            )
            results.append(
                {
                    "url": url,
                    "forwarded": response.ok,
                    "status_code": response.status_code,
                    "response": response.text,
                }
            )
        except Exception as exc:  # pylint: disable=broad-except
            results.append(
                {
                    "url": url,
                    "forwarded": False,
                    "error": str(exc),
                }
            )

    return {
        "forwarded": all(item.get("forwarded", False) for item in results),
        "targets": results,
    }


def random_transaction_response() -> dict:
    trcode = str(random.randint(1000000, 9999999))
    choices = [
        {"status": "200", "message": "Transaction Success", "trcode": trcode},
        {"status": "500", "message": "Transaction Failed", "trcode": trcode},
        {"status": "503", "message": "Connection Failed", "trcode": trcode},
    ]
    return random.choice(choices)


def speak_failed_transaction(payload: dict) -> dict:
    if not ENABLE_FAILED_TTS:
        return {"spoken": False, "reason": "TTS disabled"}

    message = str(payload.get("message", "Transaction Failed"))
    trcode = str(payload.get("trcode", "unknown"))
    speak_text = f"{message}. Transaction code {trcode}."

    switch_result = "not-attempted"
    switch_audio_source_bin = shutil.which("SwitchAudioSource")
    if BLUETOOTH_SPEAKER_NAME and switch_audio_source_bin:
        try:
            subprocess.run(
                [switch_audio_source_bin, "-s", BLUETOOTH_SPEAKER_NAME],
                check=False,
                capture_output=True,
                text=True,
                timeout=3,
            )
            switch_result = "attempted"
        except Exception as exc:  # pylint: disable=broad-except
            switch_result = f"switch-failed: {exc}"
    elif BLUETOOTH_SPEAKER_NAME:
        switch_result = "SwitchAudioSource not installed"

    try:
        subprocess.Popen(["say", speak_text])
        return {"spoken": True, "speaker": BLUETOOTH_SPEAKER_NAME, "switch": switch_result}
    except Exception as exc:  # pylint: disable=broad-except
        return {"spoken": False, "error": str(exc), "switch": switch_result}


@app.get("/health")
def health():
    return jsonify({"status": "ok", "time": datetime.utcnow().isoformat() + "Z"})


@app.post("/ingest")
def ingest():
    if not request.is_json:
        return jsonify({"error": "Expected JSON body"}), 400

    payload = request.get_json(silent=True) or {}
    message = str(payload.get("message", "")).strip()
    sender = str(payload.get("sender", "module1")).strip() or "module1"

    if not message:
        return jsonify({"error": "Missing message"}), 400

    source_ip = request.headers.get("X-Forwarded-For", request.remote_addr or "unknown")
    row_id = store_message(sender=sender, message=message, source_ip=source_ip)

    tx_payload = random_transaction_response() if TEST_RANDOM_RESPONSES else {
        "status": "200",
        "message": "Transaction Success",
        "trcode": str(row_id),
    }
    tx_payload["from_sender"] = message
    tx_payload["sender"] = sender

    forward_result = forward_to_receivers(tx_payload)
    speech_result = None
    if SPEAK_ON_INGEST and tx_payload.get("message") == "Transaction Failed":
        speech_result = speak_failed_transaction(tx_payload)

    return (
        jsonify(
            {
                "status": "ok",
                "id": row_id,
                "stored": True,
                "transaction": tx_payload,
                "forward": forward_result,
                "speech": speech_result,
            }
        ),
        200,
    )


@app.post("/speak")
def speak():
    if not request.is_json:
        return jsonify({"error": "Expected JSON body"}), 400

    payload = request.get_json(silent=True) or {}
    message = str(payload.get("message", "Transaction Failed")).strip() or "Transaction Failed"
    trcode = str(payload.get("trcode", "unknown")).strip() or "unknown"
    source = str(payload.get("source", "unknown")).strip() or "unknown"

    result = speak_failed_transaction({"message": message, "trcode": trcode})
    return jsonify({"status": "ok", "source": source, "speech": result}), 200


@app.post("/register_receiver")
def register_receiver():
    payload = request.get_json(silent=True) or {}

    raw_url = str(payload.get("url", "")).strip()
    if raw_url:
        url = raw_url
    else:
        remote_ip = request.headers.get("X-Forwarded-For", request.remote_addr or "")
        remote_ip = str(remote_ip).split(",")[0].strip()
        if not remote_ip:
            return jsonify({"error": "Unable to determine receiver IP"}), 400

        port = int(payload.get("port", 8080))
        path = str(payload.get("path", "/notify")).strip() or "/notify"
        if not path.startswith("/"):
            path = "/" + path
        url = f"http://{remote_ip}:{port}{path}"

    register_receiver_url(url)
    return jsonify({"status": "ok", "receiver_url": url, "all_receivers": get_receiver_urls()}), 200


@app.get("/latest")
def latest():
    conn = db_connection(database=DB_NAME)
    try:
        cur = conn.cursor(dictionary=True)
        cur.execute(
            """
            SELECT id, sender, message, source_ip, created_at
            FROM received_messages
            ORDER BY id DESC
            LIMIT 1
            """
        )
        row = cur.fetchone()
        cur.close()
    finally:
        conn.close()

    if not row:
        return jsonify({"status": "ok", "message": None}), 200

    if hasattr(row["created_at"], "isoformat"):
        row["created_at"] = row["created_at"].isoformat()

    return jsonify({"status": "ok", "message": row}), 200


if __name__ == "__main__":
    ensure_database_and_table()
    try:
        from waitress import serve

        print(f"Starting Waitress on {SERVER_HOST}:{SERVER_PORT}")
        serve(app, host=SERVER_HOST, port=SERVER_PORT)
    except ImportError:
        print("Waitress not installed, falling back to Flask development server")
        app.run(host=SERVER_HOST, port=SERVER_PORT)
