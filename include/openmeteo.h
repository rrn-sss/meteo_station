#ifndef _OPENMETEO_H_
#define _OPENMETEO_H_

#include "common.h"
#include <stdint.h>
#include <stdbool.h>
#include <stddef.h>
#include <string.h>
#include <stdlib.h>
#include <stdio.h>

// индексы массива данных погоды
enum OpenMeteoDataIndex_t
{
  METEO_DATA_CURRENT = 0,                // текущее состояние погоды
  METEO_DATA_FORECAST_TODAY = 1,         // прогноз на сегодня
  METEO_DATA_FORECAST_TOMORROW = 2,      // прогноз на завтра
  METEO_DATA_FORECAST_AFTERTOMORROW = 3, // прогноз на послезавтра
  _METEO_DATA_NUM_ = 4                   // количество записей
};

// структура данных погоды (от сервиса Open-Meteo)
struct OpenMeteoData
{
  OpenMeteoDataIndex_t index;  // индекс записи (текущее состояние или прогноз на день)
  float temperature{0.0f};     // температура в  градусах Цельсия
  int pressure{0};             // давление в hPa
  int relative_humidity{0};    // влажность в %
  float temperature_max{0.0f}; // максимальная температура в  градусах Цельсия
  float temperature_min{0.0f}; // минимальная температура в  градусах Цельсия
  float precipitation{0.0f};   // осадки в мм
  float wind_speed{0.0f};      // скорость ветра в м/с
  int wind_direction{0};       // направление ветра в градусах
  int weather_code{0};         // WMO код погоды
  char date[11] = {0};         // дата в формате DD-MM-YYYY (10 chars + NUL)
};

// структура данных прогноза геомагнитной обстановки
constexpr int64_t kGeoMagneticMaxIssuedAgeSec = 36LL * 60 * 60;
constexpr uint32_t kGeoMagneticDisplayTimeoutMs = 30UL * 60 * 1000;
constexpr uint8_t kGeoMagneticMaxDays = 5;

struct GeoMagneticKpDay
{
  char date[11] = {0}; // локальная дата DD-MM-YYYY
  float kpmax = 0.0f;  // максимальный Kp за локальные сутки
  bool valid = false;
};

struct GeoMagneticKpMax
{
  float kpmax_today = 0.0f;     // максимальное значение индекса на сегодня (legacy)
  float kpmax_tomorrow = 0.0f;  // максимальное значение индекса на завтра (legacy)
  float kpmax_tomorrow2 = 0.0f; // максимальное значение индекса на послезавтра (legacy)
  GeoMagneticKpDay days[kGeoMagneticMaxDays];
  uint8_t day_count = 0;
  int64_t issued_utc = 0;
  bool has_issued = false;
};

