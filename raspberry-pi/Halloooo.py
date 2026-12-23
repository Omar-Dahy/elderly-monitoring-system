import os
import serial
import threading
import time
import subprocess

# ================= GLOBAL VARIABLES =================
ser = None

LONG_PRESS_TIME = 3.0

esp_wifi_ssid = ""
esp_wifi_pass = ""
esp_wifi_ip   = ""

raspberry_connected = False
last_connected_ssid = None
commands_executed   = False
camera_started      = False  # ✅ متغير منفصل للكاميرا

# ✅ Lock عشان نمنع أكتر من thread يشغّل الـ connect في نفس الوقت
connect_lock = threading.Lock()

# ================= COMMAND RUNNER =================
def run_cmd(cmd):
    try:
        result = subprocess.run(cmd, capture_output=True, text=True)
        if result.returncode != 0:
            print("[CMD ERROR]", result.stderr.strip())
        return result
    except Exception as e:
        print("[CMD EXCEPTION]", e)
        return None

# ================= SERIAL CONNECTION =================
def connect_serial():
    while True:
        try:
            s = serial.Serial("/dev/ttyACM0", 115200, timeout=1)
            print("[Serial] Connected to ESP32")
            return s
        except Exception:
            print("[Serial] Waiting for ESP32...")
            time.sleep(2)

# ================= WIFI HELPERS =================
def is_connected(ssid):
    try:
        result = run_cmd(["nmcli", "-t", "-f", "ACTIVE,SSID", "dev", "wifi"])
        if not result:
            return False
        for line in result.stdout.splitlines():
            if line.startswith("yes:") and ssid in line:
                return True
        return False
    except:
        return False

def connect_wifi(ssid, password):
    try:
        print(f"[WiFi] Connecting to {ssid}...")
        run_cmd(["nmcli", "radio", "wifi", "on"])
        run_cmd(["nmcli", "dev", "wifi", "rescan"])
        run_cmd(["nmcli", "con", "delete", ssid])
        result = run_cmd([
            "nmcli", "-w", "15",
            "dev", "wifi", "connect",
            ssid,
            "password", password
        ])
        if result and result.returncode == 0:
            print("[WiFi] Connected successfully")
            return True
        print("[WiFi] Failed to connect")
        return False
    except Exception as e:
        print("[WiFi ERROR]", e)
        return False

def disconnect_wifi(ssid):
    try:
        if not ssid:
            return True
        print(f"[WiFi] Disconnecting from {ssid}...")
        run_cmd(["nmcli", "dev", "disconnect", "wlan0"])
        run_cmd(["nmcli", "con", "delete", ssid])
        return True
    except Exception as e:
        print("[WiFi DISCONNECT ERROR]", e)
        return False

# ================= SERIAL SEND =================
def send(cmd):
    global ser
    try:
        if ser:
            ser.write((cmd + "\n").encode())
            time.sleep(0.02)
    except Exception as e:
        print("[Serial Send Error]", e)

# ================= NOTIFY ESP =================
def notify_esp_rpi_connected():
    send("RPI_CONNECTED")
    print("[Notify] Sent RPI_CONNECTED over serial")

def notify_esp_rpi_disconnected():
    send("RPI_DISCONNECTED")
    print("[Notify] Sent RPI_DISCONNECTED over serial")

# ================= CAMERA & COMMANDS =================
def stop_camera():
    """✅ وقّف الكاميرا لو شغّالة"""
    global camera_started
    print("[Camera] Stopping streams...")
    run_cmd(["pkill", "-f", "rpicam-vid"])
    run_cmd(["pkill", "-f", "ffmpeg"])
    run_cmd(["pkill", "-f", "mediamtx"])
    camera_started = False
    time.sleep(1)

