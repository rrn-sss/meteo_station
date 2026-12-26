#include "task_nrf24.h"
#include "common.h"
#include "stack_monitor.h"
#include "tasks_common.h"
#include <Arduino.h>
#include <RF24.h>
#include <SPI.h>
#include <cmath>
#include <esp_log.h>

RF24 radio(NRF_CE_PIN, NRF_CSN_PIN); // радиоприемник nRF24L01+

// Временные метрики приёмов: разница, максимум, сумма для среднего и счётчик
static uint32_t nrf_last_recv_ms = 0;
static uint32_t nrf_max_delta_ms = 0;
static uint64_t nrf_sum_deltas_ms = 0;
static uint32_t nrf_recv_count = 0;

constexpr uint32_t kOutSensorWindowMs = 5 * 60 * 1000;

static OutSensorData_t g_window_min_data{};
static uint32_t g_window_start_ms = 0;
static bool g_first_data_sent = false;
static bool g_window_active = false;

namespace
{
// Правдоподобные диапазоны для пакета наружного датчика (SHTC3 + барометр,
// заряд батареи в процентах — см. README). По духу это то же правило, что и
// для BME280 в task_home_sensor.cpp: NaN/Inf и мусор от повреждённого приёма
// не должны попадать ни в окно агрегации, ни на экран, ни в MQTT/NarodMon.
constexpr float kOutTempMinC = -90.0f;
constexpr float kOutTempMaxC = 90.0f;
constexpr uint16_t kOutPressMinHpa = 300;
constexpr uint16_t kOutPressMaxHpa = 1100;
constexpr float kOutHumMinPct = -1.0f; // допускаем небольшой выход за 0..100
constexpr float kOutHumMaxPct = 101.0f;
constexpr uint16_t kOutBatMaxPct = 100;

constexpr uint8_t kNrfChannel = 103;
constexpr uint64_t kNrfPipeAddress = 0xA337D135B1ULL;
constexpr uint8_t kMaxFifoPayloadsPerPoll = 3;
constexpr uint32_t kRadioReconfigPauseMs = 50;

bool is_valid_out_sample(const OutSensorData_t &d)
{
  // У внешнего датчика на SHTC3/SHT31 барометра нет, и он передаёт pressure = 0.
  // Ноль означает «давление не измеряется» и допустим; остальные значения
  // должны попадать в правдоподобный диапазон.
  const bool pressureOk = (d.pressure == 0) ||
                          (d.pressure >= kOutPressMinHpa && d.pressure <= kOutPressMaxHpa);

  return std::isfinite(d.temperature) && std::isfinite(d.humidity) &&
         d.temperature >= kOutTempMinC && d.temperature <= kOutTempMaxC &&
         d.humidity >= kOutHumMinPct && d.humidity <= kOutHumMaxPct &&
         pressureOk && d.bat_charge <= kOutBatMaxPct;
}

bool nrf_radio_config_lost()
{
  return radio.getChannel() != kNrfChannel ||
         radio.getDataRate() != RF24_250KBPS ||
         radio.getPALevel() != RF24_PA_HIGH;
}

void nrf24_reconfigure_radio()
{
  radio.setChannel(kNrfChannel);
  radio.setDataRate(RF24_250KBPS);
  radio.setPALevel(RF24_PA_HIGH);
  radio.setAutoAck(true);
  radio.openReadingPipe(0, kNrfPipeAddress);
  radio.startListening();
}

bool nrf24_ensure_radio_config()
{
  if (!radio.isChipConnected() || nrf_radio_config_lost() || radio.failureDetected)
  {
    ESP_LOGW("NRF24", "Radio config lost or failure detected, reconfiguring radio");
    radio.begin();
    nrf24_reconfigure_radio();
    radio.failureDetected = false;
    vTaskDelay(pdMS_TO_TICKS(kRadioReconfigPauseMs));
  }
  return radio.isChipConnected();
}
} // namespace

static void send_out_sensor_to_queues(const OutSensorData_t &data)
{
  // Данные доставляются получателям независимо: переполнение очереди TFT не
  // должно блокировать публикацию в MQTT/NarodMon и наоборот. Копии создаются
  // заранее, чтобы после xQueueSend() не обращаться к переданному указателю.
  OutSensorData_t *payload = new OutSensorData_t();
  OutSensorData_t *payload_mqtt = new OutSensorData_t();

  if (payload)
    *payload = data;
  else
    ESP_LOGE("NRF24", "Failed to allocate OutSensorData_t for TFT queue");

  if (payload_mqtt)
    *payload_mqtt = data;
  else
    ESP_LOGE("NRF24", "Failed to allocate OutSensorData_t for networking queue");

  if (payload)
  {
    QueDataItem_t qitem;
    qitem.type = QUE_DATATYPE_OUT_SENSOR_DATA;
    qitem.data = payload;
    if (pdPASS != xQueueSend(xQueue[PROTASK_TFT], &qitem, pdMS_TO_TICKS(100)))
    {
      ESP_LOGE("NRF24", "Failed to send OutSensorData to TFT queue");
      delete payload;
    }
  }

  if (payload_mqtt)
  {
    QueDataItem_t qitem_m;
    qitem_m.type = QUE_DATATYPE_OUT_SENSOR_DATA;
    qitem_m.data = payload_mqtt;
    if (pdPASS != xQueueSend(xQueue[PROTASK_NETWORKING], &qitem_m, pdMS_TO_TICKS(100)))
    {
      ESP_LOGE("NRF24", "Failed to send OutSensorData to networking queue");
      delete payload_mqtt;
    }
  }
}

