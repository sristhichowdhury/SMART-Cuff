
import serial
import serial.tools.list_ports
import threading
import os
import time
import re
import queue
from datetime import datetime

BAUD_RATE = 115200
ARDUINO_PORT = os.environ.get("SMARTCUFF_RECEIVER_PORT") or None

latest_reading = {
    "emg": None,
    "angle": None,
    "gyro": None,
    "accel": None,
    "temperature": None,
    "flags": {
        "angle": False,
        "gyro": False,
        "accel": False,
        "emg": False,
        "temperature": False
    },
    "led": False,
    "buzzer": False,
    "ble_connected": False,
    "imu_connected": False,
    "timestamp": None,
    "sample_id": 0,
    "connected": False
}

data_lock = threading.Lock()
serial_connection = None
reader_thread = None
running = False
last_data_time = 0

command_queue = queue.Queue()
pending_commands = {}
command_lock = threading.Lock()
sequence_number = 0


def find_arduino_port():
    global ARDUINO_PORT

    if ARDUINO_PORT:
        return ARDUINO_PORT

    ports = serial.tools.list_ports.comports()

    for port in ports:
        description = (
            (port.description or "") + " " +
            (port.manufacturer or "")
        ).lower()

        if any(term in description for term in [
            "arduino", "usb modem", "usb serial"
        ]):
            return port.device

    return None


def parse_serial_line(line):
    global last_data_time

    line = line.strip()

    if not line:
        return

    # Handle threshold acknowledgment.
    if line.startswith("THRESHOLD_ACK,"):
        try:
            seq = int(line.split(",")[1])
        except (ValueError, IndexError):
            return

        with command_lock:
            item = pending_commands.get(seq)

            if item:
                item["event"].set()

        return

    # Handle threshold errors.
    if line.startswith("THRESHOLD_ERROR,"):
        try:
            parts = line.split(",", 2)
            seq = int(parts[1])
            error_message = (
                parts[2]
                if len(parts) > 2
                else "Hardware rejected thresholds"
            )
        except (ValueError, IndexError):
            return

        with command_lock:
            item = pending_commands.get(seq)

            if item:
                item["error"] = error_message
                item["event"].set()

        return

    if (
        line.startswith("THRESHOLD_SENT,")
        or line.startswith("THRESHOLDS_APPLIED,")
    ):
        return

    # Ignore diagnostic lines; only telemetry lines are measurement samples.
    if not line.startswith("ANGLE=") or "| FLAGS " not in line:
        return

    # Parse sensor measurements only before the FLAGS section.
    sensor_section = line.split("| FLAGS", 1)[0]

    values = {}

    for key, value in re.findall(
        r"([A-Z]+)=([A-Za-z0-9.+-]+)",
        sensor_section
    ):
        values[key] = value

    # Parse alert flags separately.
    flags_match = re.search(
        r"FLAGS\s+(.*?)(?:\s+\|\s*|$)",
        line
    )

    flags = {
        "angle": False,
        "gyro": False,
        "accel": False,
        "emg": False,
        "temperature": False
    }

    if flags_match:
        flag_values = dict(
            re.findall(
                r"(ANG|GYR|ACC|EMG|TMP)=(0|1)",
                flags_match.group(1)
            )
        )

        flags = {
            "angle": flag_values.get("ANG") == "1",
            "gyro": flag_values.get("GYR") == "1",
            "accel": flag_values.get("ACC") == "1",
            "emg": flag_values.get("EMG") == "1",
            "temperature": flag_values.get("TMP") == "1"
        }

    def number(key):
        value = values.get(key)

        if value is None or value.upper() == "NA":
            return None

        try:
            result = float(value)

            if result != result or abs(result) == float("inf"):
                return None

            return result

        except (ValueError, TypeError):
            return None

    # Parse connection and feedback information.
    status_values = {}

    for section in line.split("|"):
        for key, value in re.findall(
            r"([A-Z]+)=([A-Za-z0-9.+-]+)",
            section
        ):
            status_values[key] = value

    # Map serial measurements to dashboard fields.
    measurements = {
        "angle": number("ANGLE"),
        "gyro": number("GYRO"),
        "accel": number("ACCDEV"),
        "emg": number("EMG"),
        "temperature": number("TEMP")
    }

    with data_lock:

        # Only replace a reading when a valid new measurement arrives.
        # An NA value will not erase the last valid measurement.
        for key, value in measurements.items():
            if value is not None:
                latest_reading[key] = value

        # Flags and device status are updated on every valid status line.
        latest_reading["flags"] = flags

        latest_reading["led"] = (
            status_values.get("LED") == "ON"
        )

        latest_reading["buzzer"] = (
            status_values.get("SOUND") == "ON"
        )

        latest_reading["ble_connected"] = (
            status_values.get("BLE") == "OK"
        )

        latest_reading["imu_connected"] = (
            status_values.get("IMU") == "OK"
        )

        latest_reading["timestamp"] = datetime.now().strftime(
            "%H:%M:%S.%f"
        )[:-3]

        latest_reading["sample_id"] += 1
        latest_reading["connected"] = True

        last_data_time = time.time()