def run_post_connect_commands():
    global commands_executed, camera_started

    # ✅ وقّف أي stream قديم الأول
    stop_camera()

    print("[Commands] Running post-connect commands...")

    try:
        mediamtx_proc = subprocess.Popen(
            ["./mediamtx"],
            cwd=os.path.expanduser("~/mediamtx"),
            stdout=subprocess.DEVNULL,
            stderr=subprocess.DEVNULL
        )
        print(f"[Camera] mediamtx started (pid={mediamtx_proc.pid})")
    except Exception as e:
        print("[Camera] mediamtx start error:", e)
        return False  # ✅ بنرجّع False بدل ما نعدّل commands_executed هنا

    time.sleep(3)

    cam_cmd = (
        "rpicam-vid -t 0 --codec h264 --inline -o - | "
        "ffmpeg -re -f h264 -i - -c:v copy -rtsp_transport tcp "
        "-f rtsp rtsp://localhost:8554/stream"
    )
    try:
        subprocess.Popen(
            cam_cmd,
            shell=True,
            stdout=subprocess.DEVNULL,
            stderr=subprocess.DEVNULL
        )
        print("[Camera] Stream pipeline started")
        camera_started    = True
        commands_executed = True
        print("[Commands] Post-connect commands done")
        return True
    except Exception as e:
        print("[Camera] Stream start error:", e)
        return False

# ================= DISPLAY =================
def update_status_display():
    """✅ بس بتحدّث حالة الـ RPI في اللوب الرئيسي — الـ ESP شاشته مستقلة"""
    pass  # الـ ESP32 بيتحكم في شاشته بشكل كامل — مش محتاجين نبعتله screen commands

# ================= CONNECTION FLOW =================
connect_thread = None

def _try_connect_and_start(ssid, password):
    """
    Stage 1: Connect Pi to WiFi
    Stage 2: Start camera stream
    Stage 3: Notify ESP that Pi is connected
    """
    global raspberry_connected, last_connected_ssid, commands_executed

    # ✅ منع التكرار بـ lock
    if not connect_lock.acquire(blocking=False):
        print("[Connect] Already connecting — skipped duplicate")
        return

    try:
        print(f"[Stage 1] Joining WiFi: {ssid}")
        success = connect_wifi(ssid, password)

        if not success:
            print("[Stage 1] WiFi join failed — aborting")
            raspberry_connected = False
            notify_esp_rpi_disconnected()
            return

        last_connected_ssid = ssid
        print("[Stage 1] WiFi joined OK")

        time.sleep(2)

        print("[Stage 2] Starting camera stream")
        commands_executed = False
        ok = run_post_connect_commands()

        if not ok:
            print("[Stage 2] Camera failed — not notifying ESP")
            # ✅ لو الكاميرا فشلت، مش بنعلّم الـ ESP إن الـ Pi connected
            return

        print("[Stage 3] Notifying ESP that Pi is ready")
        raspberry_connected = True
        notify_esp_rpi_connected()
        print("[Stage 3] Done — system fully up")

    finally:
        connect_lock.release()

def _spawn_connect():
    global connect_thread
    # ✅ بنشوف لو في thread شغّال فعلاً
    if connect_thread and connect_thread.is_alive():
        print("[Connect] Already connecting, skipping duplicate request")
        return
    connect_thread = threading.Thread(
        target=_try_connect_and_start,
        args=(esp_wifi_ssid, esp_wifi_pass),
        daemon=True
    )
    connect_thread.start()

# ================= DISCONNECT HANDLER =================
def handle_disconnect():
    """✅ دالة مركزية للفصل — بتتّصل من أكتر من مكان"""
    global raspberry_connected, last_connected_ssid, commands_executed
    old_ssid = last_connected_ssid or esp_wifi_ssid
    stop_camera()
    disconnect_wifi(old_ssid)
    raspberry_connected = False
    last_connected_ssid = None
    commands_executed   = False
    notify_esp_rpi_disconnected()
    print("[Disconnect] Done — Pi fully disconnected")

