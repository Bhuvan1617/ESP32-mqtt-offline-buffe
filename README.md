# ESP32 MQTT Publisher with Reconnect and Offline Buffering

An ESP32 (simulated in Wokwi) takes a reading every 5 seconds and publishes it as JSON over
WiFi to a public MQTT broker (`broker.hivemq.com`). If the broker connection drops, readings
are **buffered in memory** and sent **in order** once it returns. Every reading has a sequence
number, so a receiver can check that nothing was lost.

**Live simulation:** <PASTE YOUR PUBLIC WOKWI PROJECT LINK HERE>

## Requirements covered

| Requirement | Where in the code |
|---|---|
| Data published over WiFi / MQTT | `publishReading()` in `sketch.ino` |
| Reconnect logic that works | `maintainWifi()` and `maintainMqtt()`: non-blocking, exponential backoff 1 s up to 30 s |
| Readings buffered while offline | `bufPush()` ring buffer (200 readings) and `flushBuffer()` |
| Evidence data arrives | `evidence/` folder, plus `tools/subscriber.py` |

## How it works

```
every 5 s: take reading
   connected and nothing queued?  --yes-->  publish live
          | no
          v
   ring buffer (200)  --(connection back)-->  flushBuffer(): oldest first, 10 per loop
```

Payload on `iot-demo/bhuvan-ece-esp32-4827/readings`:

```json
{"device":"bhuvan-ece-esp32-4827","seq":42,"ts":1765000000,"uptime_ms":210000,"temp_c":23.4,"buffered":false}
```

## Design decisions

- **Non-blocking reconnect.** No `delay()` in the reconnect code, so sampling continues during an outage.
- **Ordering.** While anything is queued, new readings join the queue behind it, so `seq` always arrives in order.
- **Full buffer.** The oldest reading is dropped and counted (`dropped=` in the serial log).
- **Timestamps** are taken when the reading is measured (NTP), not when it is sent, so backfilled data keeps its true time.
- **Last Will** on `iot-demo/bhuvan-ece-esp32-4827/status`: the broker publishes `offline` if the device vanishes, and the device publishes `online` (retained) when it connects.
- **Simulated sensor.** Temperature is a random value around 22 C so it runs in Wokwi. On real hardware, replace `readSensor()` with a DHT22/BME280 read.
- **Limitations.** The buffer is in RAM, so a reboot during an outage loses it. The MQTT library sends at QoS 0, so a packet lost in flight is not retried (a gap in `seq` would reveal it). A next step would be persisting the buffer to flash (LittleFS).

## How to run it

1. Open the Wokwi project (link above), or create a new ESP32 (Arduino) project in Wokwi and copy in `sketch.ino`, `config.h`, `diagram.json` and `libraries.txt`.
2. Press Play. The serial monitor shows `[wifi]`, `[mqtt] connected`, then `[live] seq=N ...` every 5 s.
3. See the data arrive, either way:
   - Open <https://www.hivemq.com/demos/websocket-client/>, click **Connect**, then subscribe to `iot-demo/bhuvan-ece-esp32-4827/#`.
   - Or on your computer: `pip install -r requirements.txt` then `python tools/subscriber.py`. This also writes `evidence/received.csv` and prints `GAP` if a sequence number is missing.

## Testing the offline behaviour

The red push button (GPIO 4) toggles a **simulated broker outage**: the device disconnects from MQTT and will not reconnect until the button is pressed again. WiFi itself stays up, so this tests the MQTT reconnect, buffering and flush path.

1. With data arriving live, press the button. Serial shows `[test] SIMULATED OUTAGE ON`, then `[buffer] seq=... queued=N` for each reading.
2. Wait about 60 seconds, then press the button again.
3. Serial shows `[mqtt] connected`, then `[flush] sent 10 buffered, N left` until the queue is empty. The subscriber receives a burst of messages with `"buffered":true`, then live ones, and the `seq` numbers are continuous.

Results and screenshots are in `evidence/`.

