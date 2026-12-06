#pragma once

// Kamstrup KMP over the optical (IR) eye, for ESP32 (ESP-IDF).
// Uses the IDF UART driver directly so the IR pins can be searched and changed at runtime.

#include "esphome/core/component.h"
#include "esphome/core/preferences.h"
#include "esphome/components/sensor/sensor.h"
#include "esphome/components/text_sensor/text_sensor.h"

#include "esphome/components/time/real_time_clock.h"
#include "esphome/components/ota/ota_backend_factory.h"

#include <deque>
#include <mutex>
#include <string>
#include <vector>

namespace esphome::kmp_gateway {

struct RegisterSensor {
  uint16_t reg;
  std::string key;      // MQTT topic suffix, e.g. "volume"
  bool monotonic;       // counters: never accept 0 or a value lower than the last good one
  sensor::Sensor *sensor;
  std::string label;    // shown in the web UI
  std::string unit;
  bool has_value{false};
  double last{0};
  std::string last_text;
};

struct KmpRequest {
  uint8_t cid;                 // 0x01 GetType, 0x02 GetSerialNo, 0x10 GetRegister
  std::vector<uint16_t> regs;  // only for GetRegister
};

enum class Job : uint8_t { NONE, READ, INFO, SCAN, SEARCH };

class KmpGateway : public Component {
 public:
  void setup() override;
  void loop() override;
  void dump_config() override;
  float get_setup_priority() const override { return setup_priority::AFTER_WIFI; }

  // configuration (from YAML)
  void set_default_pins(int tx, int rx) {
    this->tx_pin_ = tx;
    this->rx_pin_ = rx;
  }
  void set_baud_rate(uint32_t b) { this->baud_ = b; }
  void set_uart_num(int n) { this->uart_num_ = n; }
  void set_mqtt_root(const std::string &r) { this->mqtt_root_ = r; }
  void set_mqtt_defaults(const std::string &host, uint16_t port, const std::string &user) {
    this->def_host_ = host;
    this->def_port_ = port;
    this->def_user_ = user;
  }
  void add_candidate_tx(int p) { this->cand_tx_.push_back(p); }
  void add_candidate_rx(int p) { this->cand_rx_.push_back(p); }
  void add_register(uint16_t reg, const std::string &key, bool monotonic, sensor::Sensor *s, const std::string &label,
                    const std::string &unit) {
    RegisterSensor r{reg, key, monotonic, s};
    r.label = label;
    r.unit = unit;
    this->registers_.push_back(r);
  }
  void set_time(time::RealTimeClock *t) { this->clock_ = t; }
  void set_version(const std::string &v) { this->version_ = v; }
  void set_default_password(const std::string &p) { this->default_password_ = p; }
  void set_default_interval(uint32_t s) { this->interval_ms_ = s * 1000; }
  void set_status_text(text_sensor::TextSensor *t) { this->status_text_ = t; }
  void set_pins_text(text_sensor::TextSensor *t) { this->pins_text_ = t; }
  void set_meter_text(text_sensor::TextSensor *t) { this->meter_text_ = t; }
  void set_scan_text(text_sensor::TextSensor *t) { this->scan_text_ = t; }
  void set_reads_ok_sensor(sensor::Sensor *s) { this->reads_ok_sensor_ = s; }
  void set_reads_failed_sensor(sensor::Sensor *s) { this->reads_failed_sensor_ = s; }
  void set_glitches_sensor(sensor::Sensor *s) { this->glitches_sensor_ = s; }

  // runtime actions (from buttons / numbers)
  void set_interval_s(uint32_t s);
  void read_now();
  void start_pin_search();
  void start_scan(uint16_t first = 1, uint16_t last = 1200);
  void forget_pins();
  bool pins_known() const { return this->tx_pin_ >= 0 && this->rx_pin_ >= 0; }

