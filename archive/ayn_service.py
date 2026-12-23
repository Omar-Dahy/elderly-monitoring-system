#!/usr/bin/env python3
"""
Ayn Smart Stand Service
Runs as a background service without requiring a screen/TTY
"""

import serial
import threading
import time
import subprocess
import sys
import logging
from pathlib import Path

# ================= LOGGING SETUP =================
# Create logs directory
LOG_DIR = Path.home() / "ayn_logs"
LOG_DIR.mkdir(exist_ok=True)

# Setup logging to file
logging.basicConfig(
    level=logging.INFO,
    format='%(asctime)s [%(levelname)s] %(message)s',
    handlers=[
        logging.FileHandler(LOG_DIR / "ayn_service.log"),
        logging.StreamHandler(sys.stdout)  # Also output to console when run manually
    ]
)

logger = logging.getLogger(__name__)

# ================= GLOBAL VARIABLES =================
ser = None

button_state = "UNKNOWN"
LONG_PRESS_TIME = 5.0

esp_status = "UNKNOWN"
esp_wifi_ssid = ""
esp_wifi_pass = ""
esp_wifi_ip = ""

raspberry_connected = False
last_connected_ssid = None

# Connection retry settings
MAX_WIFI_RETRIES = 3
wifi_retry_count = 0


# ================= COMMAND RUNNER =================
def run_cmd(cmd, timeout=30):
    """Run a shell command and return result"""
    try:
        result = subprocess.run(
            cmd,
            capture_output=True,
            text=True,
            timeout=timeout
        )
        if result.returncode != 0:
            logger.warning(f"Command failed: {' '.join(cmd)} - {result.stderr.strip()}")
        return result
    except subprocess.TimeoutExpired:
        logger.error(f"Command timeout: {' '.join(cmd)}")
        return None
    except Exception as e:
        logger.error(f"Command exception: {' '.join(cmd)} - {e}")
        return None


# ================= SERIAL CONNECTION =================
def connect_serial():
    """Connect to ESP32 via serial with retry logic"""
    retry_count = 0
    max_retries = 5

    while retry_count < max_retries:
        try:
            s = serial.Serial("/dev/ttyUSB0", 115200, timeout=1)
            s.reset_input_buffer()
            s.reset_output_buffer()
            logger.info("Connected to ESP32 on /dev/ttyUSB0")
            return s
        except serial.SerialException as e:
            retry_count += 1
            logger.warning(f"Serial connection attempt {retry_count}/{max_retries} failed: {e}")
            time.sleep(3)
        except Exception as e:
            retry_count += 1
            logger.error(f"Unexpected error connecting to serial: {e}")
            time.sleep(3)

    logger.error("Failed to connect to ESP32 after maximum retries")
    return None


# ================= WIFI HELPERS =================
def is_wifi_available():
    """Check if WiFi interface is available"""
    try:
        result = run_cmd(["nmcli", "radio", "wifi"], timeout=5)
        return result and "enabled" in result.stdout.lower()
    except:
        return False


def get_current_connection():
    """Get currently connected WiFi SSID"""
    try:
        result = run_cmd(["nmcli", "-t", "-f", "ACTIVE,SSID", "dev", "wifi"], timeout=5)
        if not result:
            return None

        for line in result.stdout.splitlines():
            if line.startswith("yes:"):
                ssid = line.split(":", 1)[1].strip()
                return ssid if ssid else None
        return None
    except:
        return None


def is_connected(ssid):
    """Check if connected to specific SSID"""
    current = get_current_connection()
    return current == ssid if current else False


def connect_wifi(ssid, password):
    """Connect Raspberry Pi to WiFi network"""
    global raspberry_connected, wifi_retry_count

    try:
        logger.info(f"Attempting to connect to WiFi: {ssid}")

        # Check if already connected
        if is_connected(ssid):
            logger.info(f"Already connected to {ssid}")
            raspberry_connected = True
            wifi_retry_count = 0
            return True

        # Enable WiFi radio
        run_cmd(["nmcli", "radio", "wifi", "on"], timeout=5)
        time.sleep(1)

        # Delete existing connection if it exists
        run_cmd(["nmcli", "con", "delete", ssid], timeout=5)
        time.sleep(1)

        # Rescan for networks
        run_cmd(["nmcli", "dev", "wifi", "rescan"], timeout=10)
        time.sleep(2)

        # Connect to network
        result = run_cmd([
            "nmcli", "dev", "wifi", "connect",
            ssid,
            "password", password
        ], timeout=30)

        if result and result.returncode == 0:
            logger.info(f"Successfully connected to {ssid}")
            raspberry_connected = True
            wifi_retry_count = 0
            send("6:RPi: Connected")
            return True
        else:
            wifi_retry_count += 1
            logger.error(f"Failed to connect to {ssid} (attempt {wifi_retry_count})")
            raspberry_connected = False
            send("6:RPi: Connect Failed")
            return False

    except Exception as e:
        wifi_retry_count += 1
        logger.error(f"WiFi connection error: {e}")
        raspberry_connected = False
        return False


