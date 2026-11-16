
from flask import Flask, jsonify, request, render_template
from collections import deque
from threading import Lock
import math
import os
import time

from arduino import (
    start_serial_reader,
    get_latest_reading,
    send_thresholds_to_hardware
)


# --------------------------------------------------
# FLASK CONFIGURATION
# --------------------------------------------------

BASE_DIR = os.path.dirname(os.path.abspath(__file__))
FRONTEND_DIR = os.path.abspath(
    os.path.join(BASE_DIR, "../frontend")
)

app = Flask(
    __name__,
    template_folder=FRONTEND_DIR,
    static_folder=FRONTEND_DIR,
    static_url_path="/static"
)


# --------------------------------------------------
# THRESHOLD DEFAULTS
# --------------------------------------------------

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


# --------------------------------------------------
# HISTORY
# --------------------------------------------------

history = deque(maxlen=60)
history_lock = Lock()
last_history_sample_id = None


# --------------------------------------------------
# HOMEPAGE
# --------------------------------------------------

@app.route("/")
def index():
    return render_template("index.html")


# --------------------------------------------------
# THRESHOLD VALIDATION
# --------------------------------------------------

def validate_thresholds(data):

    required_keys = [
        "emg_on",
        "emg_off",
        "angle_on",
        "angle_off",
        "gyro_on",
        "gyro_off",
        "accel_on",
        "accel_off",
        "temp_on"
    ]

    if not isinstance(data, dict):
        return False, "Request must contain a JSON object."

    for key in required_keys:

        if key not in data:
            return False, f"Missing threshold: {key}"

        try:
            value = float(data[key])
        except (TypeError, ValueError):
            return False, f"Invalid numeric value for {key}"

        if not math.isfinite(value):
            return False, f"{key} must be a finite number."

        if value < 0 or value > 200:
            return False, f"{key} must be between 0 and 200."

    values = {
        key: float(data[key])
        for key in required_keys
    }

    if values["emg_on"] <= values["emg_off"]:
        return False, "EMG ON must be greater than EMG OFF."

    if values["angle_on"] <= values["angle_off"]:
        return False, "Angle ON must be greater than Angle OFF."

    if values["gyro_on"] <= values["gyro_off"]:
        return False, "Gyro ON must be greater than Gyro OFF."

    if values["accel_on"] <= values["accel_off"]:
        return False, "Acceleration ON must be greater than Acceleration OFF."

    if values["emg_on"] > 3.3:
        return False, "EMG ON cannot exceed 3.3 V."

    if values["angle_on"] > 180:
        return False, "Angle ON cannot exceed 180 degrees."

    if values["temp_on"] < -20 or values["temp_on"] > 80:
        return False, "Temperature ON must be between -20 and 80 °C."

    return True, values


# --------------------------------------------------
# SENSOR DATA API
# --------------------------------------------------

@app.route("/api/data", methods=["GET"])
def api_data():

    global last_history_sample_id

    readings = get_latest_reading()

    if not isinstance(readings, dict):
        readings = {}

    if not readings.get("timestamp"):
        readings["timestamp"] = time.time()

    sample_id = readings.get("sample_id")

    # Only record a history entry when a genuinely new Arduino sample arrives.
    with history_lock:

        if sample_id is not None and sample_id != last_history_sample_id:

            history.append({
                "sample_id": sample_id,
                "timestamp": readings.get("timestamp"),
                "emg": readings.get("emg"),
                "angle": readings.get("angle"),
                "gyro": readings.get("gyro"),
                "accel": readings.get("accel"),
                "temperature": readings.get("temperature"),
                "flags": dict(readings.get("flags") or {})
            })

            last_history_sample_id = sample_id

        history_copy = list(history)

    response = jsonify({
        "readings": readings,
        "thresholds": thresholds.copy(),
        "history": history_copy
    })

    response.headers["Cache-Control"] = "no-store, no-cache, must-revalidate"
    response.headers["Pragma"] = "no-cache"

    return response


# --------------------------------------------------
# CONNECTION STATUS API
# --------------------------------------------------

@app.route("/api/status", methods=["GET"])
def api_status():

    readings = get_latest_reading()

    if not isinstance(readings, dict):
        readings = {}

    return jsonify({
        "connected": bool(readings.get("connected", False)),
        "ble_connected": bool(readings.get("ble_connected", False)),
        "imu_connected": bool(readings.get("imu_connected", False))
    })


# --------------------------------------------------
# UPDATE THRESHOLDS API
# --------------------------------------------------

@app.route("/api/thresholds", methods=["POST"])
def update_thresholds():

    global thresholds

    data = request.get_json(silent=True)

    valid, result = validate_thresholds(data)

    if not valid:
        return jsonify({
            "success": False,
            "error": result
        }), 400

    new_values = result

    # Send thresholds to the physical hardware.
    hardware_success = send_thresholds_to_hardware(
        new_values,
        timeout=10
    )

    if not hardware_success:

        return jsonify({
            "success": False,
            "error": (
                "Hardware did not acknowledge the threshold update. "
                "Check the receiver USB connection and sender BLE connection."
            )
        }), 503

    # Only save the new values after hardware acknowledgment.
    thresholds = new_values.copy()

    return jsonify({
        "success": True,
        "message": "Thresholds successfully transmitted and acknowledged.",
        "thresholds": thresholds
    })


# --------------------------------------------------
# MAIN
# --------------------------------------------------

if __name__ == "__main__":

    print("Starting SMART-Cuff dashboard...")

    start_serial_reader()

    print("Arduino serial reader started.")
    print("Dashboard available at http://127.0.0.1:5000")

    app.run(
        host="127.0.0.1",
        port=5000,
        debug=False,
        use_reloader=False,
        threaded=True
    )
