
from flask import Flask, jsonify, request, render_template
from datetime import datetime
import threading

from arduino import start_serial_reader, get_latest_reading


# ==========================================
# FLASK APPLICATION
# ==========================================

app = Flask(
    __name__,
    template_folder="../frontend",
    static_folder="../frontend",
    static_url_path="/static"
)


# ==========================================
# SMART-CUFF THRESHOLDS
# Initially aligned with current Arduino code
# ==========================================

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


# ==========================================
# SENSOR HISTORY
# ==========================================

history = []
history_lock = threading.Lock()
last_history_timestamp = None


# ==========================================
# DEFAULT SENSOR DATA
# Used before the first Arduino reading arrives
# ==========================================

def get_empty_reading():

    return {
        "emg": None,
        "angle": None,
        "gyro": None,
        "accel": None,
        "temperature": None,

        "flags": {
            "emg": False,
            "angle": False,
            "gyro": False,
            "accel": False,
            "temperature": False
        },

        "led": False,
        "buzzer": False,

        "ble_connected": False,
        "imu_connected": False,

        "timestamp": None,
        "connected": False
    }


# ==========================================
# MAIN WEBSITE
# ==========================================

@app.route("/")
def home():

    return render_template("index.html")


# ==========================================
# SEND LIVE SENSOR DATA TO DASHBOARD
# ==========================================

@app.route("/api/data")
def get_data():

    global last_history_timestamp

    # Retrieve the most recent actual Arduino reading.
    reading = get_latest_reading()

    # If no reading has arrived yet, return empty values.
    if not reading:
        reading = get_empty_reading()

    # Add new readings to history.
    # Avoid recording the same serial reading repeatedly
    # when the frontend polls the API.
    if reading.get("connected") and reading.get("timestamp"):

        with history_lock:

            if reading["timestamp"] != last_history_timestamp:

                history.append({
                    **reading,
                    "flags": reading["flags"].copy()
                })

                last_history_timestamp = reading["timestamp"]

                # Keep the most recent 60 readings.
                if len(history) > 60:
                    history.pop(0)

            history_copy = [item.copy() for item in history]

    else:

        with history_lock:
            history_copy = [item.copy() for item in history]

    return jsonify({

        "readings": reading,

        "thresholds": thresholds,

        "history": history_copy

    })


# ==========================================
# PHYSICIAN THRESHOLD UPDATES
# ==========================================

@app.route("/api/thresholds", methods=["POST"])
def update_thresholds():

    global thresholds

    new_values = request.get_json(silent=True)

    if not isinstance(new_values, dict):

        return jsonify({
            "error": "Invalid threshold data"
        }), 400

    candidate = thresholds.copy()

    try:

        for key in thresholds:

            if key in new_values:

                value = float(new_values[key])

                if not (0 < value < 200):

                    raise ValueError(
                        "Threshold outside allowed range"
                    )

                candidate[key] = value

        # Ensure ON thresholds are greater than OFF thresholds.
        pairs = [
            ("emg_on", "emg_off"),
            ("angle_on", "angle_off"),
            ("gyro_on", "gyro_off"),
            ("accel_on", "accel_off")
        ]

        for on_key, off_key in pairs:

            if candidate[on_key] <= candidate[off_key]:

                return jsonify({

                    "error": (
                        f"{on_key} must be greater than "
                        f"{off_key}"
                    )

                }), 400

        thresholds = candidate

    except (ValueError, TypeError):

        return jsonify({

            "error": "Please enter valid numerical thresholds"

        }), 400

    return jsonify({

        "message": "Thresholds updated",

        "thresholds": thresholds

    })


# ==========================================
# CHECK CONNECTION STATUS
# ==========================================

@app.route("/api/status")
def get_status():

    reading = get_latest_reading()

    return jsonify({

        "connected": reading.get("connected", False),

        "ble_connected": reading.get("ble_connected", False),

        "imu_connected": reading.get("imu_connected", False),

        "timestamp": reading.get("timestamp")

    })


# ==========================================
# RUN SERVER
# ==========================================

if __name__ == "__main__":

    print("\n===================================")
    print("       SMART-CUFF DASHBOARD")
    print("===================================\n")

    # Start the Arduino serial reader.
    start_serial_reader()

    print("\nStarting Flask server...")
    print("Dashboard: http://127.0.0.1:5000\n")

    # Disable Flask's automatic reloader so that
    # the Arduino serial reader is not started twice.
    app.run(
        host="127.0.0.1",
        port=5000,
        debug=True,
        use_reloader=False
    )
