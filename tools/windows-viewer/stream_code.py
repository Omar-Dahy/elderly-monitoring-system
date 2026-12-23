import cv2
import win32gui
import win32con
import time

# url = "rtsp://YOUR_PI_HOST:8554/stream"
# url = "rtsp://YOUR_PI_HOST:8554/stream"
url = "rtsp://YOUR_PI_HOST:8554/stream"

window_name = "Stream"

cap = cv2.VideoCapture(url)

if not cap.isOpened():
    print("Failed to connect")
    exit()

cv2.namedWindow(window_name, cv2.WINDOW_NORMAL)

# Wait a little so window gets created
time.sleep(0.5)

# Get window handle
hwnd = win32gui.FindWindow(None, window_name)

# Make window always on top
win32gui.SetWindowPos(
    hwnd,
    win32con.HWND_TOPMOST,
    100, 100,      # x, y position
    800, 600,      # width, height
    0
)

while True:
    ret, frame = cap.read()

    if not ret:
        break

    cv2.imshow(window_name, frame)

    # ESC to exit
    if cv2.waitKey(1) == 27:
        break

cap.release()
cv2.destroyAllWindows()