namespace openmeteo_detail
{
static inline bool is_hspace(char c)
{
  return c == ' ' || c == '\t' || c == '\r';
}

static inline bool is_digit(char c)
{
  return c >= '0' && c <= '9';
}

static inline bool is_alpha(char c)
{
  return (c >= 'a' && c <= 'z') || (c >= 'A' && c <= 'Z');
}

static inline char to_lower(char c)
{
  return (c >= 'A' && c <= 'Z') ? static_cast<char>(c - 'A' + 'a') : c;
}

static inline bool is_finite_float(float v)
{
  return v == v && (v - v) == 0.0f;
}

static inline int64_t floor_div(int64_t a, int64_t b)
{
  int64_t q = a / b;
  const int64_t r = a % b;
  if (r != 0 && ((r < 0) != (b < 0)))
    --q;
  return q;
}

static inline bool is_leap_year(int y)
{
  return (y % 4 == 0 && y % 100 != 0) || (y % 400 == 0);
}

static inline int days_in_month(int y, int m)
{
  static const int kDays[12] = {31, 28, 31, 30, 31, 30, 31, 31, 30, 31, 30, 31};
  if (m < 1 || m > 12)
    return 0;
  if (m == 2 && is_leap_year(y))
    return 29;
  return kDays[m - 1];
}

// Days since 1970-01-01 (Howard Hinnant's algorithm).
static inline int64_t days_from_civil(int y, int m, int d)
{
  y -= (m <= 2) ? 1 : 0;
  const int era = (y >= 0 ? y : y - 399) / 400;
  const unsigned yoe = static_cast<unsigned>(y - era * 400);
  const unsigned doy = static_cast<unsigned>((153 * (m + (m > 2 ? -3 : 9)) + 2) / 5 + d - 1);
  const unsigned doe = yoe * 365 + yoe / 4 - yoe / 100 + doy;
  return static_cast<int64_t>(era) * 146097 + static_cast<int64_t>(doe) - 719468;
}

static inline void civil_from_days(int64_t z, int &y, int &m, int &d)
{
  z += 719468;
  const int64_t era = (z >= 0 ? z : z - 146096) / 146097;
  const unsigned doe = static_cast<unsigned>(z - era * 146097);
  const unsigned yoe = (doe - doe / 1460 + doe / 36524 - doe / 146096) / 365;
  const int64_t y0 = static_cast<int64_t>(yoe) + era * 400;
  const unsigned doy = doe - (365 * yoe + yoe / 4 - yoe / 100);
  const unsigned mp = (5 * doy + 2) / 153;
  d = static_cast<int>(doy - (153 * mp + 2) / 5 + 1);
  m = static_cast<int>(mp < 10 ? mp + 3 : mp - 9);
  y = static_cast<int>(y0 + (m <= 2 ? 1 : 0));
}

static inline int month_from_3chars(char c0, char c1, char c2)
{
  static const char *const kMonths[12] = {
      "jan", "feb", "mar", "apr", "may", "jun",
      "jul", "aug", "sep", "oct", "nov", "dec"};
  const char a = to_lower(c0);
  const char b = to_lower(c1);
  const char c = to_lower(c2);
  for (int i = 0; i < 12; ++i)
  {
    if (a == kMonths[i][0] && b == kMonths[i][1] && c == kMonths[i][2])
      return i + 1;
  }
  return 0;
}

static inline int month_from_ptr(const char *p)
{
  if (p == nullptr || p[0] == '\0' || !is_alpha(p[0]))
    return 0;
  if (p[1] == '\0' || !is_alpha(p[1]))
    return 0;
  if (p[2] == '\0' || !is_alpha(p[2]))
    return 0;
  return month_from_3chars(p[0], p[1], p[2]);
}

static inline bool parse_fixed_digits(const char *&p, int count, int &out)
{
  int v = 0;
  for (int i = 0; i < count; ++i)
  {
    if (!is_digit(p[i]))
      return false;
    v = v * 10 + (p[i] - '0');
  }
  p += count;
  out = v;
  return true;
}

static inline bool parse_day_ptr(const char *&p, int &out)
{
  if (!is_digit(p[0]))
    return false;
  int v = p[0] - '0';
  ++p;
  if (is_digit(p[0]))
  {
    v = v * 10 + (p[0] - '0');
    ++p;
  }
  if (is_digit(p[0]))
    return false;
  out = v;
  return true;
}

static inline bool skip_required_space(const char *&p)
{
  const char *start = p;
  while (is_hspace(*p))
    ++p;
  return p != start;
}

static inline bool read_next_line(const char *&cursor, const char *&s, const char *&e)
{
  if (cursor == nullptr || *cursor == '\0')
    return false;
  const char *ls = cursor;
  const char *nl = strchr(cursor, '\n');
  const char *le = nl ? nl : cursor + strlen(cursor);
  cursor = nl ? (nl + 1) : le;
  s = ls;
  e = le;
  while (s < e && is_hspace(*s))
    ++s;
  while (e > s && is_hspace(e[-1]))
    --e;
  return true;
}
static inline bool parse_forecast_dates_line(const char *s, const char *e, int months[3], int days[3])
{
  const char *p = s;
  for (int j = 0; j < 3; ++j)
  {
    while (p < e && is_hspace(*p))
      ++p;
    if (p >= e || e - p < 3)
      return false;
    const int m = month_from_3chars(p[0], p[1], p[2]);
    if (m == 0)
      return false;
    p += 3;
    const char *before = p;
    while (p < e && is_hspace(*p))
      ++p;
    if (p == before || p >= e)
      return false;
    if (!is_digit(*p))
      return false;
    int d = *p - '0';
    ++p;
    if (p < e && is_digit(*p))
    {
      d = d * 10 + (*p - '0');
      ++p;
    }
    if (p < e && is_digit(*p))
      return false;
    if (d < 1 || d > 31)
      return false;
    months[j] = m;
    days[j] = d;
    if (p < e && !is_hspace(*p))
      return false;
  }
  while (p < e && is_hspace(*p))
    ++p;
  return p == e;
}

static inline bool parse_kp_row_values(const char *s, const char *e, float out[3])
{
  const char *p = s;
  for (int k = 0; k < 3; ++k)
  {
    const char *before = p;
    while (p < e && is_hspace(*p))
      ++p;
    if (p == before || p >= e)
      return false;
    char *endptr = nullptr;
    const float v = strtof(p, &endptr);
    if (endptr == p || endptr > e)
      return false;
    if (!is_finite_float(v) || v < 0.0f || v > 9.0f)
      return false;
    out[k] = v;
    p = endptr;
  }
  while (p < e && is_hspace(*p))
    ++p;
  return p == e;
}

static inline void add_or_update_kp_day(GeoMagneticKpMax &parsed, int64_t local_day, float value)
{
  int y = 0, m = 0, d = 0;
  civil_from_days(local_day, y, m, d);
  char datebuf[11] = {0};
  snprintf(datebuf, sizeof(datebuf), "%02d-%02d-%04d", d, m, y);
  for (uint8_t k = 0; k < parsed.day_count && k < kGeoMagneticMaxDays; ++k)
  {
    if (parsed.days[k].valid && strcmp(parsed.days[k].date, datebuf) == 0)
    {
      if (value > parsed.days[k].kpmax)
        parsed.days[k].kpmax = value;
      return;
    }
  }
  if (parsed.day_count >= kGeoMagneticMaxDays)
    return;
  const uint8_t k = parsed.day_count;
  memcpy(parsed.days[k].date, datebuf, sizeof(parsed.days[k].date));
  parsed.days[k].kpmax = value;
  parsed.days[k].valid = true;
  parsed.day_count++;
}
} // namespace openmeteo_detail

