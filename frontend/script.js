
let patientChart;
let physicianChart;

let thresholdsLoaded = false;


// ==========================================
// HELPER: FORMAT SENSOR READINGS SAFELY
// ==========================================

function formatReading(value, decimals, unit) {

    if (value === null || value === undefined || !Number.isFinite(Number(value))) {
        return "--";
    }

    return Number(value).toFixed(decimals) + unit;
}


// ==========================================
// SWITCH BETWEEN DASHBOARDS
// ==========================================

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


// ==========================================
// CREATE EMG ACTIVITY GRAPH
// ==========================================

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
                        borderColor: "#246b75",
                        backgroundColor: "rgba(36,107,117,0.1)",
                        fill: true,
                        tension: 0.3
                    },
                    {
                        label: "EMG Activation Threshold",
                        data: [],
                        borderColor: "#d17b43",
                        borderDash: [6, 5],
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


// ==========================================
// UPDATE GRAPH
// ==========================================

function updateChart(chart, history, threshold) {

    chart.data.labels = history.map(
        item => item.timestamp
    );

    chart.data.datasets[0].data = history.map(
        item => item.emg
    );

    chart.data.datasets[1].data = history.map(
        () => threshold
    );

    chart.update("none");
}


// ==========================================
// SENSOR STATUS DISPLAY
// ==========================================

function setStatus(elementID, active, available = true) {

    const element = document.getElementById(elementID);

    if (!available) {

        element.textContent = "Waiting for data";
        element.className = "sensor-status";

    } else if (active) {

        element.textContent = "Warning threshold exceeded";
        element.className = "sensor-status alert";

    } else {

        element.textContent = "Within threshold";
        element.className = "sensor-status";
    }
}


// ==========================================
// LOAD PHYSICIAN THRESHOLD INPUTS
// ==========================================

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


// ==========================================
// UPDATE BOTH DASHBOARDS
// ==========================================

function updateDashboard(data) {

    const r = data.readings;
    const t = data.thresholds;
    const f = r.flags || {};

    const history = data.history || [];


    // --------------------------------------
    // CHECK WHICH SENSORS HAVE DATA
    // --------------------------------------

    const emgAvailable = r.emg !== null && r.emg !== undefined;
    const angleAvailable = r.angle !== null && r.angle !== undefined;
    const gyroAvailable = r.gyro !== null && r.gyro !== undefined;
    const accelAvailable = r.accel !== null && r.accel !== undefined;
    const tempAvailable = r.temperature !== null && r.temperature !== undefined;


    // --------------------------------------
    // PATIENT SENSOR READINGS
    // --------------------------------------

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


    // --------------------------------------
    // PATIENT SENSOR WARNING FLAGS
    // --------------------------------------

    setStatus("emgStatus", f.emg, emgAvailable);

    setStatus("angleStatus", f.angle, angleAvailable);

    setStatus("gyroStatus", f.gyro, gyroAvailable);

    setStatus("accelStatus", f.accel, accelAvailable);

    setStatus("tempStatus", f.temperature, tempAvailable);


    // --------------------------------------
    // DISPLAY CURRENT THRESHOLDS
    // --------------------------------------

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


    // --------------------------------------
    // WEARABLE FEEDBACK
    // --------------------------------------

    document.getElementById("ledStatus").textContent =
        r.led ? "ON" : "OFF";

    document.getElementById("buzzerStatus").textContent =
        r.buzzer ? "ON" : "OFF";


    // --------------------------------------
    // PHYSICIAN SENSOR READINGS
    // --------------------------------------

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


    // --------------------------------------
    // SESSION SUMMARY
    // --------------------------------------

    document.getElementById("sampleCount").textContent =
        history.length;

    const alertCount = history.filter(item =>
        item.flags && Object.values(item.flags).some(Boolean)
    ).length;

    document.getElementById("alertCount").textContent =
        alertCount;


    // --------------------------------------
    // ACTIVITY GRAPHS
    // --------------------------------------

    updateChart(patientChart, history, t.emg_on);

    updateChart(physicianChart, history, t.emg_on);


    // --------------------------------------
    // INITIAL PHYSICIAN SETTINGS
    // --------------------------------------

    if (!thresholdsLoaded) {

        loadThresholdInputs(t);
    }


    // --------------------------------------
    // CONNECTION STATUS
    // --------------------------------------

    const connectionStatus =
        document.getElementById("connectionStatus");

    const statusDot =
        document.querySelector(".status-dot");

    if (r.connected) {

        connectionStatus.textContent =
            r.ble_connected ? "Arduino connected · BLE active" : "Arduino connected";

        statusDot.classList.add("connected");

    } else {

        connectionStatus.textContent =
            "Arduino disconnected";

        statusDot.classList.remove("connected");
    }
}


// ==========================================
// REQUEST SENSOR DATA FROM PYTHON
// ==========================================

async function fetchSensorData() {

    try {

        const response = await fetch("/api/data");

        if (!response.ok) {
            throw new Error("Data request failed");
        }

        const data = await response.json();

        updateDashboard(data);

    }

    catch (error) {

        console.error("Dashboard update error:", error);

        document.getElementById("connectionStatus").textContent =
            "Backend disconnected";

        document.querySelector(".status-dot")
            .classList.remove("connected");
    }
}


// ==========================================
// PHYSICIAN THRESHOLD UPDATE
// ==========================================

document.getElementById("thresholdForm")
    .addEventListener("submit", async function(event) {

        event.preventDefault();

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

        const message = document.getElementById("saveMessage");

        try {

            const response = await fetch("/api/thresholds", {

                method: "POST",

                headers: {
                    "Content-Type": "application/json"
                },

                body: JSON.stringify(newThresholds)

            });

            const result = await response.json();

            if (!response.ok) {

                throw new Error(result.error);
            }

            message.textContent =
                "Threshold settings saved successfully!";

            await fetchSensorData();

        }

        catch (error) {

            message.textContent = error.message;
        }

    });


// ==========================================
// INITIALIZE DASHBOARD
// ==========================================

patientChart = createChart("patientChart");

physicianChart = createChart("physicianChart");

showDashboard("patient");

fetchSensorData();

setInterval(fetchSensorData, 2000);
