
from flask import Flask, jsonify, request, render_template
import random
from datetime import datetime

app = Flask(
    __name__,
    template_folder="../frontend",
    static_folder="../frontend",
    static_url_path="/static"
)

# ==========================================
# SMART-CUFF THRESHOLDS
# Values taken from current Arduino code
# ==========================================

thresholds = {
    "emg_on": 0.30,
    "emg_off": 0.15,

    "angle_on": 50.0,
    "angle_off": 20.0,

    "gyro_on": 1.0,
    "gyro_off": 0.5,

    "accel_on": 0.5,
    "accel_off": 0.1,

    "temp_on": 32.0
}

latest_reading = {}
history = []


# ==========================================
# GENERATE DEMONSTRATION SENSOR DATA
# Replace with Arduino serial data later
# ==========================================

def generate_sensor_data():

    emg = round(random.uniform(0.05, 0.45), 2)

    angle = round(random.uniform(5, 65), 1)

    gyro = round(random.uniform(0.1, 1.3), 2)

    accel = round(random.uniform(0.05, 0.7), 2)

    temperature = round(random.uniform(27, 34), 1)

    flags = {
        "emg": emg >= thresholds["emg_on"],
        "angle": angle >= thresholds["angle_on"],
        "gyro": gyro >= thresholds["gyro_on"],
        "accel": accel >= thresholds["accel_on"],
        "temperature": temperature >= thresholds["temp_on"]
    }

    imu_violation = (
        flags["angle"] or
        flags["gyro"] or
        flags["accel"]
    )

    led = (
        imu_violation or
        flags["emg"] or
        flags["temperature"]
    )

    buzzer = (
        imu_violation or
        flags["emg"]
    )

    return {
        "emg": emg,
        "angle": angle,
        "gyro": gyro,
        "accel": accel,
        "temperature": temperature,

        "flags": flags,

        "led": led,
        "buzzer": buzzer,

        "timestamp": datetime.now().strftime("%H:%M:%S")
    }


# ==========================================
# MAIN WEBSITE
# ==========================================

@app.route("/")
def home():
    return render_template("index.html")


# ==========================================
# SEND SENSOR DATA TO DASHBOARD
# ==========================================

@app.route("/api/data")
def get_data():

    global latest_reading

    latest_reading = generate_sensor_data()

    history.append(latest_reading.copy())

    if len(history) > 60:
        history.pop(0)

    return jsonify({
        "readings": latest_reading,
        "thresholds": thresholds,
        "history": history
    })


# ==========================================
# PHYSICIAN THRESHOLD UPDATES
# ==========================================

@app.route("/api/thresholds", methods=["POST"])
def update_thresholds():

    global thresholds

    new_values = request.get_json(silent=True)

    if not isinstance(new_values, dict):
        return jsonify({"error": "Invalid threshold data"}), 400

    candidate = thresholds.copy()

    try:

        for key in thresholds:

            if key in new_values:

                value = float(new_values[key])

                if not (0 < value < 200):
                    raise ValueError("Threshold outside allowed range")

                candidate[key] = value

        # Ensure hysteresis thresholds are ordered

        pairs = [
            ("emg_on", "emg_off"),
            ("angle_on", "angle_off"),
            ("gyro_on", "gyro_off"),
            ("accel_on", "accel_off")
        ]

        for on_key, off_key in pairs:

            if candidate[on_key] <= candidate[off_key]:

                return jsonify({
                    "error": f"{on_key} must be greater than {off_key}"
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
# RUN SERVER
# ==========================================

if __name__ == "__main__":

    app.run(
        host="127.0.0.1",
        port=5000,
        debug=True
    )
