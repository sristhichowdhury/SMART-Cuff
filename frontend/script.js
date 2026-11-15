let patientChart;
let physicianChart;

let thresholdsLoaded = false;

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

function showDashboard(role) {
    const patient = document.getElementById("patientDashboard");
    const physician = document.getElementById("physicianDashboard");

    patient.classList.toggle("hidden", role !== "patient");
    physician.classList.toggle("hidden", role !== "physician");

    document.getElementById("patientTab")
        .classList.toggle("active", role === "patient");

    document.getElementById("physicianTab")
        .classList.toggle("active", role === "physician");
}

function createChart(canvasID) {
    return new Chart(
        document.getElementById(canvasID),
        {
            type: "line",

            data: {
                labels: [],

                datasets: [
                    {
                        label: "EMG Activity (V)",
                        data: [],
                        borderColor: "#274e13ff",
                        backgroundColor: "#d9ead3c4",
                        fill: true,
                        tension: 0.3
                    },
                    {
                        label: "Safe EMG Threshold",
                        data: [],
                        borderColor: "#d17b43",
                        borderDash: [4, 3],
                        pointRadius: 0
                    }
                ]
            },

            options: {
                responsive: true,
                animation: false,

                scales: {
                    y: {
                        beginAtZero: true,
                        title: {
                            display: true,
                            text: "EMG Voltage (V)"
                        }
                    }
                }
            }
        }
    );
}

function updateChart(chart, history, threshold) {
    chart.data.labels = history.map(item => item.timestamp);

    chart.data.datasets[0].data = history.map(item => item.emg);

    chart.data.datasets[1].data = history.map(() => threshold);

    chart.update("none");
}

function setStatus(elementID, active, available = true) {
    const element = document.getElementById(elementID);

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
    document.getElementById("emgOn").value = t.emg_on;
    document.getElementById("emgOff").value = t.emg_off;

    document.getElementById("angleOn").value = t.angle_on;
    document.getElementById("angleOff").value = t.angle_off;

    document.getElementById("gyroOn").value = t.gyro_on;
    document.getElementById("gyroOff").value = t.gyro_off;

    document.getElementById("accelOn").value = t.accel_on;
    document.getElementById("accelOff").value = t.accel_off;

    document.getElementById("tempOn").value = t.temp_on;

    thresholdsLoaded = true;
}

function updateDashboard(data) {
    const r = data.readings;
    const t = data.thresholds;
    const f = r.flags || {};
    const history = data.history || [];

    const emgAvailable = r.emg !== null && r.emg !== undefined;
    const angleAvailable = r.angle !== null && r.angle !== undefined;
    const gyroAvailable = r.gyro !== null && r.gyro !== undefined;
    const accelAvailable = r.accel !== null && r.accel !== undefined;
    const tempAvailable = r.temperature !== null && r.temperature !== undefined;

    // Patient measurements
    document.getElementById("patientEMG").textContent =
        formatReading(r.emg, 2, " V");

    document.getElementById("patientAngle").textContent =
        formatReading(r.angle, 1, " °");

    document.getElementById("patientGyro").textContent =
        formatReading(r.gyro, 2, " rad/s");

    document.getElementById("patientAccel").textContent =
        formatReading(r.accel, 2, " m/s²");

    document.getElementById("patientTemp").textContent =
        formatReading(r.temperature, 1, " °C");

    // Patient warning flags
    setStatus("emgStatus", f.emg, emgAvailable);
    setStatus("angleStatus", f.angle, angleAvailable);
    setStatus("gyroStatus", f.gyro, gyroAvailable);
    setStatus("accelStatus", f.accel, accelAvailable);
    setStatus("tempStatus", f.temperature, tempAvailable);

    // Display thresholds
    document.getElementById("emgThreshold").textContent =
        formatReading(t.emg_on, 2, " V");

    document.getElementById("angleThreshold").textContent =
        formatReading(t.angle_on, 1, " °");

    document.getElementById("gyroThreshold").textContent =
        formatReading(t.gyro_on, 2, " rad/s");

    document.getElementById("accelThreshold").textContent =
        formatReading(t.accel_on, 2, " m/s²");

    document.getElementById("tempThreshold").textContent =
        formatReading(t.temp_on, 1, " °C");

    // Wearable feedback
    document.getElementById("ledStatus").textContent =
        r.led ? "ON" : "OFF";

    document.getElementById("buzzerStatus").textContent =
        r.buzzer ? "ON" : "OFF";

    // Physician measurements
    document.getElementById("doctorEMG").textContent =
        formatReading(r.emg, 2, " V");

    document.getElementById("doctorAngle").textContent =
        formatReading(r.angle, 1, " °");

    document.getElementById("doctorGyro").textContent =
        formatReading(r.gyro, 2, " rad/s");

    document.getElementById("doctorAccel").textContent =
        formatReading(r.accel, 2, " m/s²");

    document.getElementById("doctorTemp").textContent =
        formatReading(r.temperature, 1, " °C");

    // Session summary
    document.getElementById("sampleCount").textContent =
        history.length;

    const alertCount = history.filter(item =>
        item.flags && Object.values(item.flags).some(Boolean)
    ).length;

    document.getElementById("alertCount").textContent =
        alertCount;

    // Graphs
    if (patientChart && physicianChart) {
        updateChart(patientChart, history, t.emg_on);
        updateChart(physicianChart, history, t.emg_on);
    }

    // Initial threshold values
    if (!thresholdsLoaded) {
        loadThresholdInputs(t);
    }

    // Connection status
    const connectionStatus =
        document.getElementById("connectionStatus");

    const statusDot =
        document.querySelector(".status-dot");

    if (r.connected) {
        connectionStatus.textContent =
            r.ble_connected
                ? "Arduino connected · BLE active"
                : "Arduino connected";

        statusDot.classList.add("connected");
    } else {
        connectionStatus.textContent = "Arduino disconnected";
        statusDot.classList.remove("connected");
    }
}

