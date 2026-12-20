import argparse
import sys
import threading
import time
import urllib.request

import cv2
import serial
import serial.tools.list_ports


def pick_port():
    ports = list(serial.tools.list_ports.comports())
    for p in ports:
        text = f"{p.description} {p.manufacturer or ''}".lower()
        if any(k in text for k in ("cp210", "ch340", "ch910", "usb serial", "uart", "silicon labs")):
            return p.device
    if ports:
        return ports[0].device
    sys.exit("No serial port found. Is the ESP32 plugged in?")


def read_from_esp(ser):
    while True:
        try:
            line = ser.readline().decode(errors="replace").rstrip()
            if line:
                print("ESP32:", line)
        except serial.SerialException:
            print("Lost connection to the ESP32")
            return


def send_typed_commands(ser):
    for line in sys.stdin:
        ser.write((line.strip() + "\n").encode())


def make_camera_faster(stream_url):
    # Ask the ESP32-CAM for smaller pictures (320x240) so they arrive faster over WiFi.
    base = stream_url.split(":81")[0]
    for var, val in (("framesize", 5), ("quality", 15)):
        try:
            urllib.request.urlopen(f"{base}/control?var={var}&val={val}", timeout=3).read()
        except Exception:
            print(f"(couldn't set camera {var} - continuing anyway)")


class LatestFrame:
    """Reads the camera in the background and keeps ONLY the newest picture,
    so the face detection never works on old, delayed frames."""

    def __init__(self, source):
        self.source = source
        self.cap = cv2.VideoCapture(source)
        try:
            self.cap.set(cv2.CAP_PROP_BUFFERSIZE, 1)
        except Exception:
            pass
        self.frame = None
        self.lock = threading.Lock()
        self.running = True
        threading.Thread(target=self._loop, daemon=True).start()

    def opened(self):
        return self.cap.isOpened()

    def _loop(self):
        while self.running:
            ok, frame = self.cap.read()
            if not ok:
                time.sleep(0.3)
                self.cap.release()
                self.cap = cv2.VideoCapture(self.source)
                continue
            with self.lock:
                self.frame = frame

    def read(self):
        with self.lock:
            f = self.frame
            self.frame = None
        return f

    def stop(self):
        self.running = False
        self.cap.release()


def main():
    ap = argparse.ArgumentParser()
    ap.add_argument("--port")
    ap.add_argument("--camera", type=int, default=0)
    ap.add_argument("--stream")
    args = ap.parse_args()

    port = args.port or pick_port()
    print("Using port", port)
    ser = serial.Serial(port, 115200, timeout=1)
    time.sleep(2)

    threading.Thread(target=read_from_esp, args=(ser,), daemon=True).start()
    threading.Thread(target=send_typed_commands, args=(ser,), daemon=True).start()

    if args.stream:
        make_camera_faster(args.stream)
    source = args.stream if args.stream else args.camera

    cam = LatestFrame(source)
    if not cam.opened():
        sys.exit("Couldn't open the camera. Check you're on FeedMate-Cam WiFi and the address works in Chrome.")

    faces_model = cv2.CascadeClassifier(cv2.data.haarcascades + "haarcascade_frontalface_default.xml")
    last_send = 0.0
    msg = "N"

    while True:
        frame = cam.read()
        if frame is None:
            if cv2.waitKey(10) & 0xFF == ord("q"):
                break
            continue

        h, w = frame.shape[:2]
        if w > 400:                                  # work on a small copy = much faster
            scale = 320 / w
            frame = cv2.resize(frame, (320, int(h * scale)))
            h, w = frame.shape[:2]

        gray = cv2.cvtColor(frame, cv2.COLOR_BGR2GRAY)
        faces = faces_model.detectMultiScale(gray, scaleFactor=1.2, minNeighbors=5, minSize=(40, 40))

        cv2.line(frame, (w // 2, 0), (w // 2, h), (200, 200, 200), 1)

        if len(faces) > 0:
            x, y, fw, fh = max(faces, key=lambda f: f[2] * f[3])
            cx = x + fw // 2
            offset = int((cx - w / 2) / (w / 2) * 100)
            msg = f"F {offset}"
            cv2.rectangle(frame, (x, y), (x + fw, y + fh), (0, 200, 0), 2)
            cv2.putText(frame, f"face {offset}", (5, 20), cv2.FONT_HERSHEY_SIMPLEX, 0.6, (0, 200, 0), 2)
        else:
            msg = "N"
            cv2.putText(frame, "no face", (5, 20), cv2.FONT_HERSHEY_SIMPLEX, 0.6, (0, 0, 255), 2)

        now = time.time()
        if now - last_send > 0.1:
            ser.write((msg + "\n").encode())
            last_send = now

        cv2.imshow("FeedMate camera (q to quit)", cv2.resize(frame, (w * 2, h * 2)))
        if cv2.waitKey(1) & 0xFF == ord("q"):
            break

    cam.stop()
    cv2.destroyAllWindows()
    ser.close()


if __name__ == "__main__":
    main()
