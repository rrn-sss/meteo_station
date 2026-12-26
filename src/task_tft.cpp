#include "task_tft.h"
#include "meteowidgets.h"
#include "openmeteo.h"
#include "stack_monitor.h"
#include "tasks_common.h"
#include <esp_heap_caps.h>
#include <esp_log.h>
#include <time.h>

// Helper macro for LittleFS mutex protection
#define LITTLEFS_LOCK()                              \
  do                                                 \
  {                                                  \
    if (xLittleFSMutex)                              \
      xSemaphoreTake(xLittleFSMutex, portMAX_DELAY); \
  } while (0)

#define LITTLEFS_UNLOCK()             \
  do                                  \
  {                                   \
    if (xLittleFSMutex)               \
      xSemaphoreGive(xLittleFSMutex); \
  } while (0)

// Длительность показа виджета «Cannot update firmware. / Check OTA settings.»
#define OTA_FAILED_WIDGET_SHOW_MS 10000

LGFX tft; // Создать экземпляр LovyanGFX (драйвер дисплея)

void task_tft_exec(void *pvParameters)
{
  MeteoWidgets *meteo_widgets = MeteoWidgets::createInstance(tft); // Создать или получить единственный экземпляр MeteoWidgets
  GeoMagneticKpMax geomag{}; // прогноз геомагнитной обстановки
  bool haveGeomag = false;
  TickType_t lastGeomagSuccessTick = 0;
  bool prevKpVisible[4] = {false, false, false, false};
  float prevKpValue[4] = {-1.0f, -1.0f, -1.0f, -1.0f};

  // настройки tft
  if (!tft.init())
  {
    ESP_LOGE("TFT", "LovyanGFX initialization failed, deleting task...");
    vTaskDelete(NULL); // ошибка инициализации, удаляем задачу
  }
  LITTLEFS_LOCK();
  tft.setFileStorage(LittleFS);
  LITTLEFS_UNLOCK();

  if (!meteo_widgets)
  {
    ESP_LOGE("TFT", "MeteoWidgets parameter is NULL, deleting task...");
    vTaskDelete(NULL); // ошибка параметра, удаляем задачу
  }
  else
    meteo_widgets->init(); // инициализация виджетов TFT

  TickType_t xLastWakeTime = xTaskGetTickCount();
  // Для логирования минимального остатка стека (high-water mark)
  TickType_t xLastStackLog = xTaskGetTickCount();
  StackMonitor_t stackMon;
  stack_monitor_init(&stackMon, "TFT");

  // Буфер для последних полученных данных от OpenMeteo
  OpenMeteoData latestMeteo[_METEO_DATA_NUM_];
  bool haveMeteo[_METEO_DATA_NUM_] = {false, false, false, false};
  TickType_t lastMeteoUpdateTick = 0; // время последнего обновления данных
  bool haveMeteoTimestamp = false;    // тик 0 — валидная метка, поэтому нужен отдельный флаг
  bool prevMeteoValid = true;         // предыдущее состояние valid (для детекции перехода в stale)

  // Буферы для хранения данных домашнего и наружнего датчиков
  HomeSensorData_t inSensorData = {0.0f, 0, 0.0f};
  OutSensorData_t outSensorData{}; // используем default initialization (поля уже инициализированы в структуре)
  bool inSensorValid = false;      // флаг валидности данных комнатного (in) датчика
  bool outSensorValid = false;     // флаг валидности данных наружнего датчика
  // Время последнего получения данных от датчиков (для timeout)
  TickType_t lastInSensorTick = 0;
  TickType_t lastOutSensorTick = 0;
  bool haveInSensorTimestamp = false;  // тик 0 — валидная метка
  bool haveOutSensorTimestamp = false; // тик 0 — валидная метка
  bool f_first = true;
  bool f_ota_widget_is_drawn = false;
  // Устанавливается при снятии BIT_OTA_UPDATE_BIT: экран обновления залил
  // дисплей целиком, поэтому нужно полностью восстановить все виджеты
  bool forceFullRedraw = false;
  // Отложенная повторная попытка отрисовки текущего метео-виджета при ошибке
  // аллокации спрайтов (не чаще раза в 1000 мс).
  TftCurrentWidgetState currentWidgetState;
  // Виджет «невозможно обновить прошивку» (BIT_OTA_IMPOSSIBLE_BIT): рисуется
  // один раз, держится OTA_FAILED_WIDGET_SHOW_MS, затем бит снимает сам TFT-таск
  // и запускает полное восстановление обычного экрана.
  bool f_ota_failed_widget_is_drawn = false;
  TickType_t ota_failed_shown_tick = 0;
  // Хранение наименования населённого пункта; пока пустая строка
  String cityName = String("");
  // Placeholder external sensor battery level (0..100). Update from NRF handler when available.
  uint8_t externalBatteryLevel = 100;

  struct tm prev_timeinfo = {}; // предыдущее время для детекции смены даты
  // Время может быть ещё не синхронизировано: до первого успешного getLocalTime()
  // структура остаётся обнулённой, а зависящий от даты код не выполняется
  bool havePrevTime = getLocalTime(&prev_timeinfo);

  vTaskDelay(10000 / portTICK_PERIOD_MS); // задержка перед началом работы (для "стабилизации" LittleFS и TFT)

  // бесконечный цикл
  while (1)
  {
    // Sample stack high-water mark and handle logging via helper
    stack_monitor_sample(&stackMon, PROTASK_TFT_STACK_SIZE);

    // If OTA update is in progress, display only the update-processing widget
    EventBits_t evt_bits_now = xEventGroupGetBits(xEventGroup);
    if ((evt_bits_now & BIT_OTA_UPDATE_BIT) != 0)
    {
      if (!f_ota_widget_is_drawn)
        meteo_widgets->draw_update_processing_widget();
      f_ota_widget_is_drawn = true; // Set flag to avoid redrawing the OTA widget repeatedly
      vTaskDelayUntil(&xLastWakeTime, 1000 / portTICK_PERIOD_MS);
      continue; // skip normal updates while OTA is running
    }
    else if (f_ota_widget_is_drawn)
    {
      // OTA завершён (успех → перезагрузка, ошибка → бит снимается в task_ota.cpp).
      // Сбрасываем флаг, чтобы следующая попытка снова показала экран обновления,
      // и запускаем полное восстановление экрана: OTA-виджет выполнял fillScreen,
      // поэтому без forceFullRedraw дата/город/батарея/датчики/прогноз остаются
      // пустыми до ближайшего сетевого события (до 10 минут).
      f_ota_widget_is_drawn = false;
      forceFullRedraw = true;
      f_first = true; // форсирует перерисовку часов и даты в этой же итерации
    }

    // Виджет «Cannot update firmware. / Check OTA settings.» (BIT_OTA_IMPOSSIBLE_BIT).
    // Приоритет у BIT_OTA_UPDATE_BIT: если стоят оба бита, выше сработал continue.
    if ((evt_bits_now & BIT_OTA_IMPOSSIBLE_BIT) != 0)
    {
      if (!f_ota_failed_widget_is_drawn)
      {
        meteo_widgets->draw_update_failed_widget();
        ota_failed_shown_tick = xTaskGetTickCount();
        f_ota_failed_widget_is_drawn = true;
      }
      else if (tft_tick_elapsed(xTaskGetTickCount(), ota_failed_shown_tick, pdMS_TO_TICKS(OTA_FAILED_WIDGET_SHOW_MS)))
      {
        // Показали N секунд — снимаем бит и полностью восстанавливаем экран
        xEventGroupClearBits(xEventGroup, BIT_OTA_IMPOSSIBLE_BIT);
        f_ota_failed_widget_is_drawn = false;
        forceFullRedraw = true;
        f_first = true;
      }
      // Пока бит установлен — не рисуем обычные виджеты поверх залитого экрана
      vTaskDelayUntil(&xLastWakeTime, 1000 / portTICK_PERIOD_MS);
      continue;
    }

    // Получение текущего времени и обновление виджетов часов/ даты на TFT
    struct tm timeinfo = {};
    const bool haveTime = getLocalTime(&timeinfo);
    if (haveTime)
    {
      // Обновляем виджет часов только при изменении минут
      uint8_t hh = static_cast<uint8_t>(timeinfo.tm_hour);
      uint8_t mm = static_cast<uint8_t>(timeinfo.tm_min);
      const uint8_t padding = 6;
      bool ret1{false}, ret2{false};

      if (!havePrevTime ||
          hh != static_cast<uint8_t>(prev_timeinfo.tm_hour) ||
          mm != static_cast<uint8_t>(prev_timeinfo.tm_min) || f_first)
        ret1 = meteo_widgets->draw_dig_clock_widget(padding, padding, hh, mm);

      if (!havePrevTime ||
          timeinfo.tm_mday != prev_timeinfo.tm_mday ||
          timeinfo.tm_mon != prev_timeinfo.tm_mon ||
          timeinfo.tm_year != prev_timeinfo.tm_year || f_first)
      {
        char datebuf[32];
        snprintf(datebuf, sizeof(datebuf), "%02d-%02d-%04d", timeinfo.tm_mday, timeinfo.tm_mon + 1, timeinfo.tm_year + 1900);
        ret2 = meteo_widgets->draw_current_date_widget(MeteoWidgets::getClockDigsW() + padding, padding, String(datebuf));
      }

      prev_timeinfo = timeinfo; // сохранить текущее время как предыдущее для следующей итерации
      havePrevTime = true;
      if (ret1 && ret2)
        f_first = false;
    }
    else
    {
      ESP_LOGW("TFT", "getLocalTime() failed — skipping clock update");
    }

    // Неблокирующее чтение группы событий и отрисовка виджета состояния подключения
    {
      EventBits_t bits = xEventGroupGetBits(xEventGroup);
      bool wifiUp = (bits & BIT_WIFI_STATE_UP) != 0;
      bool linkDown = (bits & BIT_OPEN_METEO_UP) != 0;
      bool linkUp = ((bits & BIT_MQTT_STATE_UP) != 0) && ((bits & BIT_NARODMON_UP) != 0);

      if (!wifiUp)
        linkDown = linkUp = false;

      // up = meteoUp (OpenMeteo данные получены), down = тот же статус, wifi = wifiUp
      meteo_widgets->draw_connection_state_widget(linkUp, linkDown, wifiUp);
    }

    // Неблокирующий опрос очереди данных и обновление виджетов при поступлении новых данных
    bool meteoDataReceived = false; // флаг: были ли получены новые метеоданные в этой итерации
    bool geomagReceived = false;    // флаг: были ли получены новые геомагнитные данные в этой итерации
    QueDataItem_t qitem;
    while (xQueueReceive(xQueue[PROTASK_TFT], &qitem, 0) == pdPASS) // вычитываем все доступные элементы очереди
    {
      if (qitem.type == QUE_DATATYPE_CITYNAME)
      {
        String *pname = static_cast<String *>(qitem.data);
        if (pname)
        {
          ESP_LOGI("TFT", "Received CITYNAME: %s", pname->c_str());
          cityName = *pname;
          delete pname;
        }
      }
      else if (qitem.type == QUE_DATATYPE_METEO)
      {
        OpenMeteoData *pdata = static_cast<OpenMeteoData *>(qitem.data);
        if (pdata && pdata->index >= 0 && pdata->index < _METEO_DATA_NUM_)
        {
          // Защита: полностью занулённая запись прогноза не должна затирать последние корректные данные
          const bool zeroedForecast = (pdata->index != METEO_DATA_CURRENT) && (pdata->date[0] == '\0') &&
                                      (pdata->weather_code == 0) && (pdata->temperature == 0.0f) &&
                                      (pdata->temperature_max == 0.0f) && (pdata->temperature_min == 0.0f) &&
                                      (pdata->wind_speed == 0.0f) && (pdata->wind_direction == 0) &&
                                      (pdata->precipitation == 0.0f);
          if (zeroedForecast)
          {
            ESP_LOGW("TFT", "Ignoring zeroed forecast record METEO[%d]", static_cast<int>(pdata->index));
            delete pdata;
            continue;
          }

          ESP_LOGI("TFT", "Got data METEO[%u] from queue", pdata->index);
          // Сохранить данные в локальный буфер
          latestMeteo[pdata->index] = *pdata;
          haveMeteo[pdata->index] = true;
          lastMeteoUpdateTick = xTaskGetTickCount();
          haveMeteoTimestamp = true;
          meteoDataReceived = true;
          delete pdata;
        }
        else if (pdata)
        {
          delete pdata;
        }
      }
      else if (qitem.type == QUE_DATATYPE_GEOMAGNETIC)
      {
        GeoMagneticKpMax *pdata = static_cast<GeoMagneticKpMax *>(qitem.data);
        if (pdata)
        {
          ESP_LOGI("TFT", "Got data GEOMAGNETIC from queue");
          // запоминаем геомагнитный прогноз в глобальной структуре
          geomag = *pdata;
          haveGeomag = true;
          lastGeomagSuccessTick = xTaskGetTickCount();
          geomagReceived = true;

          delete pdata;
        }
      }
      else if (qitem.type == QUE_DATATYPE_IN_SENSOR_DATA)
      {
        HomeSensorData_t *pdata = static_cast<HomeSensorData_t *>(qitem.data);
        if (pdata)
        {
          ESP_LOGI("TFT", "Got data IN_SENSOR from queue");
          // Сохраняем данные домашнего датчика
          inSensorData = *pdata;
          inSensorValid = true;
          lastInSensorTick = xTaskGetTickCount();
          haveInSensorTimestamp = true;

          const uint8_t padding = 6;
          int x = 0;
          int y = MeteoWidgets::getClockDigsH() + padding;

          // Перерисовываем два раздельных виджета: наружный (лево) и внутренний (право)
          meteo_widgets->draw_home_out_data_widget(x, y,
                                                   outSensorData.temperature, static_cast<uint8_t>(outSensorData.humidity),
                                                   outSensorValid);
          meteo_widgets->draw_home_in_data_widget(x, y,
                                                  inSensorData.temperature_in, inSensorData.humidity_in,
                                                  inSensorValid);
          meteo_widgets->draw_city_name_widget(MeteoWidgets::CITY_NAME_X, MeteoWidgets::CITY_NAME_Y, cityName);

          delete pdata;
        }
      }
      else if (qitem.type == QUE_DATATYPE_OUT_SENSOR_DATA)
      {
        OutSensorData_t *pdata = static_cast<OutSensorData_t *>(qitem.data);
        if (pdata)
        {
          ESP_LOGI("TFT", "Got data OUT_SENSOR from queue");
          // Сохраняем данные наружнего датчика
          outSensorData = *pdata;
          outSensorValid = true;
          lastOutSensorTick = xTaskGetTickCount();
          haveOutSensorTimestamp = true;

          ESP_LOGI("TFT", "Out sensor data received: temp=%.1f, hum=%.1f, charge=%u%%",
                   outSensorData.temperature, outSensorData.humidity, outSensorData.bat_charge);

          const uint8_t padding = 6;
          int x = 0;
          int y = MeteoWidgets::getClockDigsH() + padding;

          // Перерисовываем два раздельных виджета: наружный (лево) и внутренний (право)
          meteo_widgets->draw_home_out_data_widget(x, y,
                                                   outSensorData.temperature, static_cast<uint8_t>(outSensorData.humidity),
                                                   outSensorValid);
          meteo_widgets->draw_home_in_data_widget(x, y,
                                                  inSensorData.temperature_in, inSensorData.humidity_in,
                                                  inSensorValid);
          // Обновить индикатор заряда батареи внешнего датчика
          meteo_widgets->draw_battery_level_widget(static_cast<uint8_t>(outSensorData.bat_charge));
          meteo_widgets->draw_city_name_widget(MeteoWidgets::CITY_NAME_X, MeteoWidgets::CITY_NAME_Y, cityName);

          delete pdata;
        }
      }
      else
      {
        ESP_LOGW("TFT", "Received unsupported queue item type %d", static_cast<int>(qitem.type));
      }
    }

    // Доступность геомагнитного Kp: нужно синхронизированное время, данные не
    // старше 30 минут с последнего получения и Issued не старше 36 часов.
    const TickType_t nowTickForKp = xTaskGetTickCount();
    const int64_t now_utc = static_cast<int64_t>(time(nullptr));
    const bool kpAvailable = isGeoMagneticKpDisplayable(haveGeomag, haveTime, now_utc,
        static_cast<uint32_t>(nowTickForKp), static_cast<uint32_t>(lastGeomagSuccessTick), geomag);

    bool currentKpVisible[4] = {false, false, false, false};
    float currentKpValue[4] = {-1.0f, -1.0f, -1.0f, -1.0f};
    bool kpStateChanged = false;
    for (int idx = 1; idx < _METEO_DATA_NUM_; ++idx)
    {
      if (kpAvailable && haveMeteo[idx])
      {
        const OpenMeteoData &d = latestMeteo[idx];
        if (d.date[0] != '\0')
        {
          const GeoMagneticKpDay *kpDay = findGeoMagneticKpForDate(geomag, d.date);
          if (kpDay != nullptr)
          {
            currentKpVisible[idx] = true;
            currentKpValue[idx] = kpDay->kpmax;
          }
        }
      }
      if (currentKpVisible[idx] != prevKpVisible[idx] ||
          currentKpValue[idx] != prevKpValue[idx])
      {
        kpStateChanged = true;
      }
    }

    // Вычислить текущую валидность данных: данные устарели если прошло >= MAX_METEO_VALID_INTERVAL_MS
    bool meteoValid = false;
    if (haveMeteoTimestamp)
    {
      TickType_t now = xTaskGetTickCount();
      meteoValid = !tft_tick_elapsed(now, lastMeteoUpdateTick, pdMS_TO_TICKS(MAX_METEO_VALID_INTERVAL_MS));
    }

    // Проверить таймауты для комнатного и наружнего датчиков (если не получали > MAX_METEO_VALID_INTERVAL_MS — сбросить valid)
    {
      TickType_t now = xTaskGetTickCount();
      bool sensorsChanged = false;

      if (inSensorValid && haveInSensorTimestamp &&
          tft_tick_elapsed(now, lastInSensorTick, pdMS_TO_TICKS(MAX_METEO_VALID_INTERVAL_MS)))
      {
        inSensorValid = false;
        sensorsChanged = true;
      }

      if (outSensorValid && haveOutSensorTimestamp &&
          tft_tick_elapsed(now, lastOutSensorTick, pdMS_TO_TICKS(MAX_METEO_VALID_INTERVAL_MS)))
      {
        outSensorValid = false;
        sensorsChanged = true;
      }

      if (sensorsChanged)
      {
        // Перерисовать виджет с текущими флагами валидности
        const uint8_t padding = 6;
        int x = 0;
        int y = MeteoWidgets::getClockDigsH() + padding;
        // Перерисовываем два раздельных виджета: наружный (лево) и внутренний (право)
        meteo_widgets->draw_home_out_data_widget(x, y,
                                                 outSensorData.temperature, static_cast<uint8_t>(outSensorData.humidity),
                                                 outSensorValid);
        meteo_widgets->draw_home_in_data_widget(x, y,
                                                inSensorData.temperature_in, inSensorData.humidity_in,
                                                inSensorValid);
        meteo_widgets->draw_city_name_widget(MeteoWidgets::CITY_NAME_X, MeteoWidgets::CITY_NAME_Y, cityName);
      }
    }

    // Полная перерисовка после fillScreen OTA-виджета: сбрасываем кэш текущей
    // иконки/города до вычисления needRedraw, чтобы они гарантированно
    // перерисовались заново.
    if (forceFullRedraw)
      meteo_widgets->reset_current_weather_cache();

    // Определить, нужно ли перерисовать виджеты:
    // 1) Получены новые данные (meteoDataReceived) → отрисовать с valid=true
    // 2) Данные стали невалидными (переход prevMeteoValid → !meteoValid) → отрисовать с valid=false
    // 3) Восстановление экрана после OTA-виджета (forceFullRedraw) → по фактической валидности
    // 4) Изменилось состояние Kp или получены новые геомагнитные данные
    bool needRedraw = meteoDataReceived || (prevMeteoValid && !meteoValid) || forceFullRedraw ||
                      kpStateChanged || geomagReceived;

    if (needRedraw)
    {
      // Свежие данные → valid=true; при устаревании → false; при восстановлении
      // после OTA / обновлении Kp → по фактическому состоянию meteoValid
      bool validFlag = meteoDataReceived ? true
                                         : ((forceFullRedraw || kpStateChanged || geomagReceived) ? meteoValid : false);

      // Current weather widget
      if (haveMeteo[METEO_DATA_CURRENT])
      {
        OpenMeteoData &d = latestMeteo[METEO_DATA_CURRENT];
        // Городская надпись рисуется внутри tft_try_draw_current_widget после виджета.
        tft_try_draw_current_widget(meteo_widgets, d, validFlag, xTaskGetTickCount(), cityName, currentWidgetState);
      }
      else
      {
        currentWidgetState.retryPending = false;
      }

      // Forecast widgets (indices 1..3)
      for (int idx = 1; idx < _METEO_DATA_NUM_; ++idx)
      {
        if (haveMeteo[idx])
        {
          OpenMeteoData &d = latestMeteo[idx];
          int col = idx - 1;
          int x = MeteoWidgets::getWidgetForW() * col;
          int y = MeteoWidgets::getScreenHeight() - MeteoWidgets::getWidgetForH();

          // Определить отображаемую дату. Сегодняшняя дата вычисляется только
          // при успешной синхронизации времени, иначе используем дату из API
          char todayBuf[11] = {0};
          if (haveTime)
            snprintf(todayBuf, sizeof(todayBuf), "%02d-%02d-%04d", timeinfo.tm_mday, timeinfo.tm_mon + 1, timeinfo.tm_year + 1900);

          char dateDisplay[16];
          if (haveTime && d.date[0] && strcmp(d.date, todayBuf) == 0)
            strncpy(dateDisplay, "СЕГОДНЯ", sizeof(dateDisplay) - 1);
          else if (d.date[0])
            strncpy(dateDisplay, d.date, sizeof(dateDisplay) - 1);
          else if (haveTime)
            strncpy(dateDisplay, todayBuf, sizeof(dateDisplay) - 1);
          else
            strncpy(dateDisplay, "--", sizeof(dateDisplay) - 1);
          dateDisplay[sizeof(dateDisplay) - 1] = '\0';

          float kp = currentKpValue[idx];

          // Log heap state before forecast widget for debugging
          ESP_LOGI("HEAP", "Before forecast[%d]: Free: %u, largest block: %u, PSRAM free: %u",
                   idx,
                   heap_caps_get_free_size(MALLOC_CAP_DEFAULT),
                   heap_caps_get_largest_free_block(MALLOC_CAP_DEFAULT),
                   heap_caps_get_free_size(MALLOC_CAP_SPIRAM));

          meteo_widgets->draw_meteo_forecast_widget(x, y,
                                                    d.temperature_min,
                                                    d.temperature_max,
                                                    d.wind_speed,
                                                    static_cast<uint16_t>(d.wind_direction),
                                                    static_cast<uint16_t>(d.precipitation),
                                                    static_cast<uint8_t>(d.weather_code),
                                                    String(dateDisplay), kp, validFlag);
        }
      }
    }

    // Повторная попытка отрисовки текущего метео-виджета после ошибки
    // аллокации спрайтов: не чаще одного раза в 1000 мс, координаты прежние.
    if (!needRedraw && currentWidgetState.retryPending && haveMeteo[METEO_DATA_CURRENT])
    {
      OpenMeteoData &d = latestMeteo[METEO_DATA_CURRENT];
      tft_retry_draw_current_widget(meteo_widgets, d, meteoValid, xTaskGetTickCount(), cityName, currentWidgetState);
    }

    // Восстановление полного состояния экрана после OTA-виджета.
    // Порядок важен: блок выполняется ПОСЛЕ отрисовки метео-виджетов,
    // чтобы городская надпись (намеренно перекрывающая иконку погоды,
    // см. MeteoWidgets::CITY_NAME_*) осталась поверх неё.
    if (forceFullRedraw)
    {
      ESP_LOGI("TFT", "Restoring full screen state after OTA widget");

      // Домашние датчики (та же геометрия, что и при обработке очереди)
      const uint8_t padding = 6;
      const int x = 0;
      const int y = MeteoWidgets::getClockDigsH() + padding;
      meteo_widgets->draw_home_out_data_widget(x, y,
                                               outSensorData.temperature, static_cast<uint8_t>(outSensorData.humidity),
                                               outSensorValid);
      meteo_widgets->draw_home_in_data_widget(x, y,
                                              inSensorData.temperature_in, inSensorData.humidity_in,
                                              inSensorValid);

      // Иконка батареи: fillScreen удалил её с экрана — сбрасываем кэш
      // и перерисовываем, если данные наружного датчика есть
      meteo_widgets->reset_battery_cache();
      if (outSensorValid)
        meteo_widgets->draw_battery_level_widget(static_cast<uint8_t>(outSensorData.bat_charge));

      // Городской надзаголовок (пустое имя не рисуем — лишний прямоугольник)
      if (cityName.length() > 0)
        meteo_widgets->draw_city_name_widget(MeteoWidgets::CITY_NAME_X, MeteoWidgets::CITY_NAME_Y, cityName);

      forceFullRedraw = false;
    }

    // Обновить предыдущее состояние видимости/значения Kp
    for (int idx = 1; idx < _METEO_DATA_NUM_; ++idx)
    {
      prevKpVisible[idx] = currentKpVisible[idx];
      prevKpValue[idx] = currentKpValue[idx];
    }

    // Обновить предыдущее состояние valid
    prevMeteoValid = meteoValid;

    vTaskDelayUntil(&xLastWakeTime, 1000 / portTICK_PERIOD_MS); // задержка 1 секунда
  }
}
