#pragma once

#define WIFI_SSID      "Wokwi-GUEST"
#define WIFI_PASS      ""

#define MQTT_HOST      "broker.hivemq.com"
#define MQTT_PORT      1883

// Unique names for the shared public broker.
#define DEVICE_ID      "bhuvan-ece-esp32-4827"
#define TOPIC_DATA     "iot-demo/bhuvan-ece-esp32-4827/readings"
#define TOPIC_STATUS   "iot-demo/bhuvan-ece-esp32-4827/status"

#define SAMPLE_MS      5000UL
#define BUF_CAP        200
#define FLUSH_PER_LOOP 10
