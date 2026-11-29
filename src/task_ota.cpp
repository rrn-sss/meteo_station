#include "task_ota.h"
#include "certs.h"
#include "cfg_validate.h"
#include "common.h"
#include "nvscfg.h"
#include "stack_monitor.h"
#include "version.h"
#include <ArduinoJson.h>
#include <HTTPClient.h>
#include <Preferences.h>
#include <WiFi.h>
#include <WiFiClientSecure.h>
#include <esp32FOTA.hpp>
#include <esp_log.h>
#include <cstring>

static const char *TAG = "OTA";

// Пространство имён и ключ для маркера незавершённого OTA-обновления.
// Текущая версия прошивки здесь НЕ хранится — источником истины является
// APP_VERSION (include/version.h), то есть реально работающий образ.
#define NVS_OTA_NAMESPACE "ota"
#define NVS_OTA_PENDING_KEY "fw_pending"
// Ключ с «текущей» версией из прошивок <= 1.1.7: больше не используется
#define NVS_OTA_LEGACY_VERSION_KEY "fw_version"

// Интервал проверки обновлений (1 час)
#define OTA_CHECK_INTERVAL_MS (60UL * 60UL * 1000UL)

// Задержка первой проверки после старта (30 секунд после подключения WiFi)
#define OTA_INITIAL_DELAY_MS 30000

/**
 * Читает маркер незавершённого обновления (версию, которую пытались установить)
 */
static String nvs_get_pending_version()
{
  Preferences prefs;
  if (!prefs.begin(NVS_OTA_NAMESPACE, /*readOnly=*/true))
    return String("");

  const String pending = prefs.getString(NVS_OTA_PENDING_KEY, "");
  prefs.end();
  return pending;
}

static void nvs_set_pending_version(const char *version)
{
  Preferences prefs;
  if (!prefs.begin(NVS_OTA_NAMESPACE, /*readOnly=*/false))
  {
    ESP_LOGE(TAG, "Failed to open NVS for writing pending version");
    return;
  }
  prefs.putString(NVS_OTA_PENDING_KEY, version);
  prefs.end();
  ESP_LOGI(TAG, "Saved pending OTA version to NVS: %s", version);
}

static void nvs_clear_pending_version()
{
  Preferences prefs;
  if (!prefs.begin(NVS_OTA_NAMESPACE, /*readOnly=*/false))
  {
    ESP_LOGE(TAG, "Failed to open NVS for clearing pending version");
    return;
  }
  prefs.remove(NVS_OTA_PENDING_KEY);
  prefs.end();
}

/**
 * Удаляет устаревший ключ с версией прошивки, оставшийся от прошивок <= 1.1.7.
 * Значение в этом ключе могло расходиться с реально запущенным образом и
 * сбивало проверку обновлений (в том числе после отката на старую прошивку).
 */
static void nvs_remove_legacy_version()
{
  Preferences prefs;
  if (!prefs.begin(NVS_OTA_NAMESPACE, /*readOnly=*/false))
    return;

  if (prefs.isKey(NVS_OTA_LEGACY_VERSION_KEY))
  {
    prefs.remove(NVS_OTA_LEGACY_VERSION_KEY);
    ESP_LOGI(TAG, "Removed legacy NVS firmware version key");
  }
  prefs.end();
}

/**
 * @brief Проверка достижимости и структурной валидности манифеста OTA.
 *
 * esp32FOTA::execHTTPcheck() не различает «манифест недоступен» и «новой
 * версии нет» (оба случая дают false), поэтому для решения о показе сообщения
 * на TFT нужна отдельная лёгкая проверка. Функция:
 *   - выбирает транспорт по схеме URL: https:// → WiFiClientSecure с
 *     CERT_ISRG_ROOT_X1; http:// → WiFiClient; иначе — недоступно;
 *   - делает GET и принимает успех только при коде 200 или 301 (как библиотека);
 *   - считает манифест доступным, только если тело успешно парсится ArduinoJson.
 * Версии НЕ сравнивает и обновление НЕ запускает — это остаётся за esp32FOTA.
 *
 * @param url URL манифеста (тот же, что и у esp32FOTA)
 * @return true — манифест достижим и структурно валиден
 */
