#include "mqttsender.h"
#include "cfg_validate.h"
#include "openmeteo.h"
#include "tasks_common.h"
#include <esp_log.h>
#include <esp_system.h>
#include <freertos/FreeRTOS.h>

static const char *TAG = "MQTTSENDER";

// Интервал повторного подключения к MQTT при неудаче (мс)
static const uint32_t MQTT_RECONNECT_INTERVAL_MS = 30000;

namespace
{
// Формирует топик "<user>/<prefix>/<suffix>". Возвращает false, если строка
// не поместилась в буфер: публикация в обрезанный топик хуже, чем её пропуск.
bool format_mqtt_topic(char *buf, size_t buf_size, const PrjCfgData &cfg, const char *suffix)
{
  const int written = snprintf(buf, buf_size, "%s/%s/%s", cfg.mqtt_user, cfg.mqtt_prefix, suffix);
  return written > 0 && static_cast<size_t>(written) < buf_size;
}

// Кольцевая очередь команд LAN-портала (заполняется из MQTT callback)
struct PortalCmdSlot
{
  uint8_t type;
  char nonce[17];
};
PortalCmdSlot portalCmdSlots[4];
volatile uint8_t portalCmdHead = 0;
volatile uint8_t portalCmdTail = 0;
portMUX_TYPE portalCmdMux = portMUX_INITIALIZER_UNLOCKED;

char g_portal_cmd_topic[128] = {0};

bool parse_portal_cmd(const uint8_t *payload, unsigned int len, uint8_t &type, char nonce[17])
{
  if (!payload)
    return false;

  unsigned int prefixLen = 0;
  uint8_t cmdType = 0;
  if (len == 25 && memcmp(payload, "discover:", 9) == 0)
  {
    prefixLen = 9;
    cmdType = 1;
  }
  else if (len == 21 && memcmp(payload, "open:", 5) == 0)
  {
    prefixLen = 5;
    cmdType = 2;
  }
  else
  {
    return false;
  }

  for (unsigned int i = 0; i < 16; ++i)
  {
    const uint8_t c = payload[prefixLen + i];
    if (!((c >= '0' && c <= '9') || (c >= 'a' && c <= 'f')))
      return false;
    nonce[i] = static_cast<char>(c);
  }
  nonce[16] = '\0';
  type = cmdType;
  return true;
}
} // namespace

// Static callback for incoming MQTT messages
static void mqtt_callback(char *topic, byte *payload, unsigned int length)
{
  if (g_portal_cmd_topic[0] == '\0' || topic == nullptr)
    return;
  if (strcmp(topic, g_portal_cmd_topic) != 0)
    return;

  uint8_t type = 0;
  char nonce[17] = {0};
  if (!parse_portal_cmd(payload, length, type, nonce))
    return;

  portENTER_CRITICAL(&portalCmdMux);
  const uint8_t next = (portalCmdHead + 1) % 4;
  if (next != portalCmdTail)
  {
    portalCmdSlots[portalCmdHead].type = type;
    memcpy(portalCmdSlots[portalCmdHead].nonce, nonce, sizeof(nonce));
    portalCmdHead = next;
  }
  portEXIT_CRITICAL(&portalCmdMux);
}

MqttSender::MqttSender(QueueHandle_t (&queue_array_ref)[_PROTASK_NUM_])
    : xQueues(queue_array_ref), wifiClient(), mqttClient(wifiClient), lastConnectAttemptMs(0)
{
  ESP_LOGI(TAG, "MqttSender constructed");
}

MqttSender::~MqttSender()
{
  ESP_LOGI(TAG, "MqttSender destructed");
}

void MqttSender::begin()
{
  // No-op for now; client will be configured on connect
}

