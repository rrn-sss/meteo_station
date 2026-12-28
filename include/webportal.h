#ifndef _WEBPORTAL_H_
#define _WEBPORTAL_H_
#include "common.h"
#include <WiFiManager.h> //https://github.com/tzapu/WiFiManager
#include <functional>

class WebConfig
{
public:
  WebConfig(WiFiManager &wm_ref);

public:
  enum class ApPortalResult : uint8_t { START_FAILED = 0, ACK_FAILED = 1, COMPLETED = 2 };

  void process_autoconnect_or_config(bool f_on_demand);
  ApPortalResult startApPortal(const std::function<bool()> &onApStarted);
  static bool get_config(PrjCfgData &cfg);
  bool set_config(const PrjCfgData &cfg);

  String getWiFiSSID();
  String getWiFiPass();

private:
  void apply_custom_ui();
  void load_params_from_config(const PrjCfgData &cfg);
  void read_params_into_config(PrjCfgData &cfg);

  WiFiManager &wm;
  int timeout = 600; // время выполнения в секундах
  WiFiManagerParameter custom_mqtt_server;
  WiFiManagerParameter custom_mqtt_port;
  WiFiManagerParameter custom_mqtt_user;
  WiFiManagerParameter custom_mqtt_pass;
  WiFiManagerParameter custom_mqtt_prefix;
  // WiFiManagerParameter custom_bot_token; // (не используется, но оставлено для удобства будущих расширений)
  // WiFiManagerParameter custom_bot_chat_id; // (не используется, но оставлено для удобства будущих расширений)
  WiFiManagerParameter custom_lat;
  WiFiManagerParameter custom_long;
  WiFiManagerParameter custom_gmt_offset;
  WiFiManagerParameter custom_ota_url;
};

#endif // _WEBPORTAL_H_