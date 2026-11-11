
import serial
import serial.tools.list_ports
import threading
import time
import re
from datetime import datetime


# --------------------------------------------------
# CONFIGURATION
# --------------------------------------------------

BAUD_RATE = 115200

# Set this manually if automatic port detection fails.
# Mac example: "/dev/cu.usbmodem1101"
# Windows example: "COM5"
ARDUINO_PORT = None


# --------------------------------------------------
# SHARED SENSOR DATA
# --------------------------------------------------

latest_reading = {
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

data_lock = threading.Lock()
serial_connection = None
reader_thread = None
running = False
last_data_time = 0


# --------------------------------------------------
# FIND ARDUINO PORT
# --------------------------------------------------

def find_arduino_port():

    if ARDUINO_PORT:
        return ARDUINO_PORT

    ports = serial.tools.list_ports.comports()

    for port in ports:

        description = (port.description or "").lower()

        if (
            "arduino" in description
            or "usb modem" in description
            or "usb serial" in description
        ):
            print(f"Arduino detected: {port.device}")
            return port.device

    print("No Arduino port detected.")
    print("Available serial ports:")

    for port in ports:
        print(port.device, "-", port.description)

    return None


# --------------------------------------------------
# PARSE BOOLEAN VALUES
# --------------------------------------------------

def parse_bool(value):

    if value is None:
        return False

    return value.strip().upper() in [
        "1", "TRUE", "ON", "YES", "OK"
    ]


# --------------------------------------------------
# PARSE RECEIVER SERIAL OUTPUT
# --------------------------------------------------

def parse_serial_line(line):

    global latest_reading, last_data_time

    try:

        line = line.upper()

        # Split the sensor measurements from the warning flags.
        # This prevents FLAGS EMG=1 from overwriting EMG=0.72.
        measurement_section = re.split(
            r"\bFLAGS\b",
            line,
            maxsplit=1
        )[0]

        measurement_values = dict(
            re.findall(
                r"([A-Z]+)=([A-Z0-9.+-]+)",
                measurement_section
            )
        )

        # Extract the individual warning flags.
        flags_section = re.search(
            r"\bFLAGS\s+(.*?)(?:\||$)",
            line
        )

        if not flags_section:
            return None

        flag_values = dict(
            re.findall(
                r"(ANG|GYR|ACC|EMG|TMP)=([01])",
                flags_section.group(1)
            )
        )

        # Extract connection status from the full line.
        status_values = dict(
            re.findall(
                r"([A-Z]+)=([A-Z0-9.+-]+)",
                line
            )
        )

        # Convert sensor measurements to numbers.
        def get_number(key):

            value = measurement_values.get(key)

            if value is None or value == "NA":
                return None

            try:
                return float(value)

            except ValueError:
                return None

        reading = {

            "emg": get_number("EMG"),

            "angle": get_number("ANGLE"),

            "gyro": get_number("GYRO"),

            "accel": get_number("ACCDEV"),

            "temperature": get_number("TEMP"),

            "flags": {

                "emg": parse_bool(flag_values.get("EMG", "0")),

                "angle": parse_bool(flag_values.get("ANG", "0")),

                "gyro": parse_bool(flag_values.get("GYR", "0")),

                "accel": parse_bool(flag_values.get("ACC", "0")),

                "temperature": parse_bool(flag_values.get("TMP", "0"))
            },

            "led": parse_bool(status_values.get("LED", "OFF")),

            "buzzer": parse_bool(status_values.get("SOUND", "OFF")),

            "ble_connected": status_values.get("BLE") == "OK",

            "imu_connected": status_values.get("IMU") == "OK",

            "timestamp": datetime.now().strftime("%H:%M:%S"),

            "connected": True
        }

        with data_lock:

            latest_reading = reading.copy()

            latest_reading["flags"] = reading["flags"].copy()

            last_data_time = time.time()

        return reading

    except Exception as error:

        print("Error parsing Arduino data:", error)
        print("Received line:", line)

        return None


# --------------------------------------------------
# SERIAL READER
# --------------------------------------------------

def read_serial():

    global serial_connection, running

    while running:

        try:

            if (
                serial_connection is None
                or not serial_connection.is_open
            ):

                port = find_arduino_port()

                if port is None:
                    time.sleep(2)
                    continue

                print(f"Connecting to Arduino on {port}...")

                serial_connection = serial.Serial(
                    port,
                    BAUD_RATE,
                    timeout=1
                )

                # Opening the serial connection may reset
                # the receiver Arduino.
                time.sleep(2)

                print("Arduino serial connection established.")

            line = serial_connection.readline().decode(
                "utf-8",
                errors="ignore"
            ).strip()

            if line:

                reading = parse_serial_line(line)

                if reading:

                    print(
                        f"EMG: {reading['emg']} V | "
                        f"Angle: {reading['angle']} | "
                        f"Gyro: {reading['gyro']} | "
                        f"Accel: {reading['accel']} | "
                        f"Temp: {reading['temperature']} C"
                    )

        except (serial.SerialException, OSError) as error:

            print("Arduino serial connection error:", error)

            if serial_connection is not None:

                try:
                    serial_connection.close()
                except Exception:
                    pass

            serial_connection = None

            with data_lock:
                latest_reading["connected"] = False

            time.sleep(2)

        except Exception as error:

            print("Unexpected serial reader error:", error)

            time.sleep(1)


# --------------------------------------------------
# START AND STOP FUNCTIONS
# --------------------------------------------------

def start_serial_reader():

    global running, reader_thread

    if running:
        return

    running = True

    reader_thread = threading.Thread(
        target=read_serial,
        daemon=True
    )

    reader_thread.start()

    print("Arduino serial reader started.")


def stop_serial_reader():

    global running, serial_connection

    running = False

    if serial_connection is not None:

        try:
            serial_connection.close()
        except Exception:
            pass

        serial_connection = None


# --------------------------------------------------
# GET LATEST SENSOR READING
# --------------------------------------------------

def get_latest_reading():

    with data_lock:

        reading = latest_reading.copy()

        reading["flags"] = latest_reading["flags"].copy()

        # Mark data disconnected if no valid reading
        # has arrived within the last 3 seconds.
        reading["connected"] = (
            reading["connected"]
            and time.time() - last_data_time < 3
        )

        return reading