  // ---- web UI (called from the HTTP server task; everything below is mutex protected) ----
  std::string web_state_json();
  std::string web_settings_json();
  std::string web_read_json();  // public REST API (/kamst-ir/api/read)
  bool web_save_mqtt(const std::string &host, const std::string &port, const std::string &user,
                     const std::string &pass, const std::string &root, bool discovery, std::string &err);
  bool web_save_ntp(const std::string &server, std::string &err);
  bool web_save_wifi(const std::string &ssid, const std::string &pass, bool use_static, const std::string &ip,
                     const std::string &gw, const std::string &mask, const std::string &dns1,
                     const std::string &dns2, std::string &err);
  // firmware upload (called from the httpd task)
  bool ota_begin(size_t total);
  bool ota_write(uint8_t *data, size_t len);
  bool ota_end();
  void ota_abort();
  bool web_check_password(const std::string &pw);
  std::string web_new_session();
  bool web_session_ok(const std::string &cookie_header);
  void web_end_session(const std::string &cookie_header);
  bool web_change_password(const std::string &old_pw, const std::string &new_pw, const std::string &cookie_header,
                           std::string &err);
  void web_request(const std::string &action, uint32_t value = 0);
  uint32_t web_lockout_left_s();

 protected:
  // uart
  bool uart_open_(int tx, int rx, uint32_t baud);
  void uart_release_pins_();
  // protocol
  void send_request_(const KmpRequest &req);
  bool poll_response_();  // true when a complete frame (or timeout) was handled
  void handle_frame_(const uint8_t *msg, size_t len);
  void handle_timeout_();
  static uint16_t crc16_(const uint8_t *d, size_t n);
  static const char *unit_str_(uint8_t u);
  // jobs
  void start_job_(Job j);
  void finish_job_();
  void next_search_pair_();
  void set_status_(const std::string &s);
  void publish_mqtt_(const std::string &key, const std::string &payload, bool retain = true);
  void republish_all_();
  void save_pins_();

  int uart_num_{2};
  bool uart_ready_{false};
  int tx_pin_{-1}, rx_pin_{-1};
  int open_tx_{-1}, open_rx_{-1};
  uint32_t baud_{1200};
  uint32_t cur_baud_{1200};  // baud the port is open with right now
  bool multi_suspect_{false};
  std::string mqtt_prefix_{"kamstir/reading/"};  // = mqtt_root_ + "/reading/"
  std::string mqtt_root_{"kamstir"};
  std::vector<int> cand_tx_, cand_rx_;
  std::vector<RegisterSensor> registers_;

  text_sensor::TextSensor *status_text_{nullptr}, *pins_text_{nullptr}, *meter_text_{nullptr},
      *scan_text_{nullptr};
  sensor::Sensor *reads_ok_sensor_{nullptr}, *reads_failed_sensor_{nullptr}, *glitches_sensor_{nullptr};

  // scheduling
  uint32_t interval_ms_{900000};
  uint32_t last_read_start_{0};
  bool first_read_done_{false};
  uint32_t boot_ms_{0};

  // job state
  Job job_{Job::NONE};
  std::deque<KmpRequest> queue_;
  bool waiting_{false};
  KmpRequest current_;
  uint32_t deadline_{0};
  uint32_t next_send_at_{0};
  std::vector<uint8_t> rx_;
  bool in_frame_{false};
  bool job_got_answer_{false};
  bool multi_ok_{true};       // meter accepts several registers per request
  bool read_pending_{false};
  bool info_done_{false};
  bool auto_search_done_{false};
  // suspicious jump guard (per register index)
  std::vector<double> suspect_;

  // counters
  uint32_t reads_ok_{0}, reads_failed_{0}, glitches_{0}, fail_streak_{0};

  // scan
  std::string scan_result_;
  uint16_t scan_found_{0};

  // search
  size_t search_tx_idx_{0}, search_rx_idx_{0};
  uint8_t search_baud_idx_{0};

  // mqtt reconnect tracking
  bool mqtt_was_connected_{false};

