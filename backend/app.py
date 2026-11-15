from flask import Flask, jsonify, request
from collections import deque
from threading import Lock
import time

from arduino import (
    start_serial_reader,
    get_latest_reading,
    send_thresholds_to_hardware
)

app = Flask(__name__)

thresholds = {
    "emg_on": 0.70,
    "emg_off": 0.60,

    "angle_on": 30.0,
    "angle_off": 25.0,

    "gyro_on": 1.5,
    "gyro_off": 1.0,

    "accel_on": 1.5,
    "accel_off": 0.8,

    "temp_on": 23.0
}

threshold_lock = Lock()

history = deque(maxlen=60)
last_history_timestamp = None


def validate_thresholds(data):
    required = list(thresholds.keys())

    if not isinstance(data, dict):
        return False, "Invalid request body."

    for key in required:
        if key not in data:
            return False, f"Missing threshold: {key}"

        try:
            value = float(data[key])
        except (TypeError, ValueError):
            return False, f"{key} must be numeric."

        if not (value == value and abs(value) != float("inf")):
            return False, f"{key} must be finite."

        if value < 0 or value > 200:
            return False, f"{key} must be between 0 and 200."

    if float(data["emg_on"]) <= float(data["emg_off"]):
        return False, "EMG activation threshold must exceed reset threshold."

    if float(data["angle_on"]) <= float(data["angle_off"]):
        return False, "Angle activation threshold must exceed reset threshold."

    if float(data["gyro_on"]) <= float(data["gyro_off"]):
        return False, "Gyroscope activation threshold must exceed reset threshold."

    if float(data["accel_on"]) <= float(data["accel_off"]):
        return False, "Acceleration activation threshold must exceed reset threshold."

    if float(data["emg_on"]) > 3.3:
        return False, "EMG threshold cannot exceed 3.3 V."

    if float(data["angle_on"]) > 180:
        return False, "Angle threshold cannot exceed 180 degrees."

    if float(data["temp_on"]) < -20 or float(data["temp_on"]) > 80:
        return False, "Temperature threshold must be between -20 and 80 °C."

    return True, None


@app.route("/")
def home():
    return app.send_static_file("index.html")


@app.route("/api/data", methods=["GET"])
def api_data():
    global last_history_timestamp

    reading = get_latest_reading()

    timestamp = reading.get("timestamp")

    if timestamp and timestamp != last_history_timestamp:
        if reading.get("emg") is not None:
            history.append({
                "timestamp": timestamp,
                "emg": reading["emg"],
                "flags": reading.get("flags", {}).copy()
            })

        last_history_timestamp = timestamp

    with threshold_lock:
        current_thresholds = thresholds.copy()

    return jsonify({
        "readings": reading,
        "thresholds": current_thresholds,
        "history": list(history)
    })


@app.route("/api/thresholds", methods=["POST"])
def update_thresholds():
    data = request.get_json(silent=True)

    valid, error = validate_thresholds(data)

    if not valid:
        return jsonify({
            "success": False,
            "error": error
        }), 400

    new_values = {
        key: float(data[key])
        for key in thresholds
    }

    # Do not update the server's saved thresholds yet.
    # First require confirmation from the physical hardware.
    success, message = send_thresholds_to_hardware(
        new_values,
        timeout=10
    )

    if not success:
        return jsonify({
            "success": False,
            "error": message
        }), 503

    with threshold_lock:
        thresholds.update(new_values)

    return jsonify({
        "success": True,
        "message": message,
        "thresholds": new_values
    })


@app.route("/api/status", methods=["GET"])
def api_status():
    reading = get_latest_reading()

    return jsonify({
        "connected": reading["connected"],
        "ble_connected": reading["ble_connected"],
        "imu_connected": reading["imu_connected"]
    })


if __name__ == "__main__":
    start_serial_reader()

    app.run(
        host="127.0.0.1",
        port=5000,
        debug=False,
        use_reloader=False,
        threaded=True
    )