def process_command_queue():
    global serial_connection

    try:
        command = command_queue.get_nowait()
    except queue.Empty:
        return

    seq, values = command

    try:
        line = (
            f"SET,{seq},"
            f"{values['emg_on']},{values['emg_off']},"
            f"{values['angle_on']},{values['angle_off']},"
            f"{values['gyro_on']},{values['gyro_off']},"
            f"{values['accel_on']},{values['accel_off']},"
            f"{values['temp_on']}\n"
        )

        serial_connection.write(line.encode("utf-8"))
        serial_connection.flush()

        print(
            f"[ARDUINO TX] {line.strip()}",
            flush=True
        )

    except Exception as error:
        with command_lock:
            item = pending_commands.get(seq)

            if item:
                item["error"] = str(error)
                item["event"].set()


def read_serial():
    global serial_connection, running, last_data_time

    while running:
        try:
            if (
                serial_connection is None
                or not serial_connection.is_open
            ):
                port = find_arduino_port()

                if not port:
                    time.sleep(1)
                    continue

                print(
                    f"Connecting to Arduino on {port}",
                    flush=True
                )

                serial_connection = serial.Serial(
                    port,
                    BAUD_RATE,
                    timeout=0.02,
                    write_timeout=2
                )

                time.sleep(2)

                with data_lock:
                    latest_reading["connected"] = True

                print(
                    "Arduino serial connection established",
                    flush=True
                )

            process_command_queue()

            raw_line = serial_connection.readline()

            if raw_line:
                line = raw_line.decode(
                    "utf-8",
                    errors="ignore"
                ).strip()

                if line:
                    parse_serial_line(line)

        except Exception as error:
            print(
                f"Serial error: {error}",
                flush=True
            )

            try:
                if serial_connection:
                    serial_connection.close()
            except Exception:
                pass

            serial_connection = None

            with data_lock:
                latest_reading["connected"] = False
                latest_reading["ble_connected"] = False
                latest_reading["imu_connected"] = False

            time.sleep(1)


def start_serial_reader():
    global reader_thread, running

    if reader_thread and reader_thread.is_alive():
        return

    running = True

    reader_thread = threading.Thread(
        target=read_serial,
        daemon=True
    )

    reader_thread.start()


def stop_serial_reader():
    global running, serial_connection

    running = False

    if serial_connection:
        try:
            serial_connection.close()
        except Exception:
            pass

    serial_connection = None


def get_latest_reading():
    with data_lock:
        result = dict(latest_reading)
        result["flags"] = dict(latest_reading["flags"])

        # Mark the connection inactive if no serial data has arrived recently.
        if time.time() - last_data_time > 3:
            result["connected"] = False
            result["ble_connected"] = False
            result["imu_connected"] = False

        return result


def send_thresholds_to_hardware(values, timeout=10):
    global sequence_number

    with data_lock:
        if not latest_reading["connected"]:
            return False, "Receiver Arduino is not connected."

        if not latest_reading["ble_connected"]:
            return (
                False,
                "Receiver is connected, but sender BLE is not connected."
            )

    with command_lock:
        sequence_number = (sequence_number + 1) % 256
        seq = sequence_number

        event = threading.Event()

        pending_commands[seq] = {
            "event": event,
            "error": None
        }

    command_queue.put((seq, values))

    completed = event.wait(timeout)

    with command_lock:
        item = pending_commands.pop(seq, None)

    if not completed:
        return (
            False,
            "Timed out waiting for hardware acknowledgment."
        )

    if item and item["error"]:
        return False, item["error"]

    return True, "Thresholds acknowledged by sender and receiver."
