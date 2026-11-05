
let patientChart;
let physicianChart;

let thresholdsLoaded = false;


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

function setStatus(elementID, active) {

    const element = document.getElementById(elementID);

    if (active) {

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
    const f = r.flags;


    // --------------------------------------
    // PATIENT SENSOR READINGS
    // --------------------------------------

    document.getElementById("patientEMG").textContent =
        r.emg.toFixed(2) + " V";

    document.getElementById("patientAngle").textContent =
        r.angle.toFixed(1) + " °";

    document.getElementById("patientGyro").textContent =
        r.gyro.toFixed(2) + " rad/s";

    document.getElementById("patientAccel").textContent =
        r.accel.toFixed(2) + " m/s²";

    document.getElementById("patientTemp").textContent =
        r.temperature.toFixed(1) + " °C";


    // --------------------------------------
    // PATIENT SENSOR WARNING FLAGS
    // --------------------------------------

    setStatus("emgStatus", f.emg);

    setStatus("angleStatus", f.angle);

    setStatus("gyroStatus", f.gyro);

    setStatus("accelStatus", f.accel);

    setStatus("tempStatus", f.temperature);


    // --------------------------------------
    // DISPLAY CURRENT THRESHOLDS
    // --------------------------------------

    document.getElementById("emgThreshold").textContent =
        t.emg_on.toFixed(2) + " V";

    document.getElementById("angleThreshold").textContent =
        t.angle_on + " °";

    document.getElementById("gyroThreshold").textContent =
        t.gyro_on + " rad/s";

    document.getElementById("accelThreshold").textContent =
        t.accel_on + " m/s²";

    document.getElementById("tempThreshold").textContent =
        t.temp_on.toFixed(1) + " °C";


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
        r.emg.toFixed(2) + " V";

    document.getElementById("doctorAngle").textContent =
        r.angle.toFixed(1) + " °";

    document.getElementById("doctorGyro").textContent =
        r.gyro.toFixed(2) + " rad/s";

    document.getElementById("doctorAccel").textContent =
        r.accel.toFixed(2) + " m/s²";

    document.getElementById("doctorTemp").textContent =
        r.temperature.toFixed(1) + " °C";


    // --------------------------------------
    // SESSION SUMMARY
    // --------------------------------------

    document.getElementById("sampleCount").textContent =
        data.history.length;

    const alertCount = data.history.filter(item =>
        Object.values(item.flags).some(Boolean)
    ).length;

    document.getElementById("alertCount").textContent =
        alertCount;


    // --------------------------------------
    // ACTIVITY GRAPHS
    // --------------------------------------

    updateChart(patientChart, data.history, t.emg_on);

    updateChart(physicianChart, data.history, t.emg_on);


    // --------------------------------------
    // INITIAL PHYSICIAN SETTINGS
    // --------------------------------------

    if (!thresholdsLoaded) {

        loadThresholdInputs(t);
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

        document.getElementById("connectionStatus").textContent =
            "Demo data connected";

        document.querySelector(".status-dot")
            .classList.add("connected");

    }

    catch (error) {

        console.error(error);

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