/**
 * @brief Разобрать NOAA 3-day geomagnetic Kp forecast.
 *
 * Чистая inline-функция: зависит только от C stdlib и структур заголовка.
 * При ошибке result сбрасывается в пустое состояние.
 */
inline bool parseMaxKpForecast(const char *txt, long gmt_offset_sec, GeoMagneticKpMax &result)
{
  result = GeoMagneticKpMax{};
  if (txt == nullptr)
    return false;

  using namespace openmeteo_detail;
  GeoMagneticKpMax parsed{};

  // :Issued: YYYY Mon DD HHMM UTC
  const char *issued = strstr(txt, ":Issued:");
  if (issued == nullptr)
    return false;
  const char *p = issued + 8;
  if (!skip_required_space(p))
    return false;
  int issued_year = 0;
  if (!parse_fixed_digits(p, 4, issued_year) || issued_year < 1 || issued_year > 9999)
    return false;
  if (!skip_required_space(p))
    return false;
  const int issued_month = month_from_ptr(p);
  if (issued_month == 0)
    return false;
  p += 3;
  if (!skip_required_space(p))
    return false;
  int issued_day = 0;
  if (!parse_day_ptr(p, issued_day))
    return false;
  if (issued_day < 1 || issued_day > days_in_month(issued_year, issued_month))
    return false;
  if (!skip_required_space(p))
    return false;
  int hhmm = 0;
  if (!parse_fixed_digits(p, 4, hhmm))
    return false;
  const int issued_hh = hhmm / 100;
  const int issued_mm = hhmm % 100;
  if (issued_hh < 0 || issued_hh > 23 || issued_mm < 0 || issued_mm > 59)
    return false;
  if (!skip_required_space(p))
    return false;
  if (strncmp(p, "UTC", 3) != 0)
    return false;
  p += 3;
  if (is_alpha(*p) || is_digit(*p))
    return false;

  const int64_t issued_days = days_from_civil(issued_year, issued_month, issued_day);
  parsed.issued_utc = issued_days * 86400LL + static_cast<int64_t>(issued_hh) * 3600LL + static_cast<int64_t>(issued_mm) * 60LL;
  parsed.has_issued = true;

  const char *title = strstr(txt, "NOAA Kp index forecast");
  if (title == nullptr)
    return false;
  const char *cursor = title;
  while (*cursor != '\0' && *cursor != '\n')
    ++cursor;
  if (*cursor == '\n')
    ++cursor;

  int f_months[3] = {0, 0, 0};
  int f_days[3] = {0, 0, 0};
  bool have_header = false;
  const char *s = nullptr;
  const char *e = nullptr;
  while (read_next_line(cursor, s, e))
  {
    if (s == e)
      continue;
    if (parse_forecast_dates_line(s, e, f_months, f_days))
    {
      have_header = true;
      break;
    }
  }
  if (!have_header)
    return false;

  int64_t date_days[3] = {0, 0, 0};
  for (int j = 0; j < 3; ++j)
  {
    int fy = issued_year;
    int64_t cand = days_from_civil(fy, f_months[j], f_days[j]);
    if (issued_days - cand > 180)
    {
      ++fy;
      if (fy > 9999)
        return false;
      cand = days_from_civil(fy, f_months[j], f_days[j]);
    }
    if (f_days[j] < 1 || f_days[j] > days_in_month(fy, f_months[j]))
      return false;
    date_days[j] = cand;
  }

  float values[8][3];
  for (int i = 0; i < 8; ++i)
  {
    bool got = false;
    while (read_next_line(cursor, s, e))
    {
      if (s == e)
        continue;
      got = true;
      break;
    }
    if (!got)
      return false;
    const int start_hour = i * 3;
    const int end_hour = (start_hour + 3) % 24;
    char label[8] = {0};
    snprintf(label, sizeof(label), "%02d-%02dUT", start_hour, end_hour);
    const size_t label_len = strlen(label);
    if (e - s < static_cast<ptrdiff_t>(label_len) || strncmp(s, label, label_len) != 0)
      return false;
    if (!parse_kp_row_values(s + label_len, e, values[i]))
      return false;
  }

  for (int j = 0; j < 3; ++j)
  {
    const int64_t utc_day_start = date_days[j] * 86400LL;
    for (int i = 0; i < 8; ++i)
    {
      const int64_t start_utc = utc_day_start + static_cast<int64_t>(i * 3) * 3600LL;
      const int64_t end_utc = start_utc + 3LL * 3600LL;
      const int64_t local_start = start_utc + static_cast<int64_t>(gmt_offset_sec);
      const int64_t local_end = end_utc + static_cast<int64_t>(gmt_offset_sec);
      const int64_t first_day = floor_div(local_start, 86400LL);
      const int64_t last_day = floor_div(local_end - 1LL, 86400LL);
      for (int64_t local_day = first_day; local_day <= last_day; ++local_day)
        add_or_update_kp_day(parsed, local_day, values[i][j]);
    }
  }

  result = parsed;
  return true;
}

