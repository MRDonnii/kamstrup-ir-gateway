// Own web UI for the Kamstrup IR gateway: login with a changeable password, live status, tools.
// HTTP handlers run in the ESP-IDF httpd task; they only touch data behind web_mutex_ and hand
// actions to the main loop through web_requests_.

#include "kmp_gateway.h"
#include "kmp_page.h"

#include "esphome/core/application.h"
#include "esphome/core/defines.h"
#include "esphome/core/hal.h"
#include "esphome/core/helpers.h"
#include "esphome/core/log.h"
#include "esphome/components/web_server_base/web_server_base.h"
#include "esphome/components/wifi/wifi_component.h"
#ifdef USE_MQTT
#include "esphome/components/mqtt/mqtt_client.h"
#endif

#include <esp_random.h>
#include <mbedtls/sha256.h>

#include <cmath>
#include <cstdio>
#include <cstring>

namespace esphome::kmp_gateway {

static const char *const TAG = "kmp_web";
static const uint32_t PW_MAGIC = 0x4B4D5057;    // "KMPW"
static const uint32_t HIST_MAGIC = 0x4B4D4831;  // "KMH1"

struct PwPrefs {
  uint32_t magic;
  uint8_t salt[16];
  uint8_t hash[32];
} __attribute__((packed));

std::string json_escape(const std::string &s) {
  std::string o;
  o.reserve(s.size() + 8);
  for (unsigned char c : s) {
    switch (c) {
      case '"':
        o += "\\\"";
        break;
      case '\\':
        o += "\\\\";
        break;
      case '\n':
        o += "\\n";
        break;
      default:
        if (c < 0x20) {
          char b[8];
          snprintf(b, sizeof(b), "\\u%04x", c);
          o += b;
        } else {
          o += (char) c;
        }
    }
  }
  return o;
}

static std::string cookie_token(const std::string &h) {
  size_t p = h.find("kmp=");
  while (p != std::string::npos && p > 0 && h[p - 1] != ' ' && h[p - 1] != ';')
    p = h.find("kmp=", p + 1);
  if (p == std::string::npos)
    return "";
  size_t e = h.find(';', p);
  return h.substr(p + 4, e == std::string::npos ? std::string::npos : e - p - 4);
}

// ------------------------------------------------------------------ HTTP handler

class KmpWebHandler : public AsyncWebHandler {
 public:
  explicit KmpWebHandler(KmpGateway *p) : p_(p) {}

  bool canHandle(AsyncWebServerRequest *req) const override {
    char buf[AsyncWebServerRequest::URL_BUF_SIZE];
    StringRef u = req->url_to(buf);
    std::string url(u.c_str(), u.size());
    return url == "/" || url == "/index.html" || url.rfind("/api/", 0) == 0 || url == "/kamst-ir/api/read";
  }