  ESPPreferenceObject pref_;

  // web UI
  void build_state_json_();
  void web_setup_();
  void load_password_();
  void hash_password_(const std::string &pw, const uint8_t *salt, uint8_t *out) const;
  void process_web_requests_();
  void update_today_(double volume);
  std::mutex web_mutex_;
  std::string state_json_;
  uint32_t state_built_at_{0};
  std::vector<std::string> sessions_;
  bool save_sessions_pending_{false};
  ESPPreferenceObject sess_pref_;
  void load_sessions_();
  void save_sessions_();
  uint8_t pw_salt_[16]{};
  uint8_t pw_hash_[32]{};
  uint8_t login_failures_{0};
  uint32_t lockout_until_{0};
  std::deque<std::pair<std::string, uint32_t>> web_requests_;
  bool save_password_pending_{false};
  std::string default_password_;
  std::string version_;
  time::RealTimeClock *clock_{nullptr};
  uint32_t last_ok_ms_{0};
  bool has_last_ok_{false};
  ESPPreferenceObject pw_pref_, settings_pref_, day_pref_, hist_pref_;
  uint32_t day_key_{0};
  double day_start_{NAN};
  double last_volume_{NAN};
  bool has_alarm_bits_{false};
  uint32_t alarm_bits_{0};
  std::string active_alarms_code_() const;
  std::string active_alarms_da_() const;

  struct HistPrefs {
    uint32_t magic;
    uint32_t cur_hour_key;
    double hour_start_vol;
    uint32_t hour_keys[24];
    uint16_t hour_liters[24];
    uint32_t day_keys[7];
    uint32_t day_liters[7];
  } __attribute__((packed));
  HistPrefs hist_{};
  void load_history_();
  void save_history_();
  bool record_hour_liters_(uint32_t hkey, uint16_t liters);
  bool record_day_liters_(uint32_t dkey, uint32_t liters);

  // network / mqtt settings (kmp_settings.cpp)
  struct NetPrefs {
    uint32_t magic;
    char host[64];
    uint16_t port;
    char user[64];
    char pass[64];
    char root[48];
    uint8_t discovery;
    uint8_t use_static;
    uint32_t ip, gw, mask, dns1, dns2;  // network byte order (lwIP)
    char ntp[64];                       // own NTP server ("" = built-in pool servers)
  } __attribute__((packed));
  void load_net_prefs_();
  void save_net_prefs_();
  void apply_mqtt_settings_();
  void network_loop_();
  void apply_static_ip_();
  void publish_gateway_info_();
  void publish_discovery_();
  std::string gw_topic_(const char *leaf) const { return this->mqtt_root_ + "/smart_gateways/" + leaf; }
  NetPrefs net_{};
  void build_settings_json_();
  std::string settings_json_, read_json_;
  bool net_loaded_{false};
  ESPPreferenceObject net_pref_;
  std::string def_host_, def_user_;
  uint16_t def_port_{1883};
  bool save_net_pending_{false};
  bool static_applied_{false};
  bool static_given_up_{false};
  uint32_t static_applied_at_{0};
  bool startup_sent_{false};
  bool ntp_applied_{false};
  // paced MQTT outbox (the ESPHome MQTT queue drops messages when many arrive at once)
  struct OutMsg {
    std::string topic, payload;
  };
  std::deque<OutMsg> mqtt_out_;
  uint32_t mqtt_out_last_{0};
  uint8_t mqtt_out_fail_{0};
  void out_(const std::string &topic, const std::string &payload) { this->mqtt_out_.push_back({topic, payload}); }
  uint32_t last_rssi_pub_{0};
  uint32_t mqtt_disconnects_{0};
  bool wifi_save_pending_{false};
  std::string wifi_new_ssid_, wifi_new_pass_;
  // firmware upload
  ota::OTABackendPtr ota_backend_;
  size_t ota_written_{0};
  bool ota_ok_{false};
};

}  // namespace esphome::kmp_gateway
