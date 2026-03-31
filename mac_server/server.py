import json
import os
from datetime import datetime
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
FORWARD_TIMEOUT_SECONDS = float(os.getenv("FORWARD_TIMEOUT_SECONDS", "2.5"))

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


def forward_to_receiver(message: str):
    if not RECEIVER_URL:
        return {"forwarded": False, "reason": "RECEIVER_URL not set"}

    try:
        response = requests.post(
            RECEIVER_URL,
            json={"message": message},
            timeout=FORWARD_TIMEOUT_SECONDS,
        )
        return {
            "forwarded": response.ok,
            "status_code": response.status_code,
            "response": response.text,
        }
    except Exception as exc:  # pylint: disable=broad-except
        return {"forwarded": False, "error": str(exc)}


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
    forward_result = forward_to_receiver(message)

    return (
        jsonify(
            {
                "status": "ok",
                "id": row_id,
                "stored": True,
                "forward": forward_result,
            }
        ),
        200,
    )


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