inline bool isGeoMagneticKpFresh(const GeoMagneticKpMax &kp, int64_t now_utc)
{
  if (!kp.has_issued)
    return false;
  if (now_utc < kp.issued_utc)
    return false;
  return (now_utc - kp.issued_utc) <= kGeoMagneticMaxIssuedAgeSec;
}

inline const GeoMagneticKpDay *findGeoMagneticKpForDate(const GeoMagneticKpMax &kp, const char *date_ddmmyyyy)
{
  if (date_ddmmyyyy == nullptr)
    return nullptr;
  for (uint8_t i = 0; i < kp.day_count && i < kGeoMagneticMaxDays; ++i)
  {
    if (kp.days[i].valid && strcmp(kp.days[i].date, date_ddmmyyyy) == 0)
      return &kp.days[i];
  }
  return nullptr;
}

inline bool isGeoMagneticKpDisplayable(bool have_data, bool have_time, int64_t now_utc,
                                      uint32_t now_tick, uint32_t last_success_tick,
                                      const GeoMagneticKpMax &kp)
{
  if (!have_data || !have_time || now_utc < 1577836800LL)
    return false;
  if (!isGeoMagneticKpFresh(kp, now_utc))
    return false;
  const uint32_t elapsed = now_tick - last_success_tick; // unsigned wrap-safe, tick 0 valid when have_data
  return elapsed < kGeoMagneticDisplayTimeoutMs;
}

