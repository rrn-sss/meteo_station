# Метеостанция — проект пользователя

Три связанных проекта в `C:\Users\tag78\Documents\PlatformIO\Projects\`:

- **`meteo_station`** — базовая станция: ESP32-S3 (`esp32-s3-wroom-1-N16R8`), FreeRTOS, LovyanGFX на ILI9488 480x320, BME280, nRF24, LittleFS, WiFiManager, OTA, MQTT/NarodMon/Open-Meteo.
- **`meteo_station_out_sensor`** — выносной датчик: ESP32-C6 XIAO, SHTC3/SHT31/BME280, GxEPD2, deep sleep.
- **`meteo_station_landing`** — статический `index.html` для tag78.ru (nginx).

Общий протокол пакета nRF24 — структура `OutSensorData_t` в `meteo_station/include/common.h`; менять её нужно синхронно в обоих проектах.

Сборка и любые правки кода — только через subagent `opencode-developer`, процедура в скилле `platformio-project-build`.