static bool ota_manifest_reachable(const char *url)
{
  if (url == nullptr || url[0] == '\0')
    return false;

  // ВАЖНО: клиент обязан жить дольше HTTPClient: HTTPClient хранит на него
  // указатель (_client) и в ~HTTPClient() вызывает _client->stop(). Локалы
  // разрушаются в обратном порядке объявления, поэтому клиенты объявляем
  // ДО http (та же идиома, что в http_helpers.cpp).
  WiFiClientSecure secureClient;
  WiFiClient plainClient;
  HTTPClient http;
  bool begun = false;

  if (strncmp(url, "https://", 8) == 0)
  {
    secureClient.setCACert(CERT_ISRG_ROOT_X1);
    begun = http.begin(secureClient, url);
  }
  else if (strncmp(url, "http://", 7) == 0)
  {
    begun = http.begin(plainClient, url);
  }
  else
  {
    ESP_LOGW(TAG, "Manifest probe: unsupported URL scheme in '%s'", url);
    return false;
  }

  if (!begun)
  {
    ESP_LOGW(TAG, "Manifest probe: HTTPClient::begin failed for '%s'", url);
    return false;
  }

  const int code = http.GET();
  ESP_LOGI(TAG, "Manifest probe HTTP code: %d", code);

  bool ok = false;
  if (code == 200 || code == 301)
  {
    JsonDocument doc;
    const DeserializationError err = deserializeJson(doc, http.getStream());
    ok = (err == DeserializationError::Ok);
    if (!ok)
      ESP_LOGW(TAG, "Manifest probe: JSON parse error: %s", err.c_str());
  }
  else
  {
    ESP_LOGW(TAG, "Manifest probe: unexpected HTTP code %d", code);
  }

  http.end();
  return ok;
}