  void handleRequest(AsyncWebServerRequest *req) override {
    char buf[AsyncWebServerRequest::URL_BUF_SIZE];
    StringRef u = req->url_to(buf);
    std::string url(u.c_str(), u.size());

    if (url == "/" || url == "/index.html") {
      auto *r = req->beginResponse(200, "text/html; charset=utf-8", (const uint8_t *) KMP_PAGE, strlen(KMP_PAGE));
      r->addHeader("Cache-Control", "no-store");
      req->send(r);
      return;
    }

    bool post = req->method() == HTTP_POST;

    // open, read-only REST API (same path as the original firmware)
    if (url == "/kamst-ir/api/read") {
      auto *r = req->beginResponse(200, "application/json", this->p_->web_read_json());
      r->addHeader("Cache-Control", "no-store");
      r->addHeader("Access-Control-Allow-Origin", "*");
      req->send(r);
      return;
    }

    if (url == "/api/login") {
      if (!post)
        return this->json_(req, 405, "{\"error\":\"POST\"}");
      uint32_t wait = this->p_->web_lockout_left_s();
      if (wait > 0) {
        char b[80];
        snprintf(b, sizeof(b), "{\"error\":\"For mange forsøg – vent %u sekunder\"}", (unsigned) wait);
        return this->json_(req, 429, b);
      }
      if (!this->p_->web_check_password(req->arg("pw")))
        return this->json_(req, 401, "{\"error\":\"Forkert kode\"}");
      std::string token = this->p_->web_new_session();
      auto *r = req->beginResponse(200, "application/json", std::string("{\"ok\":true}"));
      std::string cookie = "kmp=" + token + "; Path=/; HttpOnly; SameSite=Strict; Max-Age=2592000";
      r->addHeader("Set-Cookie", cookie.c_str());
      r->addHeader("Cache-Control", "no-store");
      req->send(r);
      return;
    }

    // everything else needs a session
    auto cookie = req->get_header("Cookie");
    if (!cookie.has_value() || !this->p_->web_session_ok(cookie.value()))
      return this->json_(req, 401, "{\"error\":\"login\"}");

    if (url == "/api/state")
      return this->json_(req, 200, this->p_->web_state_json());
    if (url == "/api/settings")
      return this->json_(req, 200, this->p_->web_settings_json());

    if (!post)
      return this->json_(req, 405, "{\"error\":\"POST\"}");

    if (url == "/api/logout") {
      this->p_->web_end_session(cookie.value());
      auto *r = req->beginResponse(200, "application/json", std::string("{\"ok\":true}"));
      r->addHeader("Set-Cookie", "kmp=; Path=/; Max-Age=0");
      req->send(r);
      return;
    }
    if (url == "/api/password") {
      std::string err;
      if (!this->p_->web_change_password(req->arg("old"), req->arg("new"), cookie.value(), err)) {
        return this->json_(req, 400, "{\"error\":\"" + json_escape(err) + "\"}");
      }
      return this->json_(req, 200, "{\"ok\":true}");
    }
    if (url == "/api/update") {
      bool ok = this->upload_req_ == req && this->upload_ok_;
      bool denied = this->upload_req_ == req && this->upload_denied_;
      this->upload_req_ = nullptr;
      if (denied)
        return this->json_(req, 401, "{\"error\":\"login\"}");
      if (!ok)
        return this->json_(req, 400, "{\"error\":\"Firmwaren blev ikke godkendt – er det den rigtige .ota.bin-fil?\"}");
      return this->json_(req, 200, "{\"ok\":true}");
    }
    if (url == "/api/mqtt") {
      std::string err;
      if (!this->p_->web_save_mqtt(req->arg("host"), req->arg("port"), req->arg("user"), req->arg("pass"),
                                   req->arg("root"), req->arg("discovery") == "1", err))
        return this->json_(req, 400, "{\"error\":\"" + json_escape(err) + "\"}");
      return this->json_(req, 200, "{\"ok\":true}");
    }
    if (url == "/api/ntp") {
      std::string err;
      if (!this->p_->web_save_ntp(req->arg("server"), err))
        return this->json_(req, 400, "{\"error\":\"" + json_escape(err) + "\"}");
      return this->json_(req, 200, "{\"ok\":true}");
    }
    if (url == "/api/wifi") {
      std::string err;
      if (!this->p_->web_save_wifi(req->arg("ssid"), req->arg("pass"), req->arg("static") == "1", req->arg("ip"),
                                   req->arg("gw"), req->arg("mask"), req->arg("dns1"), req->arg("dns2"), err))
        return this->json_(req, 400, "{\"error\":\"" + json_escape(err) + "\"}");
      return this->json_(req, 200, "{\"ok\":true}");
    }
    if (url == "/api/action") {
      std::string a = req->arg("do");
      uint32_t v = (uint32_t) strtoul(req->arg("value").c_str(), nullptr, 10);
      if (a != "read" && a != "scan" && a != "findir" && a != "interval" && a != "restart" && a != "factory")
        return this->json_(req, 400, "{\"error\":\"ukendt handling\"}");
      if (a == "interval" && (v < 60 || v > 86400))
        return this->json_(req, 400, "{\"error\":\"Interval skal være 60–86400 sekunder\"}");
      this->p_->web_request(a, v);
      return this->json_(req, 200, "{\"ok\":true}");
    }
    this->json_(req, 404, "{\"error\":\"ikke fundet\"}");
  }