bool MqttSender::connect(const PrjCfgData &cfg)
{
  if (strlen(cfg.mqtt_server) == 0)
    return false;

  long port = 0;
  if (!CfgValidate::parseLong(cfg.mqtt_port, 1, 65535, port))
  {
    ESP_LOGE(TAG, "Invalid MQTT port '%s' (expected 1..65535), connect aborted", cfg.mqtt_port);
    return false;
  }

  mqttClient.setServer(cfg.mqtt_server, static_cast<uint16_t>(port));
  // Брокер рвёт сессию после 1.5×keepalive; 15 с по умолчанию мало, потому что та же
  // задача networking блокируется в последовательных HTTPS-запросах до ~20 с
  // (Open-Meteo + geomag + NarodMon). Ставим 60 с.
  mqttClient.setKeepAlive(60);
  mqttClient.setCallback(mqtt_callback);

  const bool cmdTopicOk = format_mqtt_topic(g_portal_cmd_topic, sizeof(g_portal_cmd_topic), cfg, "portal/cmd");
  if (!cmdTopicOk)
  {
    g_portal_cmd_topic[0] = '\0';
    ESP_LOGE(TAG, "MQTT portal command topic too long, portal commands disabled");
  }

  String clientId = String("meteo_pub_") + String((uint32_t)esp_random(), HEX);
  if (mqttClient.connect(clientId.c_str(), cfg.mqtt_user, cfg.mqtt_pass))
  {
    ESP_LOGI(TAG, "Connected to MQTT broker %s", cfg.mqtt_server);
    portENTER_CRITICAL(&portalCmdMux);
    portalCmdHead = 0;
    portalCmdTail = 0;
    portEXIT_CRITICAL(&portalCmdMux);
    if (cmdTopicOk && !mqttClient.subscribe(g_portal_cmd_topic))
      ESP_LOGW(TAG, "Failed to subscribe to portal command topic");
    return true;
  }
  else
  {
    ESP_LOGW(TAG, "MQTT connect failed: rc=%d (srv: %s, user: %s, pass: ***)",
             mqttClient.state(), cfg.mqtt_server, cfg.mqtt_user);
    return false;
  }
}

void MqttSender::loop(const PrjCfgData &cfg)
{
  // If not connected, try to connect (non-blocking with interval)
  if (!mqttClient.connected())
  {
    // Обрыв/отсутствие соединения — индикатор передачи красный
    xEventGroupClearBits(xEventGroup, BIT_MQTT_STATE_UP);
    uint32_t nowMs = millis();
    // Handle millis() overflow
    uint32_t elapsed = (nowMs >= lastConnectAttemptMs) ? (nowMs - lastConnectAttemptMs) : (UINT32_MAX - lastConnectAttemptMs + nowMs + 1);

    if (lastConnectAttemptMs == 0 || elapsed >= MQTT_RECONNECT_INTERVAL_MS)
    {
      lastConnectAttemptMs = nowMs;
      if (connect(cfg))
        xEventGroupSetBits(xEventGroup, BIT_MQTT_STATE_UP);
      else
        xEventGroupClearBits(xEventGroup, BIT_MQTT_STATE_UP);
    }
  }
  else
  {
    mqttClient.loop();
  }
}

bool MqttSender::connected()
{
  return mqttClient.connected();
}

bool MqttSender::takePortalCommand(PortalCommand &out)
{
  bool hasCmd = false;
  bool validType = false;
  PortalCmdSlot slot{};
  portENTER_CRITICAL(&portalCmdMux);
  if (portalCmdHead != portalCmdTail)
  {
    slot = portalCmdSlots[portalCmdTail];
    portalCmdTail = (portalCmdTail + 1) % 4;
    hasCmd = true;
  }
  portEXIT_CRITICAL(&portalCmdMux);

  if (!hasCmd)
    return false;

  validType = (slot.type == PortalCommand::DISCOVER || slot.type == PortalCommand::OPEN);
  out.type = validType ? static_cast<PortalCommand::Type>(slot.type) : PortalCommand::NONE;
  memcpy(out.nonce, slot.nonce, sizeof(out.nonce));
  out.nonce[sizeof(out.nonce) - 1] = '\0';
  return true;
}

bool MqttSender::publishPortalAck(const PrjCfgData &cfg, const char *payload)
{
  if (!mqttClient.connected())
    return false;

  char topic[sizeof(cfg.mqtt_user) + sizeof(cfg.mqtt_prefix) + sizeof("/portal/ack")];
  if (!format_mqtt_topic(topic, sizeof(topic), cfg, "portal/ack"))
  {
    ESP_LOGE(TAG, "MQTT portal ack topic too long, ack skipped");
    return false;
  }

  if (mqttClient.publish(topic, payload, false))
  {
    ESP_LOGI(TAG, "Published portal ack");
    return true;
  }

  ESP_LOGW(TAG, "Failed to publish portal ack");
  return false;
}

void MqttSender::disconnect()
{
  if (mqttClient.connected())
    mqttClient.disconnect();
  lastConnectAttemptMs = 0;
}

