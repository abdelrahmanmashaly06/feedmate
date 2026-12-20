# FeedMate: Assistive Feeding Robot

A robot arm that finds the user, scoops food from a plate and brings the spoon to their mouth. Built as a team college project at AAST and demoed live in December 2026.

![FeedMate](feedmate.jpg)

## How it works

```
ESP32-CAM --WiFi--> Laptop (Python + OpenCV) --USB serial--> ESP32 --> 4 servos, ultrasonic sensor, thermometer
```

1. The **ESP32-CAM** creates its own WiFi network and streams video.
2. A **Python script** on the laptop detects the user's face with OpenCV and sends its position to the main board about 10 times a second.
3. The **ESP32** makes every decision and drives the arm.

**One bite:** check the food temperature → sweep to find the user → wait until they're 15–25 cm away and facing the robot → scoop → lift → turn to the user → approach slowly (slows under 15 cm, stops at 10 cm) → wait for the user to lean back → return home.

## Features

- Face tracking that turns the base to keep the user centred
- Teach mode: plate, lifted and mouth positions are taught by command and saved to flash, so they survive power-off
- Every move happens 1° at a time and can be stopped instantly with `stop`
- Safety checks: food temperature limit, slow approach near the face, and fallback to the ultrasonic sensor if the camera drops
- Arm rises before turning, so it never sweeps low across the table

## Hardware

| Part | ESP32 pin | Job |
|---|---|---|
| Base servo | G32 | Turns the arm left / right |
| Upper base servo | G33 | Leans the arm forward / back |
| Head servo | G25 | Tilts the spoon holder |
| Spoon servo | G26 | Tips the spoon to scoop / hold |
| HC-SR04 ultrasonic | Trig G27, Echo G14 | Distance to the user |
| DS18B20 thermometer | G2 | Food temperature |
| ESP32-CAM (AI-Thinker) | separate board | Video over WiFi |

## Files

| File | Runs on |
|---|---|
| `FeedMate.ino` | Main ESP32 (libraries: ESP32Servo, OneWire, DallasTemperature) |
| `CameraWebServer.ino` | ESP32-CAM (main tab of Espressif's CameraWebServer example) |
| `feedmate_camera.py` | Laptop (`pip install "opencv-python<5" pyserial`) |

## Running it

1. Power the ESP32, the ESP32-CAM and the servo supply.
2. Connect the laptop to the **FeedMate-Cam** WiFi.
3. Run `python feedmate_camera.py --port COM3 --stream http://192.168.4.1:81/stream`
4. Sit about 20 cm from the robot and type `go`. Type `stop` at any time.

Other commands: `rest`, `p`, `save plate` / `save lifted` / `save mouth`, `show`, `d`, `scan`, `temp`, `cam`.

## Team

- Abdelrahman Mashaly (team leader)
- Hala
- Mennatullah
- Jannah
- Aly

Supervisors: Dr. Essam Seddik, Eng. Reham Ramadan
