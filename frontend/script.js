
let thresholdsLoaded = false;
let lastDashboardData = null;
let fetchInProgress = false;

// Keep the most recent valid sensor readings in the browser too.
const lastValidReadings = {
    emg: null,
    angle: null,
    gyro: null,
    accel: null,
    temperature: null
};

function getElement(id) {
    return document.getElementById(id);
}

function setText(id, value) {
    const element = getElement(id);
    if (element) element.textContent = value;
}

function formatReading(value, decimals, unit) {
    if (
        value === null ||
        value === undefined ||
        !Number.isFinite(Number(value))
    ) {
        return "--";
    }

    return Number(value).toFixed(decimals) + unit;
}

function hasValidReading(value) {
    return (
        value !== null &&
        value !== undefined &&
        value !== "" &&
        Number.isFinite(Number(value))
    );
}

function retainLastValidReadings(readings) {
    const keys = [
        "emg",
        "angle",
        "gyro",
        "accel",
        "temperature"
    ];

    const result = { ...readings };

    for (const key of keys) {
        if (hasValidReading(readings[key])) {
            lastValidReadings[key] = Number(readings[key]);
        } else if (lastValidReadings[key] !== null) {
            result[key] = lastValidReadings[key];
        }
    }

    return result;
}

function showDashboard(role) {
    const patient = getElement("patientDashboard");
    const physician = getElement("physicianDashboard");
    const patientTab = getElement("patientTab");
    const physicianTab = getElement("physicianTab");

    if (patient) {
        patient.classList.toggle("hidden", role !== "patient");
    }

    if (physician) {
        physician.classList.toggle("hidden", role !== "physician");
    }

    if (patientTab) {
        patientTab.classList.toggle("active", role === "patient");
    }

    if (physicianTab) {
        physicianTab.classList.toggle("active", role === "physician");
    }
}

function setStatus(elementID, active, available = true) {
    const element = getElement(elementID);
    if (!element) return;

    if (!available) {
        element.textContent = "Waiting for data";
        element.className = "sensor-status";
    } else if (active) {
        element.textContent = "Warning: threshold exceeded";
        element.className = "sensor-status alert";
    } else {
        element.textContent = "Safe movement detected";
        element.className = "sensor-status";
    }
}

function loadThresholdInputs(t) {
    const fields = {
        emgOn: t.emg_on,
        emgOff: t.emg_off,
        angleOn: t.angle_on,
        angleOff: t.angle_off,
        gyroOn: t.gyro_on,
        gyroOff: t.gyro_off,
        accelOn: t.accel_on,
        accelOff: t.accel_off,
        tempOn: t.temp_on
    };

    for (const [id, value] of Object.entries(fields)) {
        const element = getElement(id);

        if (element && value !== undefined && value !== null) {
            element.value = value;
        }
    }

    thresholdsLoaded = true;
}

function updateDashboard(data) {
    const rawReadings = data.readings || {};
    const r = retainLastValidReadings(rawReadings);

    const t = data.thresholds || {};
    const f = r.flags || {};
    const history = data.history || [];

    const emgAvailable = hasValidReading(r.emg);
    const angleAvailable = hasValidReading(r.angle);
    const gyroAvailable = hasValidReading(r.gyro);
    const accelAvailable = hasValidReading(r.accel);
    const tempAvailable = hasValidReading(r.temperature);

    // Patient measurements
    setText("patientEMG", formatReading(r.emg, 2, " V"));
    setText("patientAngle", formatReading(r.angle, 1, " °"));
    setText("patientGyro", formatReading(r.gyro, 2, " rad/s"));
    setText("patientAccel", formatReading(r.accel, 2, " m/s²"));
    setText("patientTemp", formatReading(r.temperature, 1, " °C"));

    // Patient warning indicators
    setStatus("emgStatus", f.emg, emgAvailable);
    setStatus("angleStatus", f.angle, angleAvailable);
    setStatus("gyroStatus", f.gyro, gyroAvailable);
    setStatus("accelStatus", f.accel, accelAvailable);
    setStatus("tempStatus", f.temperature, tempAvailable);

    // Threshold values
    setText("emgThreshold", formatReading(t.emg_on, 2, " V"));
    setText("angleThreshold", formatReading(t.angle_on, 1, " °"));
    setText("gyroThreshold", formatReading(t.gyro_on, 2, " rad/s"));
    setText("accelThreshold", formatReading(t.accel_on, 2, " m/s²"));
    setText("tempThreshold", formatReading(t.temp_on, 1, " °C"));

    // Wearable feedback
    setText("ledStatus", r.led ? "ON" : "OFF");
    setText("buzzerStatus", r.buzzer ? "ON" : "OFF");

    // Physician measurements
    setText("doctorEMG", formatReading(r.emg, 2, " V"));
    setText("doctorAngle", formatReading(r.angle, 1, " °"));
    setText("doctorGyro", formatReading(r.gyro, 2, " rad/s"));
    setText("doctorAccel", formatReading(r.accel, 2, " m/s²"));
    setText("doctorTemp", formatReading(r.temperature, 1, " °C"));

    // Session summary
    setText("sampleCount", history.length);

    const alertCount = history.filter(item =>
        item.flags && Object.values(item.flags).some(Boolean)
    ).length;

    setText("alertCount", alertCount);

    // Load threshold values on first successful data response.
    if (!thresholdsLoaded && Object.keys(t).length > 0) {
        loadThresholdInputs(t);
    }

    // Connection status
    const connectionStatus = getElement("connectionStatus");
    const statusDot = document.querySelector(".status-dot");

    if (connectionStatus) {
        if (r.connected) {
            connectionStatus.textContent = r.ble_connected
                ? "Arduino connected · BLE active"
                : "Arduino connected";
        } else {
            connectionStatus.textContent = "Arduino disconnected";
        }
    }

    if (statusDot) {
        statusDot.classList.toggle(
            "connected",
            Boolean(r.connected)
        );
    }

    lastDashboardData = data;
}