static uint8_t nrf24_read_fifo_packets()
{
  uint8_t packets_read = 0;
  bool failed = false;

  // FIFO nRF24 вмещает максимум 3 пакета, поэтому читаем не более 3 за вызов
  for (uint8_t i = 0; i < kMaxFifoPayloadsPerPoll && radio.available(); ++i)
  {
    OutSensorData_t data{};
    size_t len = sizeof(data);
    radio.read(&data, len);
    ++packets_read;

    // Мусорный пакет (повреждённый приём) отбрасывается целиком: он не
    // участвует в статистике, в окне агрегации и не уходит в очереди
    if (!is_valid_out_sample(data))
    {
      ESP_LOGW("NRF24", "Invalid OutSensorData packet ignored: T=%.2f H=%.2f P=%u BAT=%u",
               data.temperature, data.humidity, data.pressure, data.bat_charge);
      failed = true;
      continue;
    }

    // Время приёма и статистика интервалов
    uint32_t now_ms = millis();
    uint32_t delta_ms = 0;
    if (nrf_last_recv_ms != 0)
    {
      if (now_ms >= nrf_last_recv_ms)
        delta_ms = now_ms - nrf_last_recv_ms;
      else
        delta_ms = (UINT32_MAX - nrf_last_recv_ms) + now_ms + 1; // millis() wrap-around safety

      nrf_sum_deltas_ms += delta_ms;
      nrf_recv_count++;
      if (delta_ms > nrf_max_delta_ms)
        nrf_max_delta_ms = delta_ms;
    }
    nrf_last_recv_ms = now_ms;

    ESP_LOGI("NRF24", "Received OutSensorData: T=%.2f, H=%.2f, P=%u, BAT=%u",
             data.temperature, data.humidity, data.pressure, data.bat_charge);
    ESP_LOGI("NRF24", "Inter-receive: %ums, max=%ums, avg=%.2fms",
             delta_ms, nrf_max_delta_ms,
             (nrf_recv_count ? (float)nrf_sum_deltas_ms / nrf_recv_count : 0.0f));

    if (!g_first_data_sent)
    {
      send_out_sensor_to_queues(data);
      g_window_min_data = data;
      g_window_start_ms = now_ms;
      g_window_active = true;
      g_first_data_sent = true;
      ESP_LOGI("NRF24", "First data sent immediately, window started");
    }
    else if (!g_window_active)
    {
      g_window_min_data = data;
      g_window_start_ms = now_ms;
      g_window_active = true;
    }
    else
    {
      if (data.temperature < g_window_min_data.temperature)
        g_window_min_data.temperature = data.temperature;
      if (data.humidity < g_window_min_data.humidity)
        g_window_min_data.humidity = data.humidity;
      if (data.bat_charge < g_window_min_data.bat_charge)
        g_window_min_data.bat_charge = data.bat_charge;
    }
  }

  if (failed)
    radio.failureDetected = true;

  return packets_read;
}

bool nrf24_poll_once()
{
  nrf24_ensure_radio_config();
  if (!radio.isChipConnected())
    return false;

  if (radio.available())
  {
    // Read all available payloads (up to FIFO limit) and update last-received time
    const uint8_t packets = nrf24_read_fifo_packets();
    if (radio.failureDetected)
      nrf24_ensure_radio_config();
    return packets > 0;
  }
  return false;
}

void task_nrf24_exec(void *pvParameters)
{
  (void)pvParameters;
  // Task handle not needed for polling mode

  // Initialize SPI for nRF24 and radio
  SPI.begin(NRF_SCK_PIN, NRF_MISO_PIN, NRF_MOSI_PIN, NRF_CSN_PIN);

  if (!radio.begin())
  {
    ESP_LOGE("NRF24", "nRF24L01+ init failed in task, will retry every 5s");
    for (;;)
    {
      vTaskDelay(pdMS_TO_TICKS(5000));
      if (radio.begin())
        break;
    }
  }

  // Diagnostic info: check chip connection and print radio details
  if (!radio.isChipConnected())
    ESP_LOGW("NRF24", "Radio chip not responding (isChipConnected() == false)");
  else
    ESP_LOGI("NRF24", "Radio chip is connected");

  // Configure radio for simple reception
  // Set channel, data rate, power level and address (pipe)
  nrf24_reconfigure_radio();
  radio.failureDetected = false;

  radio.printDetails();

  // Polling mode: no hardware IRQs or ISR installed

  StackMonitor_t stackMon;

  ESP_LOGI("NRF24", "nRF24 receiver task started, waiting for data...");

  stack_monitor_init(&stackMon, "NRF24");
  for (;;)
  {
    stack_monitor_sample(&stackMon, PROTASK_NRF_RECEIVER_STACK_SIZE);

    nrf24_poll_once();

    uint32_t now_ms = millis();
    if (g_window_active)
    {
      uint32_t elapsed = 0;
      if (now_ms >= g_window_start_ms)
        elapsed = now_ms - g_window_start_ms;
      else
        elapsed = (UINT32_MAX - g_window_start_ms) + now_ms + 1;

      if (elapsed >= kOutSensorWindowMs)
      {
        ESP_LOGI("NRF24", "Window expired, sending min data: T=%.2f, H=%.2f, BAT=%u",
                 g_window_min_data.temperature, g_window_min_data.humidity, g_window_min_data.bat_charge);
        send_out_sensor_to_queues(g_window_min_data);
        g_window_active = false;
      }
    }

    // Wait 5 seconds before next poll
    vTaskDelay(pdMS_TO_TICKS(5000));
  }
}
