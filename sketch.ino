// ESP32 -> MQTT sensor publisher that survives WiFi / broker outages (Wokwi version).
//
//  * Readings are always taken on schedule, connected or not.
//  * If MQTT is down they go into a RAM ring buffer (oldest dropped when full).
//  * When the link returns, the buffer is drained oldest-first, then live data continues.
//  * Reconnects are non-blocking with exponential backoff (1s -> 30s).
//  * Every reading carries a sequence number so the receiver can prove nothing was lost.
//  * A push button on GPIO 4 toggles a SIMULATED broker outage for testing.

#include <Arduino.h>
#include <WiFi.h>
#include <PubSubClient.h>
#include <time.h>
#include "config.h"

#define OUTAGE_PIN 4

WiFiClient   net;
PubSubClient mqtt(net);

struct Reading {
  uint32_t seq;
  uint32_t uptime_ms;
  time_t   ts;      // unix time at the moment of measurement (0 if NTP not synced yet)
  float    temp_c;
};

Reading  buf[BUF_CAP];
size_t   head = 0, count = 0;      // ring buffer: oldest item at buf[head]
uint32_t seqCounter = 0, droppedTotal = 0;

unsigned long lastSample = 0;
unsigned long nextMqttAttempt = 0, mqttBackoff = 1000;
unsigned long lastWifiAttempt = 0;

bool forceOffline = false;         // set by the test button

// ---------- buffer ----------
void bufPush(const Reading &r) {
  if (count == BUF_CAP) {                 // full: drop the oldest, keep the newest
    head = (head + 1) % BUF_CAP;
    count--;
    droppedTotal++;
  }
  buf[(head + count) % BUF_CAP] = r;
  count++;
}

// ---------- publish ----------
bool publishReading(const Reading &r, bool wasBuffered) {
  char payload[160];
  snprintf(payload, sizeof(payload),
           "{\"device\":\"%s\",\"seq\":%lu,\"ts\":%lld,\"uptime_ms\":%lu,\"temp_c\":%.2f,\"buffered\":%s}",
           DEVICE_ID, (unsigned long)r.seq, (long long)r.ts,
           (unsigned long)r.uptime_ms, r.temp_c, wasBuffered ? "true" : "false");
  return mqtt.publish(TOPIC_DATA, payload);
}

void flushBuffer() {
  int sent = 0;
  while (count > 0 && mqtt.connected() && sent < FLUSH_PER_LOOP) {
    if (!publishReading(buf[head], true)) break;   // failed: keep it, retry next pass
    head = (head + 1) % BUF_CAP;
    count--;
    sent++;
  }
  if (sent) Serial.printf("[flush] sent %d buffered, %u left\n", sent, (unsigned)count);
}

// ---------- connectivity ----------
void maintainWifi() {
  if (WiFi.status() == WL_CONNECTED) return;
  if (lastWifiAttempt != 0 && millis() - lastWifiAttempt < 10000) return;
  lastWifiAttempt = millis();
  Serial.println("[wifi] (re)connecting...");
  WiFi.disconnect();
  WiFi.begin(WIFI_SSID, WIFI_PASS, 6);   // channel 6 = faster connect in Wokwi; harmless elsewhere
}

void maintainMqtt() {
  if (forceOffline) return;                          // simulated outage
  if (WiFi.status() != WL_CONNECTED || mqtt.connected()) return;
  if (millis() < nextMqttAttempt) return;

  String clientId = String(DEVICE_ID) + "-" + String((uint32_t)ESP.getEfuseMac(), HEX);
  // Last Will: broker publishes "offline" (retained) if we vanish without saying goodbye.
  if (mqtt.connect(clientId.c_str(), nullptr, nullptr, TOPIC_STATUS, 1, true, "offline")) {
    mqtt.publish(TOPIC_STATUS, "online", true);
    mqttBackoff = 1000;
    Serial.println("[mqtt] connected");
  } else {
    nextMqttAttempt = millis() + mqttBackoff;
    Serial.printf("[mqtt] failed rc=%d, retry in %lus\n", mqtt.state(), mqttBackoff / 1000);
    mqttBackoff = min(mqttBackoff * 2, 30000UL);
  }
}

// ---------- test button ----------
void checkOutageButton() {
  static bool lastBtn = HIGH;
  static unsigned long lastChange = 0;
  bool btn = digitalRead(OUTAGE_PIN);
  if (btn != lastBtn && millis() - lastChange > 50) {      // simple debounce
    lastChange = millis();
    lastBtn = btn;
    if (btn == LOW) {                                       // pressed
      forceOffline = !forceOffline;
      Serial.println(forceOffline ? "[test] SIMULATED OUTAGE ON" : "[test] outage OFF");
      if (forceOffline) mqtt.disconnect();
    }
  }
}

// ---------- sensor ----------
float readSensor() {
  // Simulated temperature so it works in Wokwi. On real hardware swap in a DHT22/BME280/etc.
  return 22.0f + random(-50, 50) / 10.0f;
}

// ---------- Arduino ----------
void setup() {
  Serial.begin(115200);
  pinMode(OUTAGE_PIN, INPUT_PULLUP);
  WiFi.mode(WIFI_STA);
  WiFi.persistent(false);
  WiFi.setAutoReconnect(true);
  mqtt.setServer(MQTT_HOST, MQTT_PORT);
  mqtt.setKeepAlive(15);          // notice a dead broker within ~15-25 s
  mqtt.setSocketTimeout(5);
  configTime(0, 0, "pool.ntp.org", "time.google.com");
  maintainWifi();
}

void loop() {
  checkOutageButton();
  maintainWifi();
  maintainMqtt();
  mqtt.loop();

  if (millis() - lastSample >= SAMPLE_MS) {
    lastSample += SAMPLE_MS;
    time_t now = time(nullptr);
    Reading r{ ++seqCounter, (uint32_t)millis(), now > 1700000000 ? now : 0, readSensor() };

    // Keep order strict: if anything is waiting, new data queues behind it.
    if (mqtt.connected() && count == 0 && publishReading(r, false)) {
      Serial.printf("[live] seq=%lu temp=%.2f\n", (unsigned long)r.seq, r.temp_c);
    } else {
      bufPush(r);
      Serial.printf("[buffer] seq=%lu temp=%.2f (queued=%u dropped=%lu)\n",
                    (unsigned long)r.seq, r.temp_c, (unsigned)count, (unsigned long)droppedTotal);
    }
  }

  if (mqtt.connected()) flushBuffer();
}
