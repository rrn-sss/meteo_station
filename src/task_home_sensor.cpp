#include "task_home_sensor.h"
#include "stack_monitor.h"
#include "tasks_common.h"
#include <Adafruit_BME280.h>
#include <Adafruit_SHT31.h>
#include <cmath>
#include <esp_log.h>

Adafruit_BME280 bme;   // основной датчик BME280 (температура, давление, влажность, I2C)
Adafruit_SHT31 sht31;  // резервный датчик SHT3x (температура, влажность, I2C)

namespace
{
const char *TAG = "HOME_SENSOR";

// Активный датчик домашней метеостанции. Приоритет — BME280.
enum class SensorType : uint8_t
{
  None,
  BME280,
  SHT3x
};

const char *sensor_name(SensorType type)
{
  switch (type)
  {
  case SensorType::BME280:
    return "BME280";
  case SensorType::SHT3x:
    return "SHT3x";
  default:
    return "none";
  }
}

// Правдоподобные диапазоны измерений: всё, что вне них (а также NaN/Inf
// при ошибке I2C), считается сбоем чтения и не попадает в усреднение.
constexpr float kTempMinC = -90.0f;
constexpr float kTempMaxC = 90.0f;
constexpr float kPressMinHpa = 300.0f;
constexpr float kPressMaxHpa = 1100.0f;
constexpr float kHumMinPct = -1.0f; // допускаем небольшой выход за 0..100
constexpr float kHumMaxPct = 101.0f;

// Сколько сбоев подряд терпим до переинициализации датчика
constexpr unsigned kBadSampleLimit = 5;

bool is_valid_th(float t, float h)
{
  return std::isfinite(t) && std::isfinite(h) &&
         t >= kTempMinC && t <= kTempMaxC &&
         h >= kHumMinPct && h <= kHumMaxPct;
}

bool is_valid_sample(float t, float p, float h)
{
  return is_valid_th(t, h) &&
         std::isfinite(p) &&
         p >= kPressMinHpa && p <= kPressMaxHpa;
}

// Инициализация датчика в порядке приоритета: BME280 (0x76, 0x77),
// затем при его отсутствии — SHT3x (0x44, 0x45).
SensorType init_sensor()
{
  if (bme.begin(0x76) || bme.begin(0x77))
  {
    ESP_LOGI(TAG, "BME280 initialized");
    return SensorType::BME280;
  }
  if (sht31.begin(0x44))
  {
    ESP_LOGI(TAG, "SHT3x initialized at 0x44");
    return SensorType::SHT3x;
  }
  if (sht31.begin(0x45))
  {
    ESP_LOGI(TAG, "SHT3x initialized at 0x45");
    return SensorType::SHT3x;
  }
  return SensorType::None;
}
} // namespace