async function fetchSensorData() {
    try {
        const response = await fetch("/api/data");

        if (!response.ok) {
            throw new Error("Data request failed");
        }

        const data = await response.json();

        updateDashboard(data);

    } catch (error) {
        console.error("Dashboard update error:", error);

        document.getElementById("connectionStatus").textContent =
            "Backend disconnected";

        document.querySelector(".status-dot")
            .classList.remove("connected");
    }
}

// Threshold form
document.getElementById("thresholdForm")
    .addEventListener("submit", async function(event) {

        event.preventDefault();

        const form = event.currentTarget;
        const button = form.querySelector('button[type="submit"]');
        const message = document.getElementById("saveMessage");

        const newThresholds = {
            emg_on: Number(document.getElementById("emgOn").value),
            emg_off: Number(document.getElementById("emgOff").value),

            angle_on: Number(document.getElementById("angleOn").value),
            angle_off: Number(document.getElementById("angleOff").value),

            gyro_on: Number(document.getElementById("gyroOn").value),
            gyro_off: Number(document.getElementById("gyroOff").value),

            accel_on: Number(document.getElementById("accelOn").value),
            accel_off: Number(document.getElementById("accelOff").value),

            temp_on: Number(document.getElementById("tempOn").value)
        };

        // Basic client-side validation
        for (const [key, value] of Object.entries(newThresholds)) {
            if (!Number.isFinite(value)) {
                message.textContent = `Please enter a valid value for ${key}.`;
                return;
            }
        }

        if (newThresholds.emg_on <= newThresholds.emg_off ||
            newThresholds.angle_on <= newThresholds.angle_off ||
            newThresholds.gyro_on <= newThresholds.gyro_off ||
            newThresholds.accel_on <= newThresholds.accel_off) {

            message.textContent =
                "Each activation threshold must be greater than its reset threshold.";

            return;
        }

        button.disabled = true;
        button.textContent = "Sending to wearable...";
        message.textContent = "Waiting for hardware acknowledgment...";

        try {
            const response = await fetch("/api/thresholds", {
                method: "POST",

                headers: {
                    "Content-Type": "application/json"
                },

                body: JSON.stringify(newThresholds)
            });

            const result = await response.json();

            if (!response.ok || !result.success) {
                throw new Error(
                    result.error || "Hardware did not confirm the update."
                );
            }

            message.textContent =
                "Thresholds successfully updated on the wearable.";

            // Refresh dashboard using confirmed server values.
            thresholdsLoaded = false;
            await fetchSensorData();

        } catch (error) {
            message.textContent =
                "Threshold update failed: " + error.message;

        } finally {
            button.disabled = false;
            button.textContent = "Save New Thresholds";
        }
    });

// Initialize
window.addEventListener("DOMContentLoaded", function() {
    patientChart = createChart("patientChart");
    physicianChart = createChart("physicianChart");

    fetchSensorData();

    setInterval(fetchSensorData, 2000);
});