def disconnect_wifi(ssid):
    """Disconnect from WiFi network"""
    global raspberry_connected

    try:
        logger.info(f"Disconnecting from {ssid}")

        # Disconnect device
        run_cmd(["nmcli", "dev", "disconnect", "wlan0"], timeout=10)

        # Delete connection profile
        run_cmd(["nmcli", "con", "delete", ssid], timeout=10)

        raspberry_connected = False
        logger.info("WiFi disconnected")
        return True

    except Exception as e:
        logger.error(f"WiFi disconnect error: {e}")
        return False


# ================= SERIAL SEND =================
def send(cmd):
    """Send command to ESP32 via serial"""
    global ser
    try:
        if ser and ser.is_open:
            ser.write((cmd + "\n").encode())
            ser.flush()
            time.sleep(0.05)
        else:
            logger.warning("Serial not available for sending")
    except serial.SerialException as e:
        logger.error(f"Serial send error: {e}")
        ser = None
    except Exception as e:
        logger.error(f"Unexpected send error: {e}")


# ================= DISPLAY =================
def update_status_display():
    """Update TFT display with current status"""
    global esp_status, esp_wifi_ssid, esp_wifi_ip, raspberry_connected

    send("CLEAR")
    time.sleep(0.1)

    send("0:=== System Status ===")

    if esp_status == "CONNECTED":
        send("1:ESP: Connected")
        ssid_display = esp_wifi_ssid[:18] if len(esp_wifi_ssid) > 18 else esp_wifi_ssid
        send(f"2:SSID: {ssid_display}")

        if len(esp_wifi_ip) > 18:
            send("3:IP:")
            send(f"4:{esp_wifi_ip}")
        else:
            send(f"3:IP: {esp_wifi_ip}")

    elif esp_status == "DISCONNECTED":
        send("1:ESP: Disconnected")
        send("2:AP Mode Active")
    else:
        send("1:ESP: Initializing...")

    if raspberry_connected:
        send("6:RPi: Connected")
    else:
        send("6:RPi: Connecting...")


# ================= SERIAL READER =================
def read_serial():
    """Main serial reading loop"""
    global ser, button_state
    global esp_status, esp_wifi_ssid, esp_wifi_pass, esp_wifi_ip
    global raspberry_connected, last_connected_ssid, wifi_retry_count

    press_start_time = None
    is_pressed = False

    while True:
        try:
            # Reconnect if serial is closed
            if ser is None or not ser.is_open:
                logger.info("Serial connection lost, reconnecting...")
                ser = connect_serial()
                if ser is None:
                    time.sleep(5)
                    continue

            # Read line from serial
            line = ser.readline().decode(errors="ignore").strip()
            if not line:
                continue

            logger.debug(f"ESP: {line}")

            # ===== BUTTON EVENTS =====
            if line.startswith("BTN:"):
                val = line.split(":")[1]

                if val == "0" and not is_pressed:
                    is_pressed = True
                    press_start_time = time.time()
                    send("BUZZER_ON")
                    logger.info("Button pressed")

                elif val == "1" and is_pressed:
                    is_pressed = False
                    duration = time.time() - press_start_time
                    send("BUZZER_OFF")

                    if duration >= LONG_PRESS_TIME:
                        logger.warning(f"Long press detected ({duration:.1f}s) - Rebooting system")
                        send("CLEAR")
                        time.sleep(0.1)
                        send("5:Rebooting RPi...")
                        time.sleep(1)
                        run_cmd(["sudo", "reboot"])
                    else:
                        logger.info(f"Short press detected ({duration:.1f}s)")

            # ===== ESP READY =====
            elif line == "ESP_READY":
                logger.info("ESP32 ready, requesting WiFi status")
                time.sleep(1)
                send("GET_WIFI_STATUS")

            # ===== WIFI CREDENTIALS =====
            elif line.startswith("WIFI_CREDENTIALS:"):
                data = line.split(":", 1)[1]
                parts = data.split(",")

                if len(parts) >= 3:
                    esp_wifi_ssid = parts[0].strip()
                    esp_wifi_pass = parts[1].strip()
                    esp_wifi_ip = parts[2].strip()

                    logger.info(f"Received WiFi credentials - SSID: {esp_wifi_ssid}, IP: {esp_wifi_ip}")

                    # Update display
                    update_status_display()

            # ===== ESP STATUS =====
            elif line.startswith("ESP_STATUS:"):
                new_status = line.split(":")[1].strip()

                if new_status != esp_status:
                    esp_status = new_status
                    logger.info(f"ESP status changed to: {esp_status}")

                    if esp_status == "DISCONNECTED":
                        # ESP disconnected from WiFi
                        if last_connected_ssid:
                            disconnect_wifi(last_connected_ssid)
                        raspberry_connected = False
                        last_connected_ssid = None
                        wifi_retry_count = 0

                    elif esp_status == "CONNECTED" and esp_wifi_ssid:
                        # ESP connected to WiFi - connect RPi too
                        if esp_wifi_ssid != last_connected_ssid:
                            if not is_connected(esp_wifi_ssid) and wifi_retry_count < MAX_WIFI_RETRIES:
                                logger.info(f"Connecting Raspberry Pi to {esp_wifi_ssid}")
                                if connect_wifi(esp_wifi_ssid, esp_wifi_pass):
                                    last_connected_ssid = esp_wifi_ssid
                                    wifi_retry_count = 0
                                else:
                                    if wifi_retry_count >= MAX_WIFI_RETRIES:
                                        logger.error(f"Max WiFi retries reached for {esp_wifi_ssid}")

                    update_status_display()

        except serial.SerialException as e:
            logger.error(f"Serial exception: {e}")
            ser = None
            time.sleep(2)
        except Exception as e:
            logger.error(f"Serial read error: {e}", exc_info=True)
            time.sleep(1)