/**
 * @brief Класс обработчик метео-информации от сервиса Open-Meteo
 *
 * Выполняет HTTP GET запросы к Open-Meteo, парсит ответ и отправляет
 * подготовленные данные в очередь одной из задач проекта.
 */
class OpenMeteo
{
public:
  /**
   * @brief Конструктор OpenMeteo скрыт (используйте createInstance)
   */

  // Public constructor/destructor
  OpenMeteo(const String &latitude, const String &longitude, ProjectTasks_t send_to, QueueHandle_t (&queue_array_ref)[_PROTASK_NUM_]);
  ~OpenMeteo();

  /**
   * @brief Выполнить получение и обработку метео-данных
   *
   * Делает HTTP GET запрос, парсит JSON и формирует массив `OpenMeteoData`.
   * Затем помещает указатель на массив в очередь задачи `task_to_send`.
   *
   * @return true при успешной отправке данных в очередь, иначе false.
   */
  bool process_meteo_data();

  /**
   * @brief Выполнить получение и обработку геомагнитных данных
   *
   * Делает HTTP GET запрос, парсит TXT и формирует массив `GeoMagneticData`.
   * Затем помещает указатель на массив в очередь задачи `task_to_send`.
   *
   * @return true при успешной отправке данных в очередь, иначе false.
   */
  bool process_geomagnetic_data();

  /**
   * @brief Обновить конфигурацию координат для запросов
   *
   * Заменяет внутренние строки `lat` и `lon` на новые значения.
   *
   * @param latitude Новая широта.
   * @param longitude Новая долгота.
   */
  void set_config(const String &latitude, const String &longitude);

  /**
   * @brief Установить смещение часового пояса в секундах (для локальных дат Kp)
   */
  void set_gmt_offset_sec(long offset_sec);

  /**
   * @brief Получить наименование ближайшего населённого пункта (город/посёлок) для заданных координат
   *
   * Выполняет HTTP GET запрос к сервису обратного геокодирования (Nominatim OpenStreetMap)
   * с параметром `accept-language=ru` и парсит ответ JSON, возвращая наименование на русском языке
   * если оно присутствует в ответе.
   *
   * @param latitude широта в градусах (например 55.7558)
   * @param longitude долгота в градусах (например 37.6173)
   * @return `String` с названием населённого пункта на русском или пустая строка при ошибке
   */
  String getNearestCityName(double latitude, double longitude);

private:
  // запрет копирования/перемещения
  OpenMeteo(const OpenMeteo &) = delete;
  OpenMeteo &operator=(const OpenMeteo &) = delete;
  OpenMeteo(OpenMeteo &&) = delete;
  OpenMeteo &operator=(OpenMeteo &&) = delete;

  // Конструктор публичный
  // OpenMeteo(const String &latitude, const String &longitude, ProjectTasks_t send_to, QueueHandle_t (&queue_array_ref)[_PROTASK_NUM_]);
  /** @brief Широта (latitude) для запросов Open-Meteo */
  String lat;

  /** @brief Долгота (longitude) для запросов Open-Meteo */
  String lon;

  /** @brief К какому таску (индексу очереди) отправлять данные */
  ProjectTasks_t task_to_send;

  /** @brief Смещение часового пояса в секундах */
  long gmt_offset_sec = 3 * 60 * 60;

  /** @brief Ссылка на массив очередей, в которые будут отправляться элементы с метео-данными */
  QueueHandle_t (&xQueues)[_PROTASK_NUM_];
};

#endif // _OPENMETEO_H_