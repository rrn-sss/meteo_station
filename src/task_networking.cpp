#include "task_networking.h"
#include "cfg_validate.h"
#include "common.h"
#include "netprocessor.h"
#include "openmeteo.h"
#include "stack_monitor.h"
#include "tasks_common.h"
#include "webportal.h"
#include <WiFi.h>
#include <WiFiUdp.h>
#include <esp_log.h>
#include <time.h>

static NetProcessor net(xQueue); // объект NetProcessor, владеющий WebConfig, OpenMeteo и MqttSender

static const char *TAG = "NETWORKING";

static const uint16_t PORTAL_UDP_PORT = 4210;

// Широковещательное UDP-уведомление о состоянии LAN-портала (для Android-приложения)
static void send_portal_udp(const char *kind, const char *nonce)
{
  char msg[64];
  snprintf(msg, sizeof(msg), "tag78.meteo:%s:%s", kind, nonce);

  WiFiUDP udp;
  if (!udp.begin(0))
  {
    ESP_LOGW(TAG, "Portal UDP begin failed");
    return;
  }

  for (int i = 0; i < 3; ++i)
  {
    udp.beginPacket(IPAddress(255, 255, 255, 255), PORTAL_UDP_PORT);
    udp.write((const uint8_t *)msg, strlen(msg));
    udp.endPacket();
    vTaskDelay(pdMS_TO_TICKS(30));
  }
  udp.stop();
}

// Применить координаты и смещение GMT из конфигурации к OpenMeteo
static void apply_openmeteo_config(OpenMeteo *openMeteo, const PrjCfgData &cfg)
{
  // Координаты уходят в URL Open-Meteo строкой, поэтому передаём только
  // нормализованные числа (защита от мусора и лишних параметров в запросе)
  double cfg_lat = 0.0;
  double cfg_lon = 0.0;
  if (CfgValidate::parseDouble(cfg.latitude, -90.0, 90.0, cfg_lat) &&
      CfgValidate::parseDouble(cfg.longitude, -180.0, 180.0, cfg_lon))
  {
    openMeteo->set_config(String(cfg_lat, 6), String(cfg_lon, 6));
  }
  else
  {
    ESP_LOGW(TAG, "Invalid coordinates in config (lat='%s', lon='%s'), Open-Meteo keeps default location",
             cfg.latitude, cfg.longitude);
  }

  long gmtOffsetSec = 3 * 60 * 60;
  long parsedGmtOffset = 0;
  if (CfgValidate::parseLong(cfg.gmt_offset_sec, -43200, 50400, parsedGmtOffset))
  {
    gmtOffsetSec = parsedGmtOffset;
  }
  else if (cfg.gmt_offset_sec[0] != '\0')
  {
    ESP_LOGW(TAG, "Invalid gmt_offset_sec '%s', using default %ld", cfg.gmt_offset_sec, gmtOffsetSec);
  }
  openMeteo->set_gmt_offset_sec(gmtOffsetSec);
}

// Interval for sending data to NarodMon (milliseconds)
#define NARODMON_INTERVAL_MS (5 * 60 * 1000)
// Если успешной отправки не было дольше этого времени, индикатор считается устаревшим
#define NARODMON_STALE_MS (2 * NARODMON_INTERVAL_MS)
// Last received OUT sensor data and timestamp (millis)
static OutSensorData_t g_lastOutData{};
static uint32_t g_lastOutDataMillis = 0;
static TickType_t g_lastNarodmonTick = 0;
// Время последней успешной отправки в NarodMon (0 — успехов ещё не было)
static TickType_t g_lastNarodmonSuccessTick = 0;