# ================= SERIAL READER =================
def read_serial():
    global ser
    global esp_wifi_ssid, esp_wifi_pass, esp_wifi_ip
    global raspberry_connected, last_connected_ssid, commands_executed

    press_start_time = None
    is_pressed = False

    while True:
        try:
            if ser is None:
                ser = connect_serial()

            line = ser.readline().decode(errors="ignore").strip()
            if not line:
                continue

            print("[ESP]", line)

            # ===== BUTTON =====
            if line.startswith("BTN:"):
                val = line.split(":")[1]
                if val == "0" and not is_pressed:
                    is_pressed = True
                    press_start_time = time.time()
                    send("BUZZER_ON")
                elif val == "1" and is_pressed:
                    is_pressed = False
                    duration = time.time() - press_start_time
                    send("BUZZER_OFF")
                    if duration >= LONG_PRESS_TIME:
                        print("[BTN] LONG PRESS")
                        time.sleep(1)
                        run_cmd(["reboot"])
                    else:
                        print("[BTN] SHORT PRESS")
                        send("SHORT_PRESS")

            # ===== BTN_PRESS =====
            elif line == "BTN_PRESS":
                print("[BTN] PRESS from ESP")

            # ===== ESP READY =====
            elif line == "ESP_READY":
                send("GET_WIFI_STATUS")

            # ===== WIFI CREDENTIALS =====
            # المشغّل الوحيد لـ WiFi connection على الـ Pi
            elif line.startswith("WIFI_CREDENTIALS:"):
                data = line.split(":", 1)[1]
                parts = data.split(",")
                if len(parts) >= 2:
                    new_ssid = parts[0]
                    new_pass = parts[1]
                    new_ip   = parts[2] if len(parts) >= 3 else ""

                    # ✅ بنحدّث المتغيرات دايماً
                    esp_wifi_ssid = new_ssid
                    esp_wifi_pass = new_pass
                    esp_wifi_ip   = new_ip
                    print(f"[Credentials] SSID={esp_wifi_ssid} IP={esp_wifi_ip}")

                    if new_ssid and new_ssid != last_connected_ssid:
                        # ✅ SSID جديد — نفصل القديم الأول لو فيه
                        if raspberry_connected:
                            print("[Credentials] New SSID detected — disconnecting first")
                            handle_disconnect()
                        _spawn_connect()
                    elif new_ssid == last_connected_ssid and raspberry_connected:
                        print("[Credentials] Already connected to this SSID — OK")
                    elif new_ssid == last_connected_ssid and not raspberry_connected:
                        # ✅ نفس الـ SSID بس مش connected — نحاول تاني
                        print("[Credentials] Same SSID but not connected — retrying")
                        _spawn_connect()

            # ===== WIFI CONNECTING (ESP switched networks) =====
            elif line.startswith("WIFI_CONNECTING:"):
                new_ssid = line.split(":", 1)[1]
                print(f"[ESP] Connecting to {new_ssid}")
                # ✅ لو الـ SSID اتغيّر، نفصل القديم
                if new_ssid != last_connected_ssid:
                    threading.Thread(target=handle_disconnect, daemon=True).start()

            # ===== ESP STATUS =====
            elif line.startswith("ESP_STATUS:"):
                status = line.split(":", 1)[1]
                print("[STATUS]", status)
                if status == "DISCONNECTED":
                    # ✅ الـ WiFi اتقطع من الـ ESP — نفصل الـ Pi برضه
                    threading.Thread(target=handle_disconnect, daemon=True).start()
                elif status == "CONNECTED":
                    pass  # الـ credentials هتيجي في سطر WIFI_CREDENTIALS

            # ===== WIFI_LOST من الـ ESP =====
            elif line == "WIFI_LOST":
                print("[ESP] WiFi lost — disconnecting Pi")
                threading.Thread(target=handle_disconnect, daemon=True).start()

            # ===== STATUS BLOCK LINES =====
            elif line.startswith("WIFI_SSID:"):
                val = line.split(":", 1)[1]
                if val != "NONE":
                    esp_wifi_ssid = val

            elif line.startswith("WIFI_IP:"):
                val = line.split(":", 1)[1]
                if val != "NONE":
                    esp_wifi_ip = val

        except Exception as e:
            print("[Serial Loop Error]", e)
            ser = None
            time.sleep(1)

# ================= STARTUP =================
def startup_sequence():
    print("[System] Booting...")
    time.sleep(5)
    send("GET_WIFI_STATUS")

# ================= MAIN =================
if __name__ == "__main__":
    print("=" * 40)
    print("Ayn Service Starting")
    print("=" * 40)

    ser = connect_serial()

    threading.Thread(target=read_serial, daemon=True).start()

    startup_sequence()

    print("[System] Running")

    try:
        while True:
            time.sleep(1)
    except KeyboardInterrupt:
        print("[System] Stopped")
        stop_camera()