bool MqttSender::publish(const char *topic, const String &payload)
{
  if (!mqttClient.connected())
  {
    xEventGroupClearBits(xEventGroup, BIT_MQTT_STATE_UP);
    return false;
  }

  // retained=true: брокер хранит последнее значение топика, чтобы новый
  // подписчик сразу получал актуальные показания после реконнекта.
  if (mqttClient.publish(topic, payload.c_str(), true))
  {
    xEventGroupSetBits(xEventGroup, BIT_MQTT_STATE_UP);
    return true;
  }

  // Публикация не удалась — это подтверждённая неудача передачи
  xEventGroupClearBits(xEventGroup, BIT_MQTT_STATE_UP);
  return false;
}

void MqttSender::processing(const PrjCfgData &cfg, QueDataItem_t &qitem)
{
  // Payload ownership is transferred to this method: it must be freed even if
  // MQTT is disconnected, otherwise queued sensor data leaks.
  //
  // Осознанное решение: при разрыве MQTT-соединения показания за период
  // недоступности НЕ буферизуются и не ретраятся — payload освобождается
  // сразу. Приоритет отдаётся свежим данным (следующее сообщение придёт через
  // секунды/минуты), восстановление устаревших не предусмотрено.
  const bool mqttConnected = mqttClient.connected();

  switch (qitem.type)
  {
  case QUE_DATATYPE_IN_SENSOR_DATA:
  {
    HomeSensorData_t *p = static_cast<HomeSensorData_t *>(qitem.data);
    if (p)
    {
      if (mqttConnected)
      {
        // Буфер рассчитан на максимальные значения полей конфигурации:
        // "<user>/<prefix>/in" вместе с завершающим нулём.
        char topic[sizeof(cfg.mqtt_user) + sizeof(cfg.mqtt_prefix) + sizeof("/in")];
        char payload[128];
        snprintf(payload, sizeof(payload), "{\"t\":%.1f,\"p\":%.0f,\"h\":%u}",
                 p->temperature_in, p->pressure_in, p->humidity_in);
        if (!format_mqtt_topic(topic, sizeof(topic), cfg, "in"))
          ESP_LOGE(TAG, "MQTT IN topic too long (user='%s', prefix='%s'), publish skipped",
                   cfg.mqtt_user, cfg.mqtt_prefix);
        else if (!publish(topic, payload))
          ESP_LOGW(TAG, "Failed publish to %s", topic);
        else
          ESP_LOGI(TAG, "Published IN -> %s", topic);
      }
      delete p;
    }
    break;
  }

  case QUE_DATATYPE_OUT_SENSOR_DATA:
  {
    OutSensorData_t *p = static_cast<OutSensorData_t *>(qitem.data);
    if (p)
    {
      if (mqttConnected)
      {
        // Буфер рассчитан на максимальные значения полей конфигурации:
        // "<user>/<prefix>/out" вместе с завершающим нулём.
        char topic[sizeof(cfg.mqtt_user) + sizeof(cfg.mqtt_prefix) + sizeof("/out")];
        char payload[128];
        snprintf(payload, sizeof(payload), "{\"t\":%.1f,\"p\":%u,\"h\":%.0f,\"bat\":%u}",
                 p->temperature, p->pressure, p->humidity, p->bat_charge);
        if (!format_mqtt_topic(topic, sizeof(topic), cfg, "out"))
          ESP_LOGE(TAG, "MQTT OUT topic too long (user='%s', prefix='%s'), publish skipped",
                   cfg.mqtt_user, cfg.mqtt_prefix);
        else if (!publish(topic, payload))
          ESP_LOGW(TAG, "Failed publish to %s", topic);
        else
          ESP_LOGI(TAG, "Published OUT -> %s", topic);
      }
      delete p;
    }
    break;
  }

  // Other queue payload types are not published here, but their memory is
  // still owned by the queue consumer and must be released.
  case QUE_DATATYPE_CITYNAME:
    delete static_cast<String *>(qitem.data);
    break;

  case QUE_DATATYPE_METEO:
    delete static_cast<OpenMeteoData *>(qitem.data);
    break;

  case QUE_DATATYPE_GEOMAGNETIC:
    delete static_cast<GeoMagneticKpMax *>(qitem.data);
    break;

  case QUE_DATATYPE_CFG:
    delete static_cast<PrjCfgData *>(qitem.data);
    break;

  default:
    ESP_LOGW(TAG, "Unknown QueDataType_t %d in MQTT processing", static_cast<int>(qitem.type));
    // Unknown payload type: no safe typed delete is possible here.
    break;
  }

  qitem.data = nullptr;
}
