#include <Arduino.h>
#include "esp_camera.h"
#include <WiFi.h>

// ===========================
// Select camera model in board_config.h  (make sure CAMERA_MODEL_AI_THINKER is the only one on)
// ===========================
#include "board_config.h"

// ===========================
// The camera makes its OWN WiFi network - no router or phone needed.
// Connect the laptop to this network. Password must be at least 8 characters.
// ===========================
const char *ssid = "FeedMate-Cam";
const char *password = "feedmate123";

// If the picture in the browser is upside down or mirrored, change these to true
const bool FLIP_UPSIDE_DOWN = false;
const bool MIRROR = false;

void startCameraServer();
void setupLedFlash();

void setup() {
  Serial.begin(115200);
  Serial.setDebugOutput(true);
  Serial.println();

  camera_config_t config;
  config.ledc_channel = LEDC_CHANNEL_0;
  config.ledc_timer = LEDC_TIMER_0;
  config.pin_d0 = Y2_GPIO_NUM;
  config.pin_d1 = Y3_GPIO_NUM;
  config.pin_d2 = Y4_GPIO_NUM;
  config.pin_d3 = Y5_GPIO_NUM;
  config.pin_d4 = Y6_GPIO_NUM;
  config.pin_d5 = Y7_GPIO_NUM;
  config.pin_d6 = Y8_GPIO_NUM;
  config.pin_d7 = Y9_GPIO_NUM;
  config.pin_xclk = XCLK_GPIO_NUM;
  config.pin_pclk = PCLK_GPIO_NUM;
  config.pin_vsync = VSYNC_GPIO_NUM;
  config.pin_href = HREF_GPIO_NUM;
  config.pin_sccb_sda = SIOD_GPIO_NUM;
  config.pin_sccb_scl = SIOC_GPIO_NUM;
  config.pin_pwdn = PWDN_GPIO_NUM;
  config.pin_reset = RESET_GPIO_NUM;
  config.xclk_freq_hz = 20000000;
  config.frame_size = FRAMESIZE_UXGA;
  config.pixel_format = PIXFORMAT_JPEG;  // for streaming
  config.grab_mode = CAMERA_GRAB_WHEN_EMPTY;
  config.fb_location = CAMERA_FB_IN_PSRAM;
  config.jpeg_quality = 12;
  config.fb_count = 1;

  if (psramFound()) {
    config.jpeg_quality = 10;
    config.fb_count = 2;
    config.grab_mode = CAMERA_GRAB_LATEST;   // always send the newest picture (less lag)
  } else {
    config.frame_size = FRAMESIZE_SVGA;
    config.fb_location = CAMERA_FB_IN_DRAM;
  }

  esp_err_t err = esp_camera_init(&config);
  if (err != ESP_OK) {
    Serial.printf("Camera init failed with error 0x%x\n", err);
    Serial.println("-> check board_config.h has CAMERA_MODEL_AI_THINKER selected");
    return;
  }

  sensor_t *s = esp_camera_sensor_get();
  if (s->id.PID == OV3660_PID) {
    s->set_vflip(s, 1);
    s->set_brightness(s, 1);
    s->set_saturation(s, -2);
  }

  // 640x480: big enough for face detection, small enough to stream smoothly to the laptop
  s->set_framesize(s, FRAMESIZE_VGA);

  if (FLIP_UPSIDE_DOWN) s->set_vflip(s, 1);
  if (MIRROR)           s->set_hmirror(s, 1);

#if defined(LED_GPIO_NUM)
  setupLedFlash();
#endif

  WiFi.mode(WIFI_AP);
  WiFi.softAP(ssid, password);
  WiFi.setSleep(false);

  startCameraServer();

  Serial.println("");
  Serial.printf("Camera WiFi is ON. On the laptop, connect to: %s  (password: %s)\n", ssid, password);
  Serial.print("Then open in browser: http://");
  Serial.println(WiFi.softAPIP());
  Serial.println("For the FeedMate Python script, use:");
  Serial.print("  python feedmate_camera.py --port COM3 --stream http://");
  Serial.print(WiFi.softAPIP());
  Serial.println(":81/stream");
}

void loop() {
  delay(10000);
}