void task_networking_exec(void *pvParameters)
{
  WebConfig *webConfig = &net.webConfig;
  OpenMeteo *openMeteo = &net.openMeteo;

  if (webConfig == nullptr || openMeteo == nullptr)
  {
    ESP_LOGE("NETWORKING", "WebConfig or OpenMeteo is NULL, deleting task...");
    vTaskDelay(3000 / portTICK_PERIOD_MS);
    vTaskDelete(NULL);
  }

  // обработка веб-портала конфигурации WiFi и других параметров
  while (WiFi.status() != WL_CONNECTED)
  {
    webConfig->process_autoconnect_or_config(false); // false = обычный режим, true = принудительный портал
  }

  ESP_LOGI(TAG, "WiFi connected");
  ESP_LOGI(TAG, "WiFi MAC        : %s", WiFi.macAddress().c_str());

  PrjCfgData cfg;
  webConfig->get_config(cfg);

  // Индикатор связи считается зелёным с момента старта: красный появляется
  // только после первой подтверждённой неудачи передачи (NarodMon или MQTT).
  xEventGroupSetBits(xEventGroup, BIT_NARODMON_UP | BIT_MQTT_STATE_UP);
  ESP_LOGI("NETWORKING", "Build marker: INDICATOR_V2 keepalive60 (assume OK until first failure)");

  // реализовать вычитывание конфигурации и установку координат в OpenMeteo
  if (1) // для освобождения стека
  {
    apply_openmeteo_config(openMeteo, cfg);

    // Настроить NTP из сохранённой конфигурации (реализовано в NetProcessor)
    if (!net.configureNTPFromConfig())
    {
      ESP_LOGW("NETWORKING", "NTP configuration/sync failed");
    }

    // При старте послать запрос на обратное геокодирование для получения наименования ближайшего города
    // (WiFi уже подключён к этому моменту) и передать результат в очередь задачи TFT
    net.NearestCityProcessing();
  }

  TickType_t xLastWakeTime = xTaskGetTickCount();
  // Для логирования минимального остатка стека (high-water mark)
  TickType_t xLastStackLog = xTaskGetTickCount();
  StackMonitor_t stackMon;
  stack_monitor_init(&stackMon, "NETWORKING");
  // Установить время последнего запроса метео в прошлом, чтобы первый вызов произошёл немедленно
  TickType_t xLastMeteoTime = xTaskGetTickCount() - pdMS_TO_TICKS(METEO_POLL_INTERVAL_MS);

  // Предыдущее локальное время для детекции смены даты (если время меняется — отправить запрос)
  struct tm prev_timeinfo;
  if (!getLocalTime(&prev_timeinfo))
  {
    // Если получить локальное время не удалось — обнулить структуру, сравнения будут работать позже
    memset(&prev_timeinfo, 0, sizeof(prev_timeinfo));
  }

  while (1)
  {
    // Sample stack high-water mark and handle logging via helper
    stack_monitor_sample(&stackMon, PROTASK_NETWORKING_STACK_SIZE);

    // Проверка подключения к WiFi и установка битов состояния
    if (WiFi.status() != WL_CONNECTED)
    {
      // Осознанное решение: пока WiFi недоступен, очередь networking не
      // вычитывается — производители (HOME_SENSOR, NRF24) ждут xQueueSend
      // 100 мс и отбрасывают данные. Накопления/буферизации на время
      // недоступности сети нет: показания за этот период теряются.
      // Без WiFi успешной отправки в NarodMon быть не может
      xEventGroupClearBits(xEventGroup, BIT_WIFI_STATE_UP | BIT_NARODMON_UP);
      g_lastNarodmonSuccessTick = 0;
      ESP_LOGW("NET", "WiFi is not connected. Attempting reconnect ...");

      // Попробовать восстановить соединение (non-blocking)
      WiFi.reconnect();

      vTaskDelay(5000 / portTICK_PERIOD_MS);
      continue; // повторить попытку на следующей итерации
    }
    else
      xEventGroupSetBits(xEventGroup, BIT_WIFI_STATE_UP);

    // MQTT: ensure connection and process any queued sensor data forwarded to networking
    if (WiFi.status() == WL_CONNECTED)
    {
      net.mqttSender.loop(cfg);

      // Обработка команд LAN-веб-портала, полученных по MQTT
      bool portal_started = false;
      MqttSender::PortalCommand pcmd;
      while (net.mqttSender.takePortalCommand(pcmd))
      {
        if (pcmd.type == MqttSender::PortalCommand::DISCOVER)
        {
          char ack[32];
          snprintf(ack, sizeof(ack), "discover:%s", pcmd.nonce);
          net.mqttSender.publishPortalAck(cfg, ack);
          send_portal_udp("discover", pcmd.nonce);
        }
        else if (pcmd.type == MqttSender::PortalCommand::OPEN)
        {
          if (webConfig->startWebPortal())
          {
            send_portal_udp("ready", pcmd.nonce);
            portal_started = true;
          }
          else
          {
            ESP_LOGW(TAG, "Web portal open failed");
          }
          break;
        }
      }

      if (portal_started)
      {
        ESP_LOGI(TAG, "Web portal active: networking paused");
        xEventGroupClearBits(xEventGroup, BIT_MQTT_STATE_UP);
        net.mqttSender.disconnect();
        bool portalActive = true;
        while (portalActive)
        {
          portalActive = webConfig->serviceWebPortal();
          if (portalActive)
            vTaskDelay(pdMS_TO_TICKS(10));
        }
        webConfig->stopWebPortal();
        if (webConfig->get_config(cfg))
        {
          apply_openmeteo_config(openMeteo, cfg);
          if (WiFi.status() == WL_CONNECTED)
          {
            if (!net.configureNTPFromConfig())
              ESP_LOGW(TAG, "NTP configuration/sync failed");
          }
        }
        net.mqttSender.disconnect();
        xLastWakeTime = xTaskGetTickCount();
        ESP_LOGI(TAG, "Web portal stopped: networking resumed");
        continue;
      }

      // Try to receive messages destined for networking (home sensor / nRF)
      QueDataItem_t qitem;
      if (xQueueReceive(xQueue[PROTASK_NETWORKING], &qitem, pdMS_TO_TICKS(50)) == pdPASS)
      {
        // If this is OUT sensor data - cache the last value + timestamp
        if (qitem.type == QUE_DATATYPE_OUT_SENSOR_DATA)
        {
          OutSensorData_t *p = static_cast<OutSensorData_t *>(qitem.data);
          if (p)
          {
            g_lastOutData = *p;
            g_lastOutDataMillis = millis();
            ESP_LOGI("NETWORKING", "Cached OUT for NarodMon: T=%.2f H=%.2f P=%u BAT=%u",
                     g_lastOutData.temperature, g_lastOutData.humidity, g_lastOutData.pressure, g_lastOutData.bat_charge);
          }
        }

        // Forward to MQTT processing as before (it will free qitem.data)
        net.mqttSender.processing(cfg, qitem);
      }
    }

    // Вызов обработки метео-данных каждые METEO_POLL_INTERVAL_MS или при смене даты
    bool dateChanged = false;
    struct tm timeinfo;
    if (getLocalTime(&timeinfo))
    {
      if (timeinfo.tm_mday != prev_timeinfo.tm_mday ||
          timeinfo.tm_mon != prev_timeinfo.tm_mon ||
          timeinfo.tm_year != prev_timeinfo.tm_year)
      {
        dateChanged = true;
        prev_timeinfo = timeinfo; // обновить предыдущее время
        ESP_LOGI("NETWORKING", "Date change detected — forcing meteo request");
      }
    }

    if ((xTaskGetTickCount() - xLastMeteoTime) >= pdMS_TO_TICKS(METEO_POLL_INTERVAL_MS) || dateChanged)
    {
      bool meteoOk = false;
      if (WiFi.status() == WL_CONNECTED)
      {
        bool GeoMagOk = openMeteo->process_geomagnetic_data(); // должен быть вызван до обработки метео-данных
        meteoOk = openMeteo->process_meteo_data();
        if (meteoOk)
          xEventGroupSetBits(xEventGroup, BIT_OPEN_METEO_UP);
        else
          xEventGroupClearBits(xEventGroup, BIT_OPEN_METEO_UP);
      }

      if (meteoOk)
        xLastMeteoTime = xTaskGetTickCount();
      else
        // после неудачи повторить запрос через METEO_RETRY_INTERVAL_MS, а не через полный интервал
        xLastMeteoTime = xTaskGetTickCount() - pdMS_TO_TICKS(METEO_POLL_INTERVAL_MS - METEO_RETRY_INTERVAL_MS);
    }

    // Periodic NarodMon sender (every NARODMON_INTERVAL_MS)
    if (g_lastNarodmonTick == 0)
      g_lastNarodmonTick = xTaskGetTickCount();

    if ((xTaskGetTickCount() - g_lastNarodmonTick) >= pdMS_TO_TICKS(NARODMON_INTERVAL_MS))
    {
      // advance the tick regardless of whether we will send (reset interval)
      g_lastNarodmonTick = xTaskGetTickCount();

      // If we have received data within the last interval, send it
      if (g_lastOutDataMillis != 0)
      {
        uint32_t now_ms = millis();
        uint32_t delta_ms = 0;
        if (now_ms >= g_lastOutDataMillis)
          delta_ms = now_ms - g_lastOutDataMillis;
        else
          delta_ms = (UINT32_MAX - g_lastOutDataMillis) + now_ms + 1; // wrap safety

        if (delta_ms <= NARODMON_INTERVAL_MS)
        {
          // Build NarodMon GET request
          // Use NetProcessor helper to send NarodMon GET
          if (!net.sendNarodMon(g_lastOutData))
          {
            ESP_LOGW("NETWORKING", "NetProcessor::sendNarodMon failed");
            xEventGroupClearBits(xEventGroup, BIT_NARODMON_UP);
            g_lastNarodmonSuccessTick = 0;
          }
          else
          {
            g_lastNarodmonSuccessTick = xTaskGetTickCount();
            xEventGroupSetBits(xEventGroup, BIT_NARODMON_UP);
          }
        }
        else
        {
          ESP_LOGI("NETWORKING", "No recent OUT data (%.0fs ago), skipping NarodMon send",
                   (double)delta_ms / 1000.0);
        }
      }
      else
      {
        ESP_LOGI("NETWORKING", "No OUT data cached, skipping NarodMon send");
      }
    }

    vTaskDelayUntil(&xLastWakeTime, 10 / portTICK_PERIOD_MS); // раз в 10 мс
  }
}