async function fetchSensorData() {
    // Prevent multiple requests from running simultaneously.
    if (fetchInProgress) return;

    fetchInProgress = true;

    try {
        const response = await fetch("/api/data", {
            cache: "no-store"
        });

        if (!response.ok) {
            throw new Error(
                "Data request failed: HTTP " + response.status
            );
        }

        const data = await response.json();

        updateDashboard(data);

    } catch (error) {
        console.error("Dashboard update error:", error);

        const connectionStatus = getElement("connectionStatus");
        const statusDot = document.querySelector(".status-dot");

        if (connectionStatus) {
            connectionStatus.textContent = "Backend disconnected";
        }

        if (statusDot) {
            statusDot.classList.remove("connected");
        }

    } finally {
        fetchInProgress = false;
    }
}

function validateThresholds(values) {
    const required = [
        "emg_on", "emg_off",
        "angle_on", "angle_off",
        "gyro_on", "gyro_off",
        "accel_on", "accel_off",
        "temp_on"
    ];

    for (const key of required) {
        if (!Number.isFinite(values[key])) {
            return `Please enter a valid number for ${key}.`;
        }
    }

    if (values.emg_on <= values.emg_off) {
        return "EMG activation threshold must be greater than its reset threshold.";
    }

    if (values.angle_on <= values.angle_off) {
        return "Angle activation threshold must be greater than its reset threshold.";
    }

    if (values.gyro_on <= values.gyro_off) {
        return "Gyroscope activation threshold must be greater than its reset threshold.";
    }

    if (values.accel_on <= values.accel_off) {
        return "Acceleration activation threshold must be greater than its reset threshold.";
    }

    if (values.emg_on < 0 || values.emg_on > 3.3) {
        return "EMG activation threshold must be between 0 and 3.3 V.";
    }

    if (values.angle_on < 0 || values.angle_on > 180) {
        return "Angle activation threshold must be between 0 and 180 degrees.";
    }

    if (
        values.gyro_on < 0 || values.gyro_on > 65 ||
        values.accel_on < 0 || values.accel_on > 65
    ) {
        return "Gyroscope and acceleration thresholds must be between 0 and 65.";
    }

    if (values.temp_on < -20 || values.temp_on > 80) {
        return "Temperature threshold must be between -20 and 80 °C.";
    }

    return null;
}

function initializeThresholdForm() {
    const form = getElement("thresholdForm");

    if (!form) {
        console.warn("Threshold form not found.");
        return;
    }

    form.addEventListener("submit", async function(event) {
        event.preventDefault();

        const button = form.querySelector('button[type="submit"]');
        const message = getElement("saveMessage");

        const newThresholds = {
            emg_on: Number(getElement("emgOn")?.value),
            emg_off: Number(getElement("emgOff")?.value),

            angle_on: Number(getElement("angleOn")?.value),
            angle_off: Number(getElement("angleOff")?.value),

            gyro_on: Number(getElement("gyroOn")?.value),
            gyro_off: Number(getElement("gyroOff")?.value),

            accel_on: Number(getElement("accelOn")?.value),
            accel_off: Number(getElement("accelOff")?.value),

            temp_on: Number(getElement("tempOn")?.value)
        };

        const validationError = validateThresholds(newThresholds);

        if (validationError) {
            if (message) {
                message.textContent = validationError;
            }
            return;
        }

        if (button) {
            button.disabled = true;
            button.textContent = "Sending to wearable...";
        }

        if (message) {
            message.textContent =
                "Sending thresholds to the hardware and waiting for acknowledgment...";
        }

        try {
            const response = await fetch("/api/thresholds", {
                method: "POST",
                headers: {
                    "Content-Type": "application/json"
                },
                body: JSON.stringify(newThresholds)
            });

            let result;

            try {
                result = await response.json();
            } catch {
                throw new Error("The server returned an invalid response.");
            }

            if (!response.ok || !result.success) {
                throw new Error(
                    result.error ||
                    "The hardware did not confirm the update."
                );
            }

            if (message) {
                message.textContent =
                    "Success! The wearable confirmed the new thresholds.";
            }

            thresholdsLoaded = false;
            await fetchSensorData();

        } catch (error) {
            console.error("Threshold update error:", error);

            if (message) {
                message.textContent =
                    "Threshold update failed: " + error.message;
            }

        } finally {
            if (button) {
                button.disabled = false;
                button.textContent = "Save New Thresholds";
            }
        }
    });
}

window.addEventListener("DOMContentLoaded", function() {
    initializeThresholdForm();

    // Get the first sensor reading immediately.
    fetchSensorData();

    // Refresh dashboard every 250 milliseconds (4 times per second).
    window.setInterval(fetchSensorData, 250);
});
