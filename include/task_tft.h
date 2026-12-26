#ifndef _TASK_TFT_H_
#define _TASK_TFT_H_

#include "tasks_common.h"

#ifdef __cplusplus
extern "C" {
#endif

void task_tft_exec(void *pvParameters);

#ifdef __cplusplus
}

inline bool tft_tick_elapsed(TickType_t now, TickType_t since, TickType_t interval)
{
  return static_cast<TickType_t>(now - since) >= interval;
}

#include "meteowidgets.h"
#include "openmeteo.h"

struct TftCurrentWidgetState
{
  bool retryPending = false;
  TickType_t lastAttemptTick = 0;
  bool retryValidFlag = false;
};

template <typename WidgetT>
inline bool tft_try_draw_current_widget(WidgetT *widgets, const OpenMeteoData &d,
                                        bool validFlag, TickType_t now,
                                        const String &cityName, TftCurrentWidgetState &state)
{
  if (!widgets)
    return false;
  if (state.retryPending && !tft_tick_elapsed(now, state.lastAttemptTick, pdMS_TO_TICKS(1000)))
  {
    // Пауза после неудачной попытки: текущий виджет не рисуем, но городская надпись рисуется как раньше.
    widgets->draw_city_name_widget(MeteoWidgets::CITY_NAME_X, MeteoWidgets::CITY_NAME_Y, cityName);
    state.retryValidFlag = validFlag;
    return false;
  }
  const bool drawn = widgets->draw_meteo_current_widget(
      MeteoWidgets::getScreenWidth() - MeteoWidgets::getWidgetCurW(),
      MeteoWidgets::METEO_CURRENT_Y,
      d.temperature,
      static_cast<uint8_t>(d.relative_humidity),
      d.wind_speed,
      static_cast<uint16_t>(d.wind_direction),
      static_cast<uint8_t>(d.weather_code),
      validFlag);
  if (drawn)
  {
    state.retryPending = false;
  }
  else
  {
    state.retryPending = true;
    state.lastAttemptTick = now;
    state.retryValidFlag = validFlag;
  }
  // Городская надпись рисуется после виджета/фона иконки, чтобы остаться поверх.
  widgets->draw_city_name_widget(MeteoWidgets::CITY_NAME_X, MeteoWidgets::CITY_NAME_Y, cityName);
  return drawn;
}

template <typename WidgetT>
inline bool tft_retry_draw_current_widget(WidgetT *widgets, const OpenMeteoData &d,
                                          bool meteoValid, TickType_t now,
                                          const String &cityName, TftCurrentWidgetState &state)
{
  return tft_try_draw_current_widget(widgets, d, meteoValid, now, cityName, state);
}
#endif

#endif // _TASK_TFT_H_