 // raw body (application/octet-stream) = firmware image for /api/update
  void handleBody(AsyncWebServerRequest *req, uint8_t *data, size_t len, size_t index, size_t total) override {
    char buf[AsyncWebServerRequest::URL_BUF_SIZE];
    StringRef u = req->url_to(buf);
    if (std::string(u.c_str(), u.size()) != "/api/update")
      return;
    if (index == 0) {
      if (this->upload_active_)  // an earlier upload was cut off
        this->p_->ota_abort();
      this->upload_active_ = false;
      this->upload_req_ = req;
      this->upload_ok_ = false;
      this->upload_denied_ = false;
      auto cookie = req->get_header("Cookie");
      if (!cookie.has_value() || !this->p_->web_session_ok(cookie.value())) {
        this->upload_denied_ = true;
        return;
      }
      if (!this->p_->ota_begin(total))
        return;
      this->upload_active_ = true;
    }
    if (this->upload_req_ != req || !this->upload_active_)
      return;
    if (!this->p_->ota_write(data, len)) {
      this->upload_active_ = false;
      return;
    }
    if (index + len >= total) {
      this->upload_active_ = false;
      this->upload_ok_ = this->p_->ota_end();
    }
  }

 protected:
  void json_(AsyncWebServerRequest *req, int code, const std::string &body) {
    auto *r = req->beginResponse(code, "application/json", body);
    r->addHeader("Cache-Control", "no-store");
    req->send(r);
  }
  KmpGateway *p_;
  AsyncWebServerRequest *upload_req_{nullptr};
  bool upload_ok_{false}, upload_denied_{false}, upload_active_{false};
};

// ------------------------------------------------------------------ setup / password

void KmpGateway::web_setup_() {
  auto *base = web_server_base::global_web_server_base;
  if (base == nullptr) {
    ESP_LOGE(TAG, "web_server_base missing");
    return;
  }
  base->add_handler_without_auth(new KmpWebHandler(this));  // own login below
  base->init();
}

void KmpGateway::hash_password_(const std::string &pw, const uint8_t *salt, uint8_t *out) const {
  mbedtls_sha256_context ctx;
  mbedtls_sha256_init(&ctx);
  mbedtls_sha256_starts(&ctx, 0);
  mbedtls_sha256_update(&ctx, salt, 16);
  mbedtls_sha256_update(&ctx, (const uint8_t *) pw.data(), pw.size());
  mbedtls_sha256_finish(&ctx, out);
  // a few thousand rounds so a stolen hash is slow to brute force
  for (int i = 0; i < 2000; i++) {
    mbedtls_sha256_starts(&ctx, 0);
    mbedtls_sha256_update(&ctx, out, 32);
    mbedtls_sha256_update(&ctx, salt, 16);
    mbedtls_sha256_finish(&ctx, out);
  }
  mbedtls_sha256_free(&ctx);
}

void KmpGateway::load_password_() {
  this->pw_pref_ = global_preferences->make_preference<PwPrefs>(0x6B6D7078UL, true);  // "kmpx"
  PwPrefs p{};
  if (this->pw_pref_.load(&p) && p.magic == PW_MAGIC) {
    memcpy(this->pw_salt_, p.salt, 16);
    memcpy(this->pw_hash_, p.hash, 32);
    ESP_LOGI(TAG, "Using saved web password");
    return;
  }
  esp_fill_random(this->pw_salt_, 16);
  this->hash_password_(this->default_password_, this->pw_salt_, this->pw_hash_);
}

bool KmpGateway::web_check_password(const std::string &pw) {
  uint8_t h[32], salt[16], ref[32];
  {
    std::lock_guard<std::mutex> lock(this->web_mutex_);
    memcpy(salt, this->pw_salt_, 16);
    memcpy(ref, this->pw_hash_, 32);
  }
  this->hash_password_(pw, salt, h);
  uint8_t diff = 0;
  for (int i = 0; i < 32; i++)
    diff |= h[i] ^ ref[i];
  std::lock_guard<std::mutex> lock(this->web_mutex_);
  if (diff == 0) {
    this->login_failures_ = 0;
    return true;
  }
  if (++this->login_failures_ >= 5) {
    this->lockout_until_ = millis() + 60000;
    this->login_failures_ = 0;
  }
  return false;
}

uint32_t KmpGateway::web_lockout_left_s() {
  std::lock_guard<std::mutex> lock(this->web_mutex_);
  int32_t left = (int32_t) (this->lockout_until_ - millis());
  return left > 0 ? (uint32_t) (left / 1000 + 1) : 0;
}

// Up to 4 logins (phone, PC, ...) are remembered, also across restarts.
struct SessPrefs {
  uint32_t magic;
  char tok[4][33];
} __attribute__((packed));
static const uint32_t SESS_MAGIC = 0x4B4D5353;  // "KMSS"

void KmpGateway::load_sessions_() {
  this->sess_pref_ = global_preferences->make_preference<SessPrefs>(0x6B6D7073UL, true);  // "kmps"
  SessPrefs p{};
  if (this->sess_pref_.load(&p) && p.magic == SESS_MAGIC) {
    for (auto &t : p.tok) {
      t[32] = 0;
      if (strlen(t) == 32)
        this->sessions_.push_back(t);
    }
  }
}

void KmpGateway::save_sessions_() {
  SessPrefs p{};
  p.magic = SESS_MAGIC;
  {
    std::lock_guard<std::mutex> lock(this->web_mutex_);
    for (size_t i = 0; i < this->sessions_.size() && i < 4; i++)
      strncpy(p.tok[i], this->sessions_[i].c_str(), 32);
  }
  this->sess_pref_.save(&p);
  global_preferences->sync();
}

std::string KmpGateway::web_new_session() {
  uint8_t r[16];
  esp_fill_random(r, sizeof(r));
  char hex[33];
  for (int i = 0; i < 16; i++)
    snprintf(hex + i * 2, 3, "%02x", r[i]);
  std::lock_guard<std::mutex> lock(this->web_mutex_);
  this->sessions_.push_back(hex);
  while (this->sessions_.size() > 4)
    this->sessions_.erase(this->sessions_.begin());
  this->save_sessions_pending_ = true;
  return hex;
}

bool KmpGateway::web_session_ok(const std::string &cookie_header) {
  std::string t = cookie_token(cookie_header);
  if (t.size() != 32)
    return false;
  std::lock_guard<std::mutex> lock(this->web_mutex_);
  for (auto &s : this->sessions_)
    if (s == t)
      return true;
  return false;
}

void KmpGateway::web_end_session(const std::string &cookie_header) {
  std::string t = cookie_token(cookie_header);
  std::lock_guard<std::mutex> lock(this->web_mutex_);
  for (auto it = this->sessions_.begin(); it != this->sessions_.end(); ++it) {
    if (*it == t) {
      this->sessions_.erase(it);
      this->save_sessions_pending_ = true;
      break;
    }
  }
}

bool KmpGateway::web_change_password(const std::string &old_pw, const std::string &new_pw,
                                     const std::string &cookie_header, std::string &err) {
  if (new_pw.size() < 6) {
    err = "Den nye kode skal være mindst 6 tegn";
    return false;
  }
  if (new_pw.size() > 64) {
    err = "Den nye kode må højst være 64 tegn";
    return false;
  }
  if (!this->web_check_password(old_pw)) {
    err = "Den nuværende kode er forkert";
    return false;
  }
  uint8_t salt[16], h[32];
  esp_fill_random(salt, 16);
  this->hash_password_(new_pw, salt, h);
  std::lock_guard<std::mutex> lock(this->web_mutex_);
  memcpy(this->pw_salt_, salt, 16);
  memcpy(this->pw_hash_, h, 32);
  this->save_password_pending_ = true;
  // other devices must log in again with the new password
  std::string keep = cookie_token(cookie_header);
  this->sessions_.clear();
  if (keep.size() == 32)
    this->sessions_.push_back(keep);
  this->save_sessions_pending_ = true;  // flash write happens in the main loop
  return true;
}

void KmpGateway::web_request(const std::string &action, uint32_t value) {
  std::lock_guard<std::mutex> lock(this->web_mutex_);
  if (this->web_requests_.size() < 8)
    this->web_requests_.emplace_back(action, value);
}

void KmpGateway::process_web_requests_() {
  std::deque<std::pair<std::string, uint32_t>> todo;
  bool save_pw = false;
  PwPrefs p{};
  {
    std::lock_guard<std::mutex> lock(this->web_mutex_);
    todo.swap(this->web_requests_);
    if (this->save_password_pending_) {
      save_pw = true;
      this->save_password_pending_ = false;
      p.magic = PW_MAGIC;
      memcpy(p.salt, this->pw_salt_, 16);
      memcpy(p.hash, this->pw_hash_, 32);
    }
  }
  bool save_sess;
  {
    std::lock_guard<std::mutex> lock(this->web_mutex_);
    save_sess = this->save_sessions_pending_;
    this->save_sessions_pending_ = false;
  }
  if (save_sess)
    this->save_sessions_();
  if (save_pw) {
    this->pw_pref_.save(&p);
    global_preferences->sync();
    PwPrefs chk{};
    if (this->pw_pref_.load(&chk) && memcmp(&chk, &p, sizeof(p)) == 0)
      ESP_LOGI(TAG, "Web password changed and saved");
    else
      ESP_LOGE(TAG, "Web password could not be verified in flash");
  }
  for (auto &r : todo) {
    ESP_LOGI(TAG, "Web action: %s", r.first.c_str());
    if (r.first == "read")
      this->read_now();
    else if (r.first == "scan")
      this->start_scan(1, 1200);
    else if (r.first == "findir")
      this->forget_pins();
    else if (r.first == "interval")
      this->set_interval_s(r.second);
    else if (r.first == "restart")
      this->set_timeout("web_restart", 800, []() { App.safe_reboot(); });
    else if (r.first == "factory") {
      ESP_LOGW(TAG, "Factory reset from the web UI");
      global_preferences->reset();
      this->set_timeout("web_restart", 800, []() { App.safe_reboot(); });
    }
  }
}

// ------------------------------------------------------------------ today & history

void KmpGateway::load_history_() {
  this->hist_pref_ = global_preferences->make_preference<HistPrefs>(0x6B6D7068UL, true);  // "kmph"
  HistPrefs h{};
  if (this->hist_pref_.load(&h) && h.magic == HIST_MAGIC) {
    this->hist_ = h;
    return;
  }
  HistPrefs d{};
  d.magic = HIST_MAGIC;
  d.hour_start_vol = NAN;
  for (size_t i = 0; i < 24; i++)
    d.hour_liters[i] = 0xFFFF;
  this->hist_ = d;
}

void KmpGateway::save_history_() {
  this->hist_.magic = HIST_MAGIC;
  this->hist_pref_.save(&this->hist_);
  global_preferences->sync();
}

bool KmpGateway::record_hour_liters_(uint32_t hkey, uint16_t liters) {
  for (size_t i = 0; i < 24; i++) {
    if (this->hist_.hour_keys[i] == hkey) {
      if (this->hist_.hour_liters[i] == liters)
        return false;
      this->hist_.hour_liters[i] = liters;
      return true;
    }
  }
  for (size_t i = 0; i < 24; i++) {
    if (this->hist_.hour_keys[i] == 0) {
      this->hist_.hour_keys[i] = hkey;
      this->hist_.hour_liters[i] = liters;
      return true;
    }
  }
  memmove(&this->hist_.hour_keys[0], &this->hist_.hour_keys[1], 23 * sizeof(uint32_t));
  memmove(&this->hist_.hour_liters[0], &this->hist_.hour_liters[1], 23 * sizeof(uint16_t));
  this->hist_.hour_keys[23] = hkey;
  this->hist_.hour_liters[23] = liters;
  return true;
}

bool KmpGateway::record_day_liters_(uint32_t dkey, uint32_t liters) {
  for (size_t i = 0; i < 7; i++) {
    if (this->hist_.day_keys[i] == dkey) {
      if (this->hist_.day_liters[i] == liters)
        return false;
      this->hist_.day_liters[i] = liters;
      return true;
    }
  }
  for (size_t i = 0; i < 7; i++) {
    if (this->hist_.day_keys[i] == 0) {
      this->hist_.day_keys[i] = dkey;
      this->hist_.day_liters[i] = liters;
      return true;
    }
  }
  memmove(&this->hist_.day_keys[0], &this->hist_.day_keys[1], 6 * sizeof(uint32_t));
  memmove(&this->hist_.day_liters[0], &this->hist_.day_liters[1], 6 * sizeof(uint32_t));
  this->hist_.day_keys[6] = dkey;
  this->hist_.day_liters[6] = liters;
  return true;
}

void KmpGateway::update_today_(double volume) {
  this->last_volume_ = volume;
  if (this->clock_ == nullptr)
    return;
  ESPTime t = this->clock_->now();
  if (!t.is_valid())
    return;
  uint32_t dkey = (uint32_t) t.year * 10000U + (uint32_t) t.month * 100U + (uint32_t) t.day_of_month;
  uint32_t hkey = dkey * 100U + (uint32_t) t.hour;
  bool dirty = false;

  if (this->day_key_ != 0 && dkey != this->day_key_ && !std::isnan(this->day_start_) && volume >= this->day_start_) {
    uint32_t prev_l = (uint32_t) std::llround((volume - this->day_start_) * 1000.0);
    this->record_day_liters_(this->day_key_, prev_l);
    dirty = true;
  }
  if (dkey != this->day_key_ || std::isnan(this->day_start_)) {
    this->day_key_ = dkey;
    this->day_start_ = volume;
    struct DayPrefs {
      uint32_t key;
      double start;
    } dp{dkey, volume};
    this->day_pref_.save(&dp);
    global_preferences->sync();
  }
  if (!std::isnan(this->day_start_) && volume >= this->day_start_) {
    uint32_t today_l = (uint32_t) std::llround((volume - this->day_start_) * 1000.0);
    if (this->record_day_liters_(dkey, today_l))
      dirty = true;
  }

  if (this->hist_.cur_hour_key == 0 || std::isnan(this->hist_.hour_start_vol)) {
    this->hist_.cur_hour_key = hkey;
    this->hist_.hour_start_vol = volume;
    this->record_hour_liters_(hkey, 0);
    dirty = true;
  } else if (hkey != this->hist_.cur_hour_key) {
    if (volume >= this->hist_.hour_start_vol) {
      double dl = (volume - this->hist_.hour_start_vol) * 1000.0;
      uint16_t prev_hl = dl > 65000.0 ? 65000 : (uint16_t) std::llround(dl);
      this->record_hour_liters_(this->hist_.cur_hour_key, prev_hl);
    }
    this->hist_.cur_hour_key = hkey;
    this->hist_.hour_start_vol = volume;
    this->record_hour_liters_(hkey, 0);
    dirty = true;
  } else if (volume >= this->hist_.hour_start_vol) {
    double dl = (volume - this->hist_.hour_start_vol) * 1000.0;
    uint16_t cur_hl = dl > 65000.0 ? 65000 : (uint16_t) std::llround(dl);
    if (this->record_hour_liters_(hkey, cur_hl))
      dirty = true;
  }

  if (dirty)
    this->save_history_();
}

// ------------------------------------------------------------------ state JSON

void KmpGateway::build_state_json_() {
  std::string j;
  j.reserve(3400);
  char b[160];
  auto add_str = [&](const char *k, const std::string &v) {
    j += "\"";
    j += k;
    j += "\":\"";
    j += json_escape(v);
    j += "\",";
  };
  j += "{";
  add_str("status", this->status_text_ != nullptr && this->status_text_->has_state() ? this->status_text_->state : "");
  add_str("pins", this->pins_text_ != nullptr && this->pins_text_->has_state() ? this->pins_text_->state : "");
  add_str("meter", this->meter_text_ != nullptr && this->meter_text_->has_state() ? this->meter_text_->state : "");
  add_str("scan", this->scan_result_);
  add_str("version", this->version_);
  const char *busy = this->job_ == Job::READ ? "read" : this->job_ == Job::SCAN ? "scan"
                     : this->job_ == Job::SEARCH ? "search" : "";
  add_str("busy", busy);
  snprintf(b, sizeof(b), "\"ok\":%u,\"fail\":%u,\"glitch\":%u,\"interval\":%u,\"uptime\":%u,",
           (unsigned) this->reads_ok_, (unsigned) this->reads_failed_, (unsigned) this->glitches_,
           (unsigned) (this->interval_ms_ / 1000), (unsigned) (millis() / 1000));
  j += b;
  if (this->has_last_ok_)
    snprintf(b, sizeof(b), "\"last\":%u,", (unsigned) ((millis() - this->last_ok_ms_) / 1000));
  else
    snprintf(b, sizeof(b), "\"last\":null,");
  j += b;
  if (this->first_read_done_ && this->job_ == Job::NONE)
    snprintf(b, sizeof(b), "\"next\":%d,",
             (int) (((int64_t) this->interval_ms_ - (int64_t) (millis() - this->last_read_start_)) / 1000));
  else
    snprintf(b, sizeof(b), "\"next\":null,");
  j += b;
  if (!std::isnan(this->day_start_) && !std::isnan(this->last_volume_) && this->last_volume_ >= this->day_start_)
    snprintf(b, sizeof(b), "\"today\":%.0f,", (this->last_volume_ - this->day_start_) * 1000.0);
  else
    snprintf(b, sizeof(b), "\"today\":null,");
  j += b;
  bool mqtt_ok = false;
#ifdef USE_MQTT
  mqtt_ok = mqtt::global_mqtt_client != nullptr && mqtt::global_mqtt_client->is_connected();
#endif
  j += mqtt_ok ? "\"mqtt\":true," : "\"mqtt\":false,";
  if (wifi::global_wifi_component != nullptr) {
    snprintf(b, sizeof(b), "\"rssi\":%d,", (int) wifi::global_wifi_component->wifi_rssi());
    j += b;
    auto ips = wifi::global_wifi_component->wifi_sta_ip_addresses();
    char ipbuf[network::IP_ADDRESS_BUFFER_SIZE];
    add_str("ip", ips.empty() ? std::string() : std::string(ips[0].str_to(ipbuf)));
  }
  j += "\"alarm_ok\":";
  j += !this->has_alarm_bits_ ? "null," : ((this->alarm_bits_ & 0x0FU) == 0 ? "true," : "false,");
  add_str("alarm_txt", this->has_alarm_bits_ ? this->active_alarms_da_() : "");
  snprintf(b, sizeof(b), "\"alarm_bits\":%u,", (unsigned) (this->alarm_bits_ & 0x0FU));
  j += b;
  j += "\"hist_h\":[";
  if (this->clock_ != nullptr) {
    ESPTime nt = this->clock_->now();
    if (nt.is_valid()) {
      for (int k = 23; k >= 0; k--) {
        if (k < 23)
          j += ",";
        ESPTime ht = ESPTime::from_epoch_local(nt.timestamp - (time_t) k * 3600);
        uint32_t hk = (uint32_t) ht.year * 1000000U + (uint32_t) ht.month * 10000U +
                      (uint32_t) ht.day_of_month * 100U + (uint32_t) ht.hour;
        int val = -1;
        for (size_t i = 0; i < 24; i++) {
          if (this->hist_.hour_keys[i] == hk && this->hist_.hour_liters[i] != 0xFFFF) {
            val = (int) this->hist_.hour_liters[i];
            break;
          }
        }
        if (val >= 0)
          snprintf(b, sizeof(b), "{\"h\":\"%02u\",\"l\":%d}", (unsigned) ht.hour, val);
        else
          snprintf(b, sizeof(b), "{\"h\":\"%02u\",\"l\":null}", (unsigned) ht.hour);
        j += b;
      }
    }
  }
  j += "],\"hist_d\":[";
  if (this->clock_ != nullptr) {
    ESPTime nt = this->clock_->now();
    if (nt.is_valid()) {
      time_t noon = nt.timestamp - ((int) nt.hour - 12) * 3600;
      for (int k = 6; k >= 0; k--) {
        if (k < 6)
          j += ",";
        ESPTime dt = ESPTime::from_epoch_local(noon - (time_t) k * 86400);
        uint32_t dk = (uint32_t) dt.year * 10000U + (uint32_t) dt.month * 100U + (uint32_t) dt.day_of_month;
        int64_t val = -1;
        for (size_t i = 0; i < 7; i++) {
          if (this->hist_.day_keys[i] == dk) {
            val = (int64_t) this->hist_.day_liters[i];
            break;
          }
        }
        if (val >= 0)
          snprintf(b, sizeof(b), "{\"d\":\"%02u/%02u\",\"l\":%lld}", (unsigned) dt.day_of_month, (unsigned) dt.month,
                   (long long) val);
        else
          snprintf(b, sizeof(b), "{\"d\":\"%02u/%02u\",\"l\":null}", (unsigned) dt.day_of_month, (unsigned) dt.month);
        j += b;
      }
    }
  }
  j += "],\"regs\":[";
  bool first = true;
  for (auto &r : this->registers_) {
    if (!first)
      j += ",";
    first = false;
    j += "{";
    add_str("k", r.key);
    add_str("n", r.label);
    add_str("u", r.unit);
    j += "\"v\":";
    j += r.has_value ? "\"" + json_escape(r.last_text) + "\"" : "null";
    j += "}";
  }
  j += "]}";
  std::lock_guard<std::mutex> lock(this->web_mutex_);
  this->state_json_.swap(j);
}

std::string KmpGateway::web_state_json() {
  std::lock_guard<std::mutex> lock(this->web_mutex_);
  return this->state_json_;
}

}  // namespace esphome::kmp_gateway