# ================= RASPBERRY PI STATUS =================
def check_raspberry_status():
    """Monitor Raspberry Pi network status"""
    global raspberry_connected

    while True:
        try:
            # Check if we have an IP address
            result = run_cmd(["hostname", "-I"], timeout=5)

            if result and result.stdout.strip():
                has_network = True
            else:
                has_network = False

            # Update status if changed
            if has_network != raspberry_connected:
                raspberry_connected = has_network
                status_str = "UP" if has_network else "DOWN"
                logger.info(f"Raspberry Pi network status: {status_str}")
                update_status_display()

        except Exception as e:
            logger.error(f"Status check error: {e}")

        time.sleep(15)  # Check every 15 seconds


# ================= STARTUP =================
def startup_sequence():
    """Initial startup sequence"""
    logger.info("Starting Ayn Smart Stand Service")

    # Wait for ESP32 to be fully ready
    time.sleep(3)

    send("CLEAR")
    time.sleep(0.1)
    send("0:Ayn System")
    time.sleep(0.1)
    send("1:Starting...")
    time.sleep(0.1)
    send("2:Raspberry Pi Ready")

    time.sleep(2)
    send("GET_WIFI_STATUS")

    logger.info("Startup sequence complete")


# ================= MAIN =================
def main():
    """Main entry point"""
    global ser

    logger.info("=" * 50)
    logger.info("Ayn Smart Stand Service Starting")
    logger.info(f"Logging to: {LOG_DIR / 'ayn_service.log'}")
    logger.info("=" * 50)

    # Connect to ESP32
    ser = connect_serial()
    if ser is None:
        logger.error("Failed to establish serial connection. Exiting.")
        sys.exit(1)

    # Start background threads
    logger.info("Starting background threads")
    serial_thread = threading.Thread(target=read_serial, daemon=True, name="SerialReader")
    status_thread = threading.Thread(target=check_raspberry_status, daemon=True, name="StatusChecker")

    serial_thread.start()
    status_thread.start()

    # Run startup sequence
    startup_sequence()

    logger.info("Service is running")
    logger.info("Press Ctrl+C to stop (if running in foreground)")
    logger.info("Long press button for 5s to reboot Raspberry Pi")

    # Keep service alive
    try:
        while True:
            time.sleep(1)
    except KeyboardInterrupt:
        logger.info("Service stopped by user")
        send("CLEAR")
        time.sleep(0.1)
        send("4:Service Stopped")
    except Exception as e:
        logger.error(f"Unexpected error in main loop: {e}", exc_info=True)
    finally:
        if ser and ser.is_open:
            ser.close()
        logger.info("Service shutdown complete")


if __name__ == "__main__":
    main()
