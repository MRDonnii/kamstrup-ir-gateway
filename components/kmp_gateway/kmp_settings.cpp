// Runtime settings for the Kamstrup IR gateway: MQTT server/login/topic root, Home Assistant
// discovery, WiFi network with optional static IP, gateway info topics and firmware upload.
// Everything is stored in flash (preferences) and survives reboots; "factory reset" clears it.

#include "kmp_gateway.h"

#include "esphome/core/application.h"
#include "esphome/core/hal.h"
#include "esphome/core/helpers.h"
#include "esphome/core/alloc_helpers.h"
#include "esphome/core/log.h"
#include "esphome/components/wifi/wifi_component.h"
#ifdef USE_MQTT
#include "esphome/components/mqtt/mqtt_client.h"
#endif

#include <esp_netif.h>
#include <esp_sntp.h>
#include <lwip/ip4_addr.h>

#include <cctype>
#include <cmath>
#include <cstdio>
#include <cstring>

namespace esphome::kmp_gateway {

static const char *const TAG = "kmp_net";
static const uint32_t NET_MAGIC = 0x4B4D4E33;  // "KMN3"
static const uint32_t STATIC_IP_GIVE_UP_MS = 5 * 60 * 1000;

std::string json_escape(const std::string &s);

static std::string ip_str(uint32_t v) {
  if (v == 0)
    return "";
  const uint8_t *b = reinterpret_cast<const uint8_t *>(&v);
  char o[16];
  snprintf(o, sizeof(o), "%u.%u.%u.%u", b[0], b[1], b[2], b[3]);
  return o;
}

// "" -> 0 (ok), invalid -> false
static bool parse_ip(const std::string &s, uint32_t &out) {
  out = 0;
  if (s.empty())
    return true;
  ip4_addr_t a;
  if (!ip4addr_aton(s.c_str(), &a))
    return false;
  out = a.addr;
  return true;
}

static void copy_str(char *dst, size_t n, const std::string &src) {
  memset(dst, 0, n);
  strncpy(dst, src.c_str(), n - 1);
}

static std::string mac_topic_str() {
  std::string m = get_mac_address();  // aabbccddeeff
  std::string o;
  for (size_t i = 0; i < m.size(); i += 2) {
    if (i)
      o += '_';
    o += m.substr(i, 2);
  }
  for (auto &c : o)
    c = toupper(c);
  return o;
}

static std::string current_ip() {
  if (wifi::global_wifi_component == nullptr)
    return "";
  auto ips = wifi::global_wifi_component->wifi_sta_ip_addresses();
  if (ips.empty())
    return "";
  char buf[network::IP_ADDRESS_BUFFER_SIZE];
  return ips[0].str_to(buf);
}

// ------------------------------------------------------------------ prefs

void KmpGateway::load_net_prefs_() {
  this->net_pref_ = global_preferences->make_preference<NetPrefs>(0x6B6D706EUL, true);  // "kmpn"
  NetPrefs p{};
  if (this->net_pref_.load(&p) && p.magic == NET_MAGIC) {
    p.host[sizeof(p.host) - 1] = 0;
    p.user[sizeof(p.user) - 1] = 0;
    p.pass[sizeof(p.pass) - 1] = 0;
    p.root[sizeof(p.root) - 1] = 0;
    p.ntp[sizeof(p.ntp) - 1] = 0;
    this->net_ = p;
    ESP_LOGI(TAG, "Settings from flash: MQTT %s:%u root '%s'%s", p.host, p.port, p.root,
             p.use_static ? ", static IP" : "");
  } else {
    NetPrefs d{};
    d.magic = NET_MAGIC;
    copy_str(d.host, sizeof(d.host), this->def_host_);
    d.port = this->def_port_;
    copy_str(d.user, sizeof(d.user), this->def_user_);
    copy_str(d.root, sizeof(d.root), this->mqtt_root_);
    this->net_ = d;
  }
  this->net_loaded_ = true;
}

void KmpGateway::save_net_prefs_() {
  NetPrefs p;
  {
    std::lock_guard<std::mutex> lock(this->web_mutex_);
    p = this->net_;
  }
  this->net_pref_.save(&p);
  global_preferences->sync();
  ESP_LOGI(TAG, "Settings saved");
}

void KmpGateway::apply_mqtt_settings_() {
  this->mqtt_root_ = this->net_.root[0] ? this->net_.root : "kamstir";
  this->mqtt_prefix_ = this->mqtt_root_ + "/reading/";
#ifdef USE_MQTT
  auto *m = mqtt::global_mqtt_client;
  if (m == nullptr)
    return;
  if (this->net_.host[0])
    m->set_broker_address(this->net_.host);
  if (this->net_.port)
    m->set_broker_port(this->net_.port);
  m->set_username(this->net_.user);
  if (this->net_.pass[0])
    m->set_password(this->net_.pass);
  m->set_topic_prefix(this->mqtt_root_ + "/esphome");
  m->set_birth_message(mqtt::MQTTMessage{this->gw_topic_("status"), "online", 0, true});
  m->set_last_will(mqtt::MQTTMessage{this->gw_topic_("status"), "offline", 1, true});
#endif
}

// ------------------------------------------------------------------ web API (httpd task)

bool KmpGateway::web_save_mqtt(const std::string &host, const std::string &port, const std::string &user,
                               const std::string &pass, const std::string &root, bool discovery, std::string &err) {
  if (host.empty() || host.size() >= sizeof(this->net_.host)) {
    err = "Skriv MQTT-serverens navn eller IP";
    return false;
  }
  long pn = strtol(port.c_str(), nullptr, 10);
  if (pn < 1 || pn > 65535) {
    err = "Porten skal være 1–65535";
    return false;
  }
  if (user.size() >= sizeof(this->net_.user) || pass.size() >= sizeof(this->net_.pass)) {
    err = "Brugernavn eller kode er for lang";
    return false;
  }
  std::string r = root;
  while (!r.empty() && r.back() == '/')
    r.pop_back();
  if (r.empty() || r.size() >= sizeof(this->net_.root) || r.find_first_of("#+ ") != std::string::npos) {
    err = "Emne-præfikset må ikke være tomt eller indeholde mellemrum, # eller +";
    return false;
  }
  {
    std::lock_guard<std::mutex> lock(this->web_mutex_);
    copy_str(this->net_.host, sizeof(this->net_.host), host);
    this->net_.port = (uint16_t) pn;
    copy_str(this->net_.user, sizeof(this->net_.user), user);
    if (!pass.empty())  // empty = keep the current password
      copy_str(this->net_.pass, sizeof(this->net_.pass), pass);
    copy_str(this->net_.root, sizeof(this->net_.root), r);
    this->net_.discovery = discovery ? 1 : 0;
    this->save_net_pending_ = true;
  }
  this->web_request("restart");
  return true;
}

bool KmpGateway::web_save_wifi(const std::string &ssid, const std::string &pass, bool use_static,
                               const std::string &ip, const std::string &gw, const std::string &mask,
                               const std::string &dns1, const std::string &dns2, std::string &err) {
  if (ssid.size() > 32) {
    err = "Netværksnavnet er for langt (højst 32 tegn)";
    return false;
  }
  if (!pass.empty() && (pass.size() < 8 || pass.size() > 63)) {
    err = "WiFi-koden skal være 8–63 tegn";
    return false;
  }
  uint32_t a_ip, a_gw, a_mask, a_d1, a_d2;
  if (!parse_ip(ip, a_ip) || !parse_ip(gw, a_gw) || !parse_ip(mask, a_mask) || !parse_ip(dns1, a_d1) ||
      !parse_ip(dns2, a_d2)) {
    err = "En af IP-adresserne er ikke gyldig";
    return false;
  }
  if (use_static && (a_ip == 0 || a_gw == 0 || a_mask == 0)) {
    err = "Fast IP kræver IP-adresse, gateway og netmaske";
    return false;
  }
  {
    std::lock_guard<std::mutex> lock(this->web_mutex_);
    this->net_.use_static = use_static ? 1 : 0;
    this->net_.ip = a_ip;
    this->net_.gw = a_gw;
    this->net_.mask = a_mask;
    this->net_.dns1 = a_d1;
    this->net_.dns2 = a_d2;
    this->save_net_pending_ = true;
    if (!ssid.empty()) {
      this->wifi_new_ssid_ = ssid;
      this->wifi_new_pass_ = pass;
      this->wifi_save_pending_ = true;
    }
  }
  this->web_request("restart");
  return true;
}

bool KmpGateway::web_save_ntp(const std::string &server, std::string &err) {
  if (server.size() >= sizeof(this->net_.ntp) || server.find(' ') != std::string::npos) {
    err = "Ugyldigt servernavn";
    return false;
  }
  {
    std::lock_guard<std::mutex> lock(this->web_mutex_);
    copy_str(this->net_.ntp, sizeof(this->net_.ntp), server);
    this->save_net_pending_ = true;
  }
  this->web_request("restart");
  return true;
}

std::string KmpGateway::web_settings_json() {
  std::lock_guard<std::mutex> lock(this->web_mutex_);
  return this->settings_json_;
}

std::string KmpGateway::web_read_json() {
  std::lock_guard<std::mutex> lock(this->web_mutex_);
  return this->read_json_;
}

// built in the main loop once a second (wifi/mqtt state is not thread safe)
void KmpGateway::build_settings_json_() {
  NetPrefs n;
  {
    std::lock_guard<std::mutex> lock(this->web_mutex_);
    n = this->net_;
  }
  bool mc = false;
#ifdef USE_MQTT
  mc = mqtt::global_mqtt_client != nullptr && mqtt::global_mqtt_client->is_connected();
#endif
  std::string ssid;
  int rssi = 0;
  if (wifi::global_wifi_component != nullptr) {
    char buf[wifi::SSID_BUFFER_SIZE];
    const char *s = wifi::global_wifi_component->wifi_ssid_to(std::span<char, wifi::SSID_BUFFER_SIZE>(buf));
    ssid = s != nullptr ? s : "";
    rssi = (int) wifi::global_wifi_component->wifi_rssi();
  }
  char b[96];
  std::string j = "{\"mqtt\":{\"host\":\"" + json_escape(n.host) + "\",";
  snprintf(b, sizeof(b), "\"port\":%u,", (unsigned) n.port);
  j += b;
  j += "\"user\":\"" + json_escape(n.user) + "\",";
  j += n.pass[0] ? "\"has_pass\":true," : "\"has_pass\":false,";
  j += "\"root\":\"" + json_escape(this->mqtt_root_) + "\",";
  j += n.discovery ? "\"discovery\":true," : "\"discovery\":false,";
  snprintf(b, sizeof(b), "\"connected\":%s,\"drops\":%u},", mc ? "true" : "false", (unsigned) this->mqtt_disconnects_);
  j += b;
  j += "\"wifi\":{\"ssid\":\"" + json_escape(ssid) + "\",";
  snprintf(b, sizeof(b), "\"rssi\":%d,\"static\":%s,", rssi, n.use_static ? "true" : "false");
  j += b;
  j += "\"ip\":\"" + ip_str(n.ip) + "\",\"gw\":\"" + ip_str(n.gw) + "\",\"mask\":\"" + ip_str(n.mask) +
       "\",\"dns1\":\"" + ip_str(n.dns1) + "\",\"dns2\":\"" + ip_str(n.dns2) + "\",";
  j += "\"cur_ip\":\"" + current_ip() + "\",";
  j += this->static_given_up_ ? "\"static_failed\":true}," : "\"static_failed\":false},";
  j += "\"ntp\":\"" + json_escape(n.ntp) + "\",";
  std::string clk;
  if (this->clock_ != nullptr) {
    auto t = this->clock_->now();
    if (t.is_valid())
      clk = t.strftime("%d-%m-%Y %H:%M:%S");
  }
  j += "\"clock\":\"" + clk + "\",";
  j += "\"mac\":\"" + get_mac_address_pretty() + "\"}";

  // public REST API: flat object with the meter readings
  std::string r = "{";
  for (auto &rs : this->registers_) {
    r += "\"" + json_escape(rs.key) + "\":";
    r += rs.has_value ? rs.last_text : "null";
    r += ",";
  }
  if (this->has_last_ok_)
    snprintf(b, sizeof(b), "\"seconds_since_read\":%u,", (unsigned) ((millis() - this->last_ok_ms_) / 1000));
  else
    snprintf(b, sizeof(b), "\"seconds_since_read\":null,");
  r += b;
  if (!std::isnan(this->day_start_) && !std::isnan(this->last_volume_) && this->last_volume_ >= this->day_start_) {
    snprintf(b, sizeof(b), "\"today_liters\":%.0f,", (this->last_volume_ - this->day_start_) * 1000.0);
    r += b;
  }
  r += "\"active_alarms\":";
  r += this->has_alarm_bits_ ? ("\"" + json_escape(this->active_alarms_code_()) + "\",") : "null,";
  r += "\"firmware\":\"" + json_escape(this->version_) + "\"}";

  std::lock_guard<std::mutex> lock(this->web_mutex_);
  this->settings_json_.swap(j);
  this->read_json_.swap(r);
}

// ------------------------------------------------------------------ main loop part

void KmpGateway::network_loop_() {
  uint32_t now = millis();
  // pending saves from the web UI (a restart request follows in the queue)
  bool save_net = false, save_wifi = false;
  std::string ssid, pass;
  {
    std::lock_guard<std::mutex> lock(this->web_mutex_);
    save_net = this->save_net_pending_;
    this->save_net_pending_ = false;
    save_wifi = this->wifi_save_pending_;
    this->wifi_save_pending_ = false;
    ssid.swap(this->wifi_new_ssid_);
    pass.swap(this->wifi_new_pass_);
  }
  if (save_net)
    this->save_net_prefs_();
  if (save_wifi && wifi::global_wifi_component != nullptr) {
    if (pass.empty()) {  // same network, keep its password
      auto cur = wifi::global_wifi_component->get_sta();
      if (std::string(cur.get_ssid().c_str(), cur.get_ssid().size()) == ssid)
        pass = std::string(cur.get_password().c_str(), cur.get_password().size());
    }
    ESP_LOGI(TAG, "Saving WiFi network '%s'", ssid.c_str());
    wifi::global_wifi_component->save_wifi_sta(ssid, pass);
  }

  this->apply_static_ip_();

  // own NTP server replaces the first built-in one (done once, after the time component has started)
  if (!this->ntp_applied_ && now > 15000) {
    this->ntp_applied_ = true;
    if (this->net_.ntp[0]) {
      ESP_LOGI(TAG, "Using NTP server %s", this->net_.ntp);
      esp_sntp_stop();
      esp_sntp_setservername(0, this->net_.ntp);
      esp_sntp_init();
    }
  }

#ifdef USE_MQTT
  bool mc = mqtt::global_mqtt_client != nullptr && mqtt::global_mqtt_client->is_connected();
  if (mc && !this->mqtt_was_connected_) {
    this->mqtt_out_.clear();
    this->publish_gateway_info_();
    this->publish_discovery_();
    this->republish_all_();
  }
  if (!mc && this->mqtt_was_connected_)
    this->mqtt_disconnects_++;
  this->mqtt_was_connected_ = mc;
  if (mc && !this->mqtt_out_.empty() && now - this->mqtt_out_last_ >= 150) {
    this->mqtt_out_last_ = now;
    auto &o = this->mqtt_out_.front();
    if (mqtt::global_mqtt_client->publish(o.topic, o.payload, 0, true)) {
      this->mqtt_out_.pop_front();
    } else if (++this->mqtt_out_fail_ >= 20) {
      ESP_LOGW(TAG, "MQTT publish to %s failed (%u bytes) - skipped", o.topic.c_str(), (unsigned) o.payload.size());
      this->mqtt_out_.pop_front();
      this->mqtt_out_fail_ = 0;
    }
  }
  if (mc) {
    if (!this->startup_sent_ && this->clock_ != nullptr && this->clock_->utcnow().is_valid())
      this->publish_gateway_info_();
    if (now - this->last_rssi_pub_ >= 60000 && wifi::global_wifi_component != nullptr) {
      this->last_rssi_pub_ = now;
      mqtt::global_mqtt_client->publish(this->gw_topic_("wifi_rssi"),
                                        to_string((int) wifi::global_wifi_component->wifi_rssi()), 0, true);
    }
  }
#endif
}

void KmpGateway::apply_static_ip_() {
  if (!this->net_.use_static || this->static_given_up_ || wifi::global_wifi_component == nullptr)
    return;
  if (!wifi::global_wifi_component->is_connected()) {
    this->static_applied_ = false;
    return;
  }
  esp_netif_t *nif = esp_netif_get_handle_from_ifkey("WIFI_STA_DEF");
  if (nif == nullptr)
    return;
  uint32_t now = millis();
  bool mc = false;
#ifdef USE_MQTT
  mc = mqtt::global_mqtt_client != nullptr && mqtt::global_mqtt_client->is_connected();
#endif
  if (this->static_applied_) {
    if (mc)
      this->static_applied_at_ = now;  // the network works with the static address
    else if (now - this->static_applied_at_ > STATIC_IP_GIVE_UP_MS) {
      ESP_LOGW(TAG, "No MQTT connection with the static IP for 5 minutes - back to DHCP until restart");
      this->static_given_up_ = true;
      esp_netif_dhcpc_start(nif);
      return;
    }
  }
  esp_netif_ip_info_t info{};
  if (esp_netif_get_ip_info(nif, &info) != ESP_OK)
    return;
  if (info.ip.addr == this->net_.ip && info.gw.addr == this->net_.gw && info.netmask.addr == this->net_.mask)
    return;
  ESP_LOGI(TAG, "Setting static IP %s", ip_str(this->net_.ip).c_str());
  esp_netif_dhcpc_stop(nif);
  info.ip.addr = this->net_.ip;
  info.gw.addr = this->net_.gw;
  info.netmask.addr = this->net_.mask;
  esp_netif_set_ip_info(nif, &info);
  uint32_t d1 = this->net_.dns1 ? this->net_.dns1 : this->net_.gw;
  esp_netif_dns_info_t dns{};
  dns.ip.type = ESP_IPADDR_TYPE_V4;
  dns.ip.u_addr.ip4.addr = d1;
  esp_netif_set_dns_info(nif, ESP_NETIF_DNS_MAIN, &dns);
  if (this->net_.dns2) {
    dns.ip.u_addr.ip4.addr = this->net_.dns2;
    esp_netif_set_dns_info(nif, ESP_NETIF_DNS_BACKUP, &dns);
  }
  if (!this->static_applied_)
    this->static_applied_at_ = now;
  this->static_applied_ = true;
}

void KmpGateway::publish_gateway_info_() {
#ifdef USE_MQTT
  if (mqtt::global_mqtt_client == nullptr)
    return;
  std::string fw = "esphome-" + this->version_;
  this->out_(this->gw_topic_("running_firmware_version"), fw);
  this->out_(this->gw_topic_("available_firmware_version"), fw);
  this->out_(this->gw_topic_("update_available"), "false");
  this->out_(this->gw_topic_("mac_address"), mac_topic_str());
  this->out_(this->gw_topic_("ip_address"), current_ip());
  if (wifi::global_wifi_component != nullptr)
    this->out_(this->gw_topic_("wifi_rssi"), to_string((int) wifi::global_wifi_component->wifi_rssi()));
  if (this->clock_ != nullptr) {
    auto t = this->clock_->utcnow();
    if (t.is_valid()) {
      time_t boot = t.timestamp - millis() / 1000;
      char b[24];
      strftime(b, sizeof(b), "%Y-%m-%dT%H:%M:%SZ", gmtime(&boot));
      this->out_(this->gw_topic_("startup_time"), b);
      this->startup_sent_ = true;
    }
  }
  if (!this->scan_result_.empty())
    this->out_(this->gw_topic_("scan"), this->scan_result_);
#endif
}

void KmpGateway::publish_discovery_() {
#ifdef USE_MQTT
  if (mqtt::global_mqtt_client == nullptr)
    return;
  std::string mac = get_mac_address();
  std::string node = "kamstrup_ir_" + mac;
  bool on = this->net_.discovery != 0;
  ESP_LOGI(TAG, "Home Assistant discovery %s", on ? "on" : "off");
  std::string dev = "\"dev\":{\"ids\":[\"" + node +
                    "\"],\"name\":\"Kamstrup IR-gateway\",\"mf\":\"Kamstrup\",\"mdl\":\"Multical 21 via IR\",\"sw\":\"" +
                    json_escape(this->version_) + "\",\"cu\":\"http://" + current_ip() + "/\"}";
  std::string avail = "\"avty_t\":\"" + json_escape(this->gw_topic_("status")) + "\"";
  for (auto &r : this->registers_) {
    std::string topic = "homeassistant/sensor/" + node + "/" + r.key + "/config";
    if (!on) {
      this->out_(topic, "");  // removes an earlier discovery entry
      continue;
    }
    std::string unit, extra;
    if (r.unit == "m3") {
      unit = "m³";
      extra = ",\"dev_cla\":\"water\",\"stat_cla\":\"total_increasing\"";
    } else if (r.unit == "l/h") {
      unit = "L/h";
      extra = ",\"stat_cla\":\"measurement\"";
    } else if (r.unit == "C") {
      unit = "°C";
      extra = ",\"dev_cla\":\"temperature\",\"stat_cla\":\"measurement\"";
    } else if (r.unit == "h") {
      unit = "h";
      extra = ",\"stat_cla\":\"total_increasing\"";
    }
    std::string p = "{\"name\":\"" + json_escape(r.label) + "\",\"uniq_id\":\"" + node + "_" + r.key +
                     "\",\"stat_t\":\"" + json_escape(this->mqtt_prefix_ + r.key) + "\"," + avail;
    if (!unit.empty())
      p += ",\"unit_of_meas\":\"" + unit + "\"";
    p += extra + "," + dev + "}";
    this->out_(topic, p);
  }
  std::string at = "homeassistant/sensor/" + node + "/alarms/config";
  if (on)
    this->out_(at,
               "{\"name\":\"Måleralarmer\",\"uniq_id\":\"" + node + "_alarms\",\"stat_t\":\"" +
                   json_escape(this->mqtt_prefix_ + "alarms") + "\"," + avail + "," + dev + "}");
  else
    this->out_(at, "");
  std::string rt = "homeassistant/sensor/" + node + "/wifi_rssi/config";
  if (on)
    this->out_(rt,
               "{\"name\":\"WiFi-signal\",\"uniq_id\":\"" + node + "_wifi_rssi\",\"stat_t\":\"" +
                   json_escape(this->gw_topic_("wifi_rssi")) + "\"," + avail +
                   ",\"unit_of_meas\":\"dBm\",\"dev_cla\":\"signal_strength\",\"stat_cla\":\"measurement\","
                   "\"ent_cat\":\"diagnostic\"," + dev + "}");
  else
    this->out_(rt, "");
#endif
}

// ------------------------------------------------------------------ firmware upload (httpd task)

bool KmpGateway::ota_begin(size_t total) {
  if (this->ota_backend_) {
    ESP_LOGW(TAG, "Firmware upload refused: another one is running");
    return false;
  }
  this->ota_ok_ = false;
  this->ota_written_ = 0;
  this->ota_backend_ = ota::make_ota_backend();
  if (!this->ota_backend_)
    return false;
  if (this->ota_backend_->begin(0) != ota::OTA_RESPONSE_OK) {
    this->ota_backend_.reset();
    return false;
  }
  ESP_LOGI(TAG, "Firmware upload started (%u bytes)", (unsigned) total);
  return true;
}

bool KmpGateway::ota_write(uint8_t *data, size_t len) {
  if (!this->ota_backend_)
    return false;
  if (this->ota_backend_->write(data, len) != ota::OTA_RESPONSE_OK) {
    ESP_LOGE(TAG, "Firmware write failed");
    this->ota_abort();
    return false;
  }
  this->ota_written_ += len;
  return true;
}

bool KmpGateway::ota_end() {
  if (!this->ota_backend_)
    return false;
  bool ok = this->ota_backend_->end() == ota::OTA_RESPONSE_OK;
  if (!ok) {
    ESP_LOGE(TAG, "Firmware check failed");
    this->ota_backend_->abort();
  } else {
    ESP_LOGI(TAG, "Firmware upload OK (%u bytes) - restarting", (unsigned) this->ota_written_);
    this->web_request("restart");
  }
  this->ota_backend_.reset();
  this->ota_ok_ = ok;
  return ok;
}

void KmpGateway::ota_abort() {
  if (this->ota_backend_) {
    this->ota_backend_->abort();
    this->ota_backend_.reset();
  }
}

}  // namespace esphome::kmp_gateway