void task_home_sensor_exec(void *pvParameters)
{
  (void)pvParameters;

  // Попытаться инициализировать датчик: сначала BME280, затем SHT3x
  SensorType active_sensor = init_sensor();
  if (active_sensor == SensorType::None)
    ESP_LOGW(TAG, "No BME280/SHT3x found; will retry periodically");

  TickType_t xLastWakeTime = xTaskGetTickCount();
  StackMonitor_t stackMon;
  stack_monitor_init(&stackMon, TAG);

  // Буферы для усреднения последних HOME_SENSOR_AVG_SAMPLES измерений
  static float temp_buf[HOME_SENSOR_AVG_SAMPLES] = {0.0f};
  static float press_buf[HOME_SENSOR_AVG_SAMPLES] = {0.0f};
  static uint8_t hum_buf[HOME_SENSOR_AVG_SAMPLES] = {0};
  static int buf_pos = 0;
  static int buf_count = 0;
  static float sum_temp = 0.0f;
  static float sum_press = 0.0f;
  static int sum_hum = 0;
  // Счётчик подряд идущих сбоев чтения — для переинициализации датчика
  static unsigned bad_samples = 0;

  // Полный сброс накопленных данных: используется при переинициализации,
  // чтобы старые (в том числе нечисловые) значения не участвовали в среднем
  auto reset_averages = []()
  {
    for (int i = 0; i < HOME_SENSOR_AVG_SAMPLES; ++i)
    {
      temp_buf[i] = 0.0f;
      press_buf[i] = 0.0f;
      hum_buf[i] = 0;
    }
    buf_pos = 0;
    buf_count = 0;
    sum_temp = 0.0f;
    sum_press = 0.0f;
    sum_hum = 0;
  };

  vTaskDelay(20000 / portTICK_PERIOD_MS); // небольшая задержка перед началом работы

  for (;;)
  {
    // Sample stack high-water mark and handle logging via helper
    stack_monitor_sample(&stackMon, PROTASK_HOME_SENSOR_STACK_SIZE);

    if (active_sensor == SensorType::None)
    {
      // попытка повторной инициализации (BME280 → SHT3x)
      active_sensor = init_sensor();
      if (active_sensor != SensorType::None)
      {
        bad_samples = 0;
        reset_averages();
        // Сбросить просроченное расписание: иначе vTaskDelayUntil() после
        // длительного отсутствия датчика отработает серию «догоняющих» замеров
        xLastWakeTime = xTaskGetTickCount();
      }
      else
      {
        vTaskDelay(pdMS_TO_TICKS(5000));
        continue;
      }
    }

    // Считывание с активного датчика (текущее измерение)
    float cur_t;
    float cur_p;
    float cur_h_raw;
    if (active_sensor == SensorType::BME280)
    {
      cur_t = bme.readTemperature();       // C
      cur_p = bme.readPressure() / 100.0F; // hPa
      cur_h_raw = bme.readHumidity();      // %
    }
    else
    {
      cur_t = sht31.readTemperature();  // C
      cur_h_raw = sht31.readHumidity(); // %
      cur_p = 0.0f;                     // SHT3x не измеряет давление
    }

    // Сбой чтения (NaN/Inf или значение вне диапазона) не должен попадать
    // в буферы: иначе он навсегда отравит скользящее среднее и уйдёт в MQTT
    const bool valid = (active_sensor == SensorType::BME280)
                           ? is_valid_sample(cur_t, cur_p, cur_h_raw)
                           : is_valid_th(cur_t, cur_h_raw);
    if (!valid)
    {
      ++bad_samples;
      if (active_sensor == SensorType::BME280)
        ESP_LOGW(TAG, "Invalid BME280 sample #%u (T=%.2f P=%.2f H=%.2f), skipped",
                 bad_samples, cur_t, cur_p, cur_h_raw);
      else
        ESP_LOGW(TAG, "Invalid SHT3x sample #%u (T=%.2f H=%.2f), skipped",
                 bad_samples, cur_t, cur_h_raw);

      if (bad_samples >= kBadSampleLimit)
      {
        ESP_LOGW(TAG, "%s returned %u invalid samples in a row, re-initializing",
                 sensor_name(active_sensor), bad_samples);
        active_sensor = SensorType::None; // следующая итерация выполнит init_sensor()
        bad_samples = 0;
        reset_averages();
      }

      // Сохраняем минутный такт опроса, чтобы сбой не вызывал серию повторов
      vTaskDelayUntil(&xLastWakeTime, pdMS_TO_TICKS(60000));
      continue;
    }
    bad_samples = 0;

    // Влажность приводим к 0..100 уже после проверки диапазона
    const float clamped_h = cur_h_raw < 0.0f ? 0.0f : (cur_h_raw > 100.0f ? 100.0f : cur_h_raw);
    const uint8_t cur_h = static_cast<uint8_t>(lroundf(clamped_h));

    // Обновление сумм и буфера (циклический буфер длины HOME_SENSOR_AVG_SAMPLES)
    if (buf_count < HOME_SENSOR_AVG_SAMPLES)
    {
      temp_buf[buf_pos] = cur_t;
      press_buf[buf_pos] = cur_p;
      hum_buf[buf_pos] = cur_h;
      sum_temp += cur_t;
      sum_press += cur_p;
      sum_hum += cur_h;
      buf_count++;
    }
    else
    {
      // вычесть старое, записать новое
      sum_temp -= temp_buf[buf_pos];
      sum_press -= press_buf[buf_pos];
      sum_hum -= hum_buf[buf_pos];
      temp_buf[buf_pos] = cur_t;
      press_buf[buf_pos] = cur_p;
      hum_buf[buf_pos] = cur_h;
      sum_temp += cur_t;
      sum_press += cur_p;
      sum_hum += cur_h;
    }
    buf_pos = (buf_pos + 1) % HOME_SENSOR_AVG_SAMPLES;

    // Вычислить усреднённые значения (за buf_count измерений, до HOME_SENSOR_AVG_SAMPLES)
    float avg_t = sum_temp / (buf_count ? buf_count : 1);
    float avg_p = sum_press / (buf_count ? buf_count : 1);
    uint8_t avg_h = static_cast<uint8_t>(roundf(static_cast<float>(sum_hum) / (buf_count ? buf_count : 1)));

    if (active_sensor == SensorType::BME280)
      ESP_LOGI(TAG, "BME280 cur T=%.2f C P=%.2f hPa H=%d%% avg(T,P,H) = %.2f C / %.2f hPa / %d%%",
               cur_t, cur_p, cur_h, avg_t, avg_p, avg_h);
    else
      ESP_LOGI(TAG, "SHT3x cur T=%.2f C H=%d%% avg(T,H) = %.2f C / %d%%",
               cur_t, cur_h, avg_t, avg_h);

    // Формируем payload с усреднёнными значениями и отправляем в очередь.
    // ВАЖНО: после успешного xQueueSend() владение указателем переходит получателю,
    // поэтому обе копии (TFT и MQTT) создаются ДО первой отправки, а исходный
    // указатель после передачи в очередь больше не используется.
    HomeSensorData_t *payload = new HomeSensorData_t(); // TODO удалить после приема !!!
    if (!payload)
    {
      ESP_LOGE(TAG, "Failed to allocate HomeSensorData_t");
      vTaskDelay(pdMS_TO_TICKS(5000));
      continue;
    }
    payload->temperature_in = avg_t;
    payload->pressure_in = avg_p;
    payload->humidity_in = avg_h;

    // Копия для MQTT создаётся из локальных значений, пока payload ещё нам принадлежит
    HomeSensorData_t *payload_mqtt = new HomeSensorData_t();
    if (payload_mqtt)
    {
      payload_mqtt->temperature_in = avg_t;
      payload_mqtt->pressure_in = avg_p;
      payload_mqtt->humidity_in = avg_h;
    }
    else
    {
      ESP_LOGW(TAG, "Failed to allocate HomeSensorData_t copy for MQTT queue");
    }

    QueDataItem_t qitem;
    qitem.type = QUE_DATATYPE_IN_SENSOR_DATA;
    qitem.data = payload;

    if (pdPASS != xQueueSend(xQueue[PROTASK_TFT], &qitem, pdMS_TO_TICKS(100)))
    {
      ESP_LOGE(TAG, "Failed to send averaged home sensor data to TFT queue");
      delete payload;
    }

    if (payload_mqtt)
    {
      QueDataItem_t qitem_m;
      qitem_m.type = QUE_DATATYPE_IN_SENSOR_DATA;
      qitem_m.data = payload_mqtt;
      if (pdPASS != xQueueSend(xQueue[PROTASK_NETWORKING], &qitem_m, pdMS_TO_TICKS(100)))
      {
        delete payload_mqtt;
      }
    }

    // Интервал опроса 60 секунд
    vTaskDelayUntil(&xLastWakeTime, pdMS_TO_TICKS(60000));
  }

  vTaskDelete(NULL);
}