void task_ota_exec(void *pvParameters)
{
  ESP_LOGI(TAG, "OTA task started, waiting for WiFi...");

  // Ожидаем подключения к WiFi
  while (WiFi.status() != WL_CONNECTED)
  {
    vTaskDelay(pdMS_TO_TICKS(5000));
  }

  ESP_LOGI(TAG, "WiFi connected. Firmware version: %s", APP_VERSION);

  // URL манифеста OTA читаем из конфигурации (NVS/веб-портал), а не из #define.
  PrjCfgData cfg;
  NvsCfg::load(cfg);

  // Пустое или состоящее только из пробелов значение = «OTA выключен тихо».
  bool urlBlank = true;
  for (const char *p = cfg.ota_manifest_url; *p != '\0'; ++p)
  {
    if (*p != 0x20 && *p != 0x09 && *p != 0x0D && *p != 0x0A)
    {
      urlBlank = false;
      break;
    }
  }

  if (urlBlank)
  {
    // OTA выключен тихо: никаких сетевых обращений, esp32FOTA не создаём,
    // бит сообщения НЕ ставим.
    ESP_LOGW(TAG, "OTA disabled: manifest URL not configured (empty)");
    while (1)
    {
      vTaskDelay(pdMS_TO_TICKS(OTA_CHECK_INTERVAL_MS));
    }
  }

  if (!CfgValidate::isOtaUrlValid(cfg.ota_manifest_url))
  {
    // Невалидный непустой URL — OTA выключен. Значение уже сохранено как есть
    // (P1). Сетевых обращений нет, esp32FOTA не создаём; один раз ставим бит,
    // чтобы TFT показал сообщение о невозможности обновления.
    ESP_LOGW(TAG, "OTA disabled: manifest URL invalid: '%s'", cfg.ota_manifest_url);
    if (xEventGroup)
      xEventGroupSetBits(xEventGroup, BIT_OTA_IMPOSSIBLE_BIT);
    while (1)
    {
      vTaskDelay(pdMS_TO_TICKS(OTA_CHECK_INTERVAL_MS));
    }
  }

  ESP_LOGI(TAG, "Manifest URL: %s", cfg.ota_manifest_url);

  // Маркер в NVS нужен только для диагностики незавершённого обновления:
  // он не участвует в сравнении версий, поэтому не может «подменить» текущую прошивку.
  const String pendingVersion = nvs_get_pending_version();
  if (pendingVersion.length() > 0)
  {
    if (pendingVersion == APP_VERSION)
      ESP_LOGI(TAG, "OTA update to %s completed successfully", pendingVersion.c_str());
    else
      ESP_LOGW(TAG, "OTA to %s did not complete, running %s", pendingVersion.c_str(), APP_VERSION);
    nvs_clear_pending_version();
  }

  // Подчистить ключ версии, оставшийся от старых прошивок
  nvs_remove_legacy_version();

  // Создать объект esp32FOTA:
  //   firmwareType    — имя прошивки (должно совпадать с полем "name" в manifest.json)
  //   currentVersion  — текущая версия прошивки (реально запущенный образ)
  //   validate        — проверять MD5/SHA256 (false = не проверять)
  //   allow_insecure  — разрешить HTTPS без проверки сертификата (false = проверять сертификат)
  esp32FOTA fota("meteo_station", APP_VERSION, false, false);
  // Установить CA-сертификат для проверки HTTPS
  CryptoMemAsset root_ca("ISRG Root X1", CERT_ISRG_ROOT_X1, strlen(CERT_ISRG_ROOT_X1));
  fota.setRootCA(&root_ca);
  // Указать URL манифеста через API библиотеки
  fota.setManifestURL(cfg.ota_manifest_url);

  StackMonitor_t stackMon;
  stack_monitor_init(&stackMon, TAG);

  // Начальная задержка, чтобы система успела инициализироваться
  vTaskDelay(pdMS_TO_TICKS(OTA_INITIAL_DELAY_MS));

  // Флаг «первая проверка после boot»: probe доступности манифеста и сообщение
  // о невозможности обновления выполняются не более одного раза за загрузку.
  bool firstCheck = true;

  while (1)
  {
    if (WiFi.status() == WL_CONNECTED)
    {
      ESP_LOGI(TAG, "Checking for firmware update...");

      bool updateAvailable = fota.execHTTPcheck();

      if (updateAvailable)
      {
        // semver_render() пишет строку без ограничения длины, поэтому даём запас
        char newVersion[64] = {0};
        fota.getPayloadVersion(newVersion);

        if (newVersion[0] == '\0')
        {
          ESP_LOGW(TAG, "Manifest has no valid version — OTA skipped");
        }
        else if (strcmp(newVersion, APP_VERSION) == 0)
        {
          // Защита от лишней перезаписи тем же образом, даже если библиотека
          // сочла версии разными
          ESP_LOGW(TAG, "Manifest version %s equals running version — OTA skipped", newVersion);
        }
        else
        {
          ESP_LOGI(TAG, "New firmware %s available (running %s), starting OTA...", newVersion, APP_VERSION);

          // Signal other tasks (TFT) that OTA update processing starts
          if (xEventGroup)
            xEventGroupSetBits(xEventGroup, BIT_OTA_UPDATE_BIT);

          // Маркер нужен только для диагностики после перезагрузки и не
          // используется как текущая версия прошивки
          nvs_set_pending_version(newVersion);

          fota.execOTA();

          // После успешного обновления ESP автоматически перезагрузится.
          // Если execOTA вернул управление — произошла ошибка.
          nvs_clear_pending_version();
          // If execOTA returned, update didn't complete — clear OTA bit so UI returns to normal
          if (xEventGroup)
            xEventGroupClearBits(xEventGroup, BIT_OTA_UPDATE_BIT);
          ESP_LOGE(TAG, "OTA update to %s failed, will retry after next interval", newVersion);
        }
      }
      else
      {
        ESP_LOGI(TAG, "No new firmware available. Current version is %s", APP_VERSION);

        // На первой после boot итерации: если манифест недоступен/битый —
        // один раз просим TFT показать сообщение о невозможности обновления.
        // Если манифест корректен (просто нет новой версии) — бит НЕ ставим.
        if (firstCheck && !ota_manifest_reachable(cfg.ota_manifest_url))
        {
          if (xEventGroup)
            xEventGroupSetBits(xEventGroup, BIT_OTA_IMPOSSIBLE_BIT);
        }
      }
    }
    else
    {
      ESP_LOGW(TAG, "WiFi not connected, skipping OTA check");
    }

    // Probe доступности манифеста выполняется только на первой итерации.
    firstCheck = false;

    stack_monitor_sample(&stackMon, PROTASK_OTA_STACK_SIZE);

    vTaskDelay(pdMS_TO_TICKS(OTA_CHECK_INTERVAL_MS));
  }
}