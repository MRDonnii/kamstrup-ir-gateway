#include "kmp_gateway.h"

#include "esphome/core/defines.h"
#include "esphome/core/hal.h"
#include "esphome/core/helpers.h"
#include "esphome/core/log.h"

#ifdef USE_MQTT
#include "esphome/components/mqtt/mqtt_client.h"
#endif

#include <driver/gpio.h>
#include <driver/uart.h>

#include <cmath>
#include <cstdio>
#include <cstring>

namespace esphome::kmp_gateway {

static const char *const TAG = "kmp_gateway";

static const uint32_t PREF_MAGIC = 0x4B4D5031;  // "KMP1"
static const uint32_t SEARCH_BAUDS[] = {1200, 2400};
static const size_t MAX_REGS_PER_REQUEST = 8;
static const uint32_t GAP_MS = 120;  // pause between requests

struct PinPrefs {
  uint32_t magic;
  int8_t tx;
  int8_t rx;
  uint32_t baud;
  uint8_t multi_ok;
} __attribute__((packed));

static const char *const UNITS[] = {
    "",     "Wh",    "kWh",   "MWh",  "GWh",  "J",    "kJ",      "MJ",       "GJ",       "Cal",     "kCal",
    "Mcal", "Gcal",  "varh",  "kvarh", "Mvarh", "Gvarh", "VAh",     "kVAh",     "MVAh",     "GVAh",    "kW",
    "kW",   "MW",    "GW",    "kvar", "kvar", "Mvar", "Gvar",    "VA",       "kVA",      "MVA",     "GVA",
    "V",    "A",     "kV",    "kA",   "C",    "K",    "l",       "m3",       "l/h",      "m3/h",    "m3xC",
    "ton",  "ton/h", "h",     "hh:mm:ss", "yy:mm:dd", "yyyy:mm:dd", "mm:dd", "", "bar", "RTC", "ASCII",
    "m3 x 10", "ton x 10", "GJ x 10", "minutes", "Bitfield", "s", "ms", "days", "RTC-Q", "Datetime"};

const char *KmpGateway::unit_str_(uint8_t u) {
  if (u < sizeof(UNITS) / sizeof(UNITS[0]))
    return UNITS[u];
  return "";
}

uint16_t KmpGateway::crc16_(const uint8_t *d, size_t n) {
  // CRC-16/CCITT (XModem): poly 0x1021, init 0
  uint16_t crc = 0;
  for (size_t i = 0; i < n; i++) {
    crc ^= (uint16_t) d[i] << 8;
    for (int b = 0; b < 8; b++)
      crc = (crc & 0x8000) ? (crc << 1) ^ 0x1021 : (crc << 1);
  }
  return crc;
}

// Exact decimal text for mantissa * 10^exp, with KMP sign bits.
static std::string kmp_value_text(uint64_t mantissa, uint8_t siex, double *out) {
  bool neg = siex & 0x80;
  bool exp_neg = siex & 0x40;
  int e = siex & 0x3F;
  double v = (double) mantissa * std::pow(10.0, exp_neg ? -e : e);
  if (neg)
    v = -v;
  if (out)
    *out = v;

  char buf[32];
  snprintf(buf, sizeof(buf), "%llu", (unsigned long long) mantissa);
  std::string digits(buf);
  if (!exp_neg) {
    if (mantissa != 0)
      digits.append(e, '0');
  } else if (e > 0) {
    while ((int) digits.size() <= e)
      digits.insert(digits.begin(), '0');
    digits.insert(digits.end() - e, '.');
    while (!digits.empty() && digits.back() == '0')
      digits.pop_back();
    if (!digits.empty() && digits.back() == '.')
      digits.pop_back();
  }
  if (neg && digits != "0")
    digits.insert(digits.begin(), '-');
  return digits;
}

// ---------------------------------------------------------------- setup

void KmpGateway::setup() {
  this->boot_ms_ = millis();
  this->last_read_start_ = millis();
  this->suspect_.assign(this->registers_.size(), NAN);

  this->pref_ = global_preferences->make_preference<PinPrefs>(0x6B6D7067UL, true);  // "kmpg"
  PinPrefs p{};
  if (this->pref_.load(&p) && p.magic == PREF_MAGIC && p.tx >= 0 && p.rx >= 0) {
    this->tx_pin_ = p.tx;
    this->rx_pin_ = p.rx;
    this->baud_ = p.baud;
    this->multi_ok_ = p.multi_ok;
    ESP_LOGI(TAG, "IR pins from flash: TX=%d RX=%d baud=%u", p.tx, p.rx, (unsigned) p.baud);
  }

  // saved interval
  this->settings_pref_ = global_preferences->make_preference<uint32_t>(0x6B6D7069UL, true);  // "kmpi"
  uint32_t iv = 0;
  if (this->settings_pref_.load(&iv) && iv >= 60 && iv <= 86400)
    this->interval_ms_ = iv * 1000;
  // today's start volume
  struct DayPrefs {
    uint32_t key;
    double start;
  } dp{};
  this->day_pref_ = global_preferences->make_preference<DayPrefs>(0x6B6D7064UL, true);  // "kmpd"
  if (this->day_pref_.load(&dp)) {
    this->day_key_ = dp.key;
    this->day_start_ = dp.start;
  }
  this->load_history_();
  this->load_password_();
  this->load_sessions_();
  this->load_net_prefs_();
  this->apply_mqtt_settings_();
  this->web_setup_();

  if (this->pins_known()) {
    if (this->uart_open_(this->tx_pin_, this->rx_pin_, this->baud_)) {
      this->set_status_("Klar");
    } else {
      this->set_status_("Fejl: kunne ikke åbne IR-porten");
    }
  } else {
    this->set_status_("IR-ben ukendte – søger om lidt");
  }
  if (this->pins_text_ != nullptr) {
    char b[48];
    if (this->pins_known())
      snprintf(b, sizeof(b), "TX GPIO%d, RX GPIO%d, %u baud", this->tx_pin_, this->rx_pin_, (unsigned) this->baud_);
    else
      snprintf(b, sizeof(b), "Ukendt");
    this->pins_text_->publish_state(b);
  }
}

void KmpGateway::dump_config() {
  ESP_LOGCONFIG(TAG, "KMP gateway:");
  ESP_LOGCONFIG(TAG, "  UART%d, TX=%d RX=%d, %u baud, interval %us", this->uart_num_, this->tx_pin_, this->rx_pin_,
                (unsigned) this->baud_, (unsigned) (this->interval_ms_ / 1000));
  for (auto &r : this->registers_)
    ESP_LOGCONFIG(TAG, "  Register 0x%04X -> %s%s%s", r.reg, this->mqtt_prefix_.c_str(), r.key.c_str(),
                  r.monotonic ? " (tæller)" : "");
}

// ---------------------------------------------------------------- uart

void KmpGateway::uart_release_pins_() {
  if (this->open_tx_ >= 0)
    gpio_reset_pin((gpio_num_t) this->open_tx_);
  if (this->open_rx_ >= 0)
    gpio_reset_pin((gpio_num_t) this->open_rx_);
  this->open_tx_ = this->open_rx_ = -1;
}

bool KmpGateway::uart_open_(int tx, int rx, uint32_t baud) {
  uart_port_t port = (uart_port_t) this->uart_num_;
  if (!this->uart_ready_) {
    uart_config_t cfg{};
    cfg.baud_rate = (int) baud;
    cfg.data_bits = UART_DATA_8_BITS;
    cfg.parity = UART_PARITY_DISABLE;
    cfg.stop_bits = UART_STOP_BITS_2;
    cfg.flow_ctrl = UART_HW_FLOWCTRL_DISABLE;
    cfg.source_clk = UART_SCLK_DEFAULT;
    if (uart_driver_install(port, 512, 0, 0, nullptr, 0) != ESP_OK) {
      ESP_LOGE(TAG, "uart_driver_install failed");
      return false;
    }
    if (uart_param_config(port, &cfg) != ESP_OK) {
      ESP_LOGE(TAG, "uart_param_config failed");
      return false;
    }
    this->uart_ready_ = true;
  }
  if (tx != this->open_tx_ || rx != this->open_rx_)
    this->uart_release_pins_();
  if (uart_set_pin(port, tx, rx, UART_PIN_NO_CHANGE, UART_PIN_NO_CHANGE) != ESP_OK) {
    ESP_LOGW(TAG, "uart_set_pin TX=%d RX=%d failed", tx, rx);
    return false;
  }
  uart_set_baudrate(port, baud);
  this->cur_baud_ = baud;
  uart_flush_input(port);
  this->open_tx_ = tx;
  this->open_rx_ = rx;
  return true;
}

// ---------------------------------------------------------------- protocol

void KmpGateway::send_request_(const KmpRequest &req) {
  std::vector<uint8_t> body;
  body.push_back(0x3F);  // destination: meter
  body.push_back(req.cid);
  if (req.cid == 0x10) {
    body.push_back((uint8_t) req.regs.size());
    for (uint16_t r : req.regs) {
      body.push_back(r >> 8);
      body.push_back(r & 0xFF);
    }
  }
  uint16_t crc = crc16_(body.data(), body.size());
  body.push_back(crc >> 8);
  body.push_back(crc & 0xFF);

  std::vector<uint8_t> tx;
  tx.push_back(0x80);
  for (uint8_t b : body) {
    if (b == 0x06 || b == 0x0D || b == 0x1B || b == 0x40 || b == 0x80) {
      tx.push_back(0x1B);
      tx.push_back(b ^ 0xFF);
    } else {
      tx.push_back(b);
    }
  }
  tx.push_back(0x0D);

  uart_port_t port = (uart_port_t) this->uart_num_;
  uart_flush_input(port);
  uart_write_bytes(port, (const char *) tx.data(), tx.size());

  this->current_ = req;
  this->waiting_ = true;
  this->in_frame_ = false;
  this->rx_.clear();
  // ~9.2 ms per byte at 1200 baud (11 bits). Response up to ~12 bytes per register.
  uint32_t per_byte_ms = 11000 / this->cur_baud_ + 1;
  uint32_t expected = tx.size() + 12 + 14 * (req.regs.empty() ? 1 : req.regs.size());
  this->deadline_ = millis() + 250 + expected * per_byte_ms;
}

bool KmpGateway::poll_response_() {
  uart_port_t port = (uart_port_t) this->uart_num_;
  size_t avail = 0;
  uart_get_buffered_data_len(port, &avail);
  while (avail > 0) {
    uint8_t buf[64];
    int n = uart_read_bytes(port, buf, std::min(avail, sizeof(buf)), 0);
    if (n <= 0)
      break;
    avail -= n;
    for (int i = 0; i < n; i++) {
      uint8_t c = buf[i];
      if (c == 0x40) {  // start of a response (our own echo starts with 0x80 and is ignored)
        this->in_frame_ = true;
        this->rx_.clear();
        continue;
      }
      if (!this->in_frame_)
        continue;
      if (c == 0x0D) {
        // unstuff
        std::vector<uint8_t> msg;
        for (size_t k = 0; k < this->rx_.size(); k++) {
          if (this->rx_[k] == 0x1B && k + 1 < this->rx_.size()) {
            msg.push_back(this->rx_[k + 1] ^ 0xFF);
            k++;
          } else {
            msg.push_back(this->rx_[k]);
          }
        }
        this->in_frame_ = false;
        this->rx_.clear();
        if (msg.size() >= 4 && crc16_(msg.data(), msg.size() - 2) == (uint16_t) ((msg[msg.size() - 2] << 8) | msg.back())) {
          this->waiting_ = false;
          this->next_send_at_ = millis() + GAP_MS;
          this->handle_frame_(msg.data(), msg.size());
          return true;
        }
        ESP_LOGD(TAG, "Frame with bad CRC (%u bytes) ignored", (unsigned) msg.size());
        continue;
      }
      if (this->rx_.size() < 300)
        this->rx_.push_back(c);
    }
  }
  if ((int32_t) (millis() - this->deadline_) >= 0) {
    this->waiting_ = false;
    this->next_send_at_ = millis() + GAP_MS;
    this->handle_timeout_();
    return true;
  }
  return false;
}

void KmpGateway::handle_frame_(const uint8_t *msg, size_t len) {
  size_t data_end = len - 2;  // strip CRC
  if (msg[0] != 0x3F || msg[1] != this->current_.cid) {
    ESP_LOGD(TAG, "Unexpected frame dest=0x%02X cid=0x%02X", msg[0], msg[1]);
    if (this->job_ == Job::SEARCH) {
      // any valid KMP frame from the meter proves the pins work
    } else {
      return;
    }
  }

  if (this->job_ == Job::SEARCH) {
    this->tx_pin_ = this->open_tx_;
    this->rx_pin_ = this->open_rx_;
    this->baud_ = SEARCH_BAUDS[this->search_baud_idx_];
    this->save_pins_();
    char b[64];
    snprintf(b, sizeof(b), "IR-øje fundet: TX GPIO%d, RX GPIO%d, %u baud", this->tx_pin_, this->rx_pin_,
             (unsigned) this->baud_);
    ESP_LOGI(TAG, "%s", b);
    if (this->pins_text_ != nullptr) {
      snprintf(b, sizeof(b), "TX GPIO%d, RX GPIO%d, %u baud", this->tx_pin_, this->rx_pin_, (unsigned) this->baud_);
      this->pins_text_->publish_state(b);
    }
    this->queue_.clear();
    this->job_got_answer_ = true;
    this->finish_job_();
    this->set_status_("IR-øje fundet");
    this->info_done_ = false;
    this->read_pending_ = true;  // read right away
    return;
  }

  this->job_got_answer_ = true;
  if (this->current_.cid == 0x10 && this->current_.regs.size() == 1 && this->multi_suspect_ && this->multi_ok_) {
    ESP_LOGI(TAG, "Meter answers single registers only - remembering that");
    this->multi_ok_ = false;
  }

  if (this->current_.cid == 0x01) {  // GetType
    char b[64];
    if (data_end >= 6)
      snprintf(b, sizeof(b), "Type %02X%02X, software %02X%02X", msg[2], msg[3], msg[4], msg[5]);
    else
      snprintf(b, sizeof(b), "Type ukendt (%u bytes)", (unsigned) (data_end - 2));
    ESP_LOGI(TAG, "Meter: %s", b);
    if (this->meter_text_ != nullptr) {
      std::string cur = this->meter_text_->has_state() ? this->meter_text_->state : "";
      size_t p = cur.find(" · Serienr.");
      this->meter_text_->publish_state(std::string(b) + (p != std::string::npos ? cur.substr(p) : ""));
    }
    return;
  }
  if (this->current_.cid == 0x02) {  // GetSerialNo
    if (data_end >= 6) {
      uint32_t sn = ((uint32_t) msg[2] << 24) | ((uint32_t) msg[3] << 16) | ((uint32_t) msg[4] << 8) | msg[5];
      ESP_LOGI(TAG, "Serial no: %u", (unsigned) sn);
      if (this->meter_text_ != nullptr) {
        std::string cur = this->meter_text_->has_state() ? this->meter_text_->state : "";
        size_t p = cur.find(" · Serienr.");
        if (p != std::string::npos)
          cur = cur.substr(0, p);
        this->meter_text_->publish_state(cur + " · Serienr. " + to_string(sn));
      }
    }
    return;
  }

  // GetRegister: records of reg(2) unit(1) len(1) siex(1) mantissa(len)
  size_t i = 2;
  while (i + 5 <= data_end) {
    uint16_t reg = (msg[i] << 8) | msg[i + 1];
    uint8_t unit = msg[i + 2];
    uint8_t mlen = msg[i + 3];
    uint8_t siex = msg[i + 4];
    i += 5;
    if (mlen == 0 || i + mlen > data_end)
      break;
    uint64_t mant = 0;
    for (uint8_t k = 0; k < mlen && k < 8; k++)
      mant = (mant << 8) | msg[i + k];
    i += mlen;

    double v = 0;
    std::string txt = kmp_value_text(mant, siex, &v);
    ESP_LOGD(TAG, "Register 0x%04X = %s %s", reg, txt.c_str(), unit_str_(unit));

    if (this->job_ == Job::SCAN) {
      char b[64];
      snprintf(b, sizeof(b), "%u=%s%s%s", reg, txt.c_str(), unit_str_(unit)[0] ? " " : "", unit_str_(unit));
      if (!this->scan_result_.empty())
        this->scan_result_ += "; ";
      this->scan_result_ += b;
      this->scan_found_++;
      continue;
    }

    for (size_t r = 0; r < this->registers_.size(); r++) {
      auto &rs = this->registers_[r];
      if (rs.reg != reg)
        continue;
      if (rs.monotonic) {
        if (v <= 0) {
          this->glitches_++;
          ESP_LOGW(TAG, "%s: ignored value %s (zero)", rs.key.c_str(), txt.c_str());
          continue;
        }
        if (rs.has_value && v < rs.last - 1e-6) {
          this->glitches_++;
          ESP_LOGW(TAG, "%s: ignored value %s (lower than %s)", rs.key.c_str(), txt.c_str(), rs.last_text.c_str());
          continue;
        }
        // a big jump must be seen twice in a row before it is trusted
        if (rs.has_value && v - rs.last > 50.0 * std::max(1.0, std::fabs(rs.last) / 10000.0)) {
          if (std::isnan(this->suspect_[r]) || std::fabs(this->suspect_[r] - v) > 1.0) {
            this->suspect_[r] = v;
            this->glitches_++;
            ESP_LOGW(TAG, "%s: jump to %s held back until confirmed", rs.key.c_str(), txt.c_str());
            continue;
          }
        }
        this->suspect_[r] = NAN;
      }
      rs.has_value = true;
      rs.last = v;
      rs.last_text = txt;
      if (rs.sensor != nullptr)
        rs.sensor->publish_state((float) v);
      if (rs.key == "volume")
        this->update_today_(v);
      if (rs.key == "leak_burst") {
        this->alarm_bits_ = v >= 0 ? (uint32_t) std::llround(v) : 0;
        this->has_alarm_bits_ = true;
        this->publish_mqtt_("alarms", this->active_alarms_code_());
      }
      this->publish_mqtt_(rs.key, txt);
    }
  }
}

void KmpGateway::handle_timeout_() {
  if (this->job_ == Job::SEARCH) {
    this->next_search_pair_();
    return;
  }
  ESP_LOGD(TAG, "No answer to cid 0x%02X (%u registers)", this->current_.cid, (unsigned) this->current_.regs.size());
  // Several registers in one request not answered: retry one by one and remember that
  if (this->current_.cid == 0x10 && this->current_.regs.size() > 1) {
    ESP_LOGI(TAG, "No answer to a multi-register request, retrying one at a time");
    this->multi_suspect_ = true;
    for (auto it = this->current_.regs.rbegin(); it != this->current_.regs.rend(); ++it)
      this->queue_.push_front(KmpRequest{0x10, {*it}});
    // re-split the rest of the queue as well
    std::deque<KmpRequest> q;
    for (auto &r : this->queue_) {
      if (r.cid == 0x10 && r.regs.size() > 1) {
        for (uint16_t g : r.regs)
          q.push_back(KmpRequest{0x10, {g}});
      } else {
        q.push_back(r);
      }
    }
    this->queue_ = q;
  }
}

// ---------------------------------------------------------------- jobs

void KmpGateway::start_job_(Job j) {
  this->job_ = j;
  this->queue_.clear();
  this->waiting_ = false;
  this->job_got_answer_ = false;
  this->next_send_at_ = millis();
  size_t chunk = this->multi_ok_ ? MAX_REGS_PER_REQUEST : 1;

  if (j == Job::READ || j == Job::INFO) {
    if (!this->info_done_) {
      this->queue_.push_back(KmpRequest{0x01, {}});
      this->queue_.push_back(KmpRequest{0x02, {}});
    }
    if (j == Job::READ) {
      this->last_read_start_ = millis();
      KmpRequest req{0x10, {}};
      for (auto &r : this->registers_) {
        req.regs.push_back(r.reg);
        if (req.regs.size() >= chunk) {
          this->queue_.push_back(req);
          req.regs.clear();
        }
      }
      if (!req.regs.empty())
        this->queue_.push_back(req);
      this->set_status_("Aflæser…");
    }
  }
}

void KmpGateway::finish_job_() {
  Job j = this->job_;
  this->job_ = Job::NONE;
  this->queue_.clear();
  this->waiting_ = false;

  if (j == Job::READ || j == Job::INFO) {
    if (this->job_got_answer_) {
      this->info_done_ = true;
      this->first_read_done_ = true;
      if (j == Job::READ) {
        this->reads_ok_++;
        this->last_ok_ms_ = millis();
        this->has_last_ok_ = true;
        this->fail_streak_ = 0;
        if (this->reads_ok_sensor_ != nullptr)
          this->reads_ok_sensor_->publish_state(this->reads_ok_);
        this->set_status_("OK");
      }
      this->save_pins_();  // keeps multi_ok_ learned
    } else if (j == Job::READ) {
      this->reads_failed_++;
      this->fail_streak_++;
      if (this->reads_failed_sensor_ != nullptr)
        this->reads_failed_sensor_->publish_state(this->reads_failed_);
      this->set_status_(this->fail_streak_ >= 3 ? "Intet svar fra måleren (tjek IR-øjet)" : "Intet svar – prøver igen");
    }
    if (this->glitches_sensor_ != nullptr)
      this->glitches_sensor_->publish_state(this->glitches_);
  } else if (j == Job::SCAN) {
    char head[48];
    snprintf(head, sizeof(head), "%u registre: ", this->scan_found_);
    std::string full = std::string(head) + this->scan_result_;
    ESP_LOGI(TAG, "Scan done, %u registers found", this->scan_found_);
    for (size_t p = 0; p < this->scan_result_.size(); p += 200)
      ESP_LOGI(TAG, "scan: %s", this->scan_result_.substr(p, 200).c_str());
    if (this->scan_text_ != nullptr)
      this->scan_text_->publish_state(full.size() > 250 ? full.substr(0, 247) + "..." : full);
#ifdef USE_MQTT
    if (mqtt::global_mqtt_client != nullptr && mqtt::global_mqtt_client->is_connected())
      mqtt::global_mqtt_client->publish(this->gw_topic_("scan"), full, 0, true);
#endif
    this->set_status_(this->scan_found_ ? "Scan færdig" : "Scan: intet svar");
    this->save_pins_();
  }
}

void KmpGateway::read_now() {
  if (!this->pins_known()) {
    this->set_status_("IR-ben ukendte – tryk 'Find IR-øjet'");
    return;
  }
  if (this->job_ != Job::NONE) {
    this->read_pending_ = true;
    return;
  }
  this->start_job_(Job::READ);
}

void KmpGateway::start_scan(uint16_t first, uint16_t last) {
  if (!this->pins_known()) {
    this->set_status_("IR-ben ukendte – tryk 'Find IR-øjet'");
    return;
  }
  if (this->job_ != Job::NONE) {
    this->set_status_("Optaget – prøv igen om lidt");
    return;
  }
  this->start_job_(Job::SCAN);
  this->scan_result_.clear();
  this->scan_found_ = 0;
  size_t chunk = this->multi_ok_ ? MAX_REGS_PER_REQUEST : 1;
  KmpRequest req{0x10, {}};
  for (uint32_t r = first; r <= last; r++) {
    req.regs.push_back((uint16_t) r);
    if (req.regs.size() >= chunk) {
      this->queue_.push_back(req);
      req.regs.clear();
    }
  }
  if (!req.regs.empty())
    this->queue_.push_back(req);
  this->set_status_("Scanner registre (kan tage flere minutter)…");
}

void KmpGateway::start_pin_search() {
  if (this->job_ != Job::NONE && this->job_ != Job::SEARCH) {
    this->queue_.clear();
    this->waiting_ = false;
  }
  if (this->cand_tx_.empty() || this->cand_rx_.empty()) {
    this->set_status_("Ingen kandidat-ben sat op");
    return;
  }
  this->job_ = Job::SEARCH;
  this->queue_.clear();
  this->waiting_ = false;
  this->search_tx_idx_ = 0;
  this->search_rx_idx_ = 0;
  this->search_baud_idx_ = 0;
  this->auto_search_done_ = true;
  this->set_status_("Søger efter IR-øjet (op til ca. 5 min)…");
  // first pair
  this->search_rx_idx_ = (size_t) -1;
  this->next_search_pair_();
}

void KmpGateway::next_search_pair_() {
  const size_t nb = sizeof(SEARCH_BAUDS) / sizeof(SEARCH_BAUDS[0]);
  while (true) {
    this->search_rx_idx_++;
    if (this->search_rx_idx_ >= this->cand_rx_.size()) {
      this->search_rx_idx_ = 0;
      this->search_tx_idx_++;
    }
    if (this->search_tx_idx_ >= this->cand_tx_.size()) {
      this->search_tx_idx_ = 0;
      this->search_baud_idx_++;
    }
    if (this->search_baud_idx_ >= nb) {
      this->job_ = Job::NONE;
      this->uart_release_pins_();
      // go back to the last known pins, if any
      if (this->pins_known())
        this->uart_open_(this->tx_pin_, this->rx_pin_, this->baud_);
      this->set_status_("IR-øjet blev ikke fundet – sidder det på måleren?");
      return;
    }
    int tx = this->cand_tx_[this->search_tx_idx_];
    int rx = this->cand_rx_[this->search_rx_idx_];
    if (tx == rx)
      continue;
    uint32_t baud = SEARCH_BAUDS[this->search_baud_idx_];
    if (!this->uart_open_(tx, rx, baud))
      continue;
    ESP_LOGD(TAG, "Search: TX=%d RX=%d %u baud", tx, rx, (unsigned) baud);
    this->queue_.push_back(KmpRequest{0x01, {}});
    this->next_send_at_ = millis() + 30;
    return;
  }
}

void KmpGateway::forget_pins() {
  this->tx_pin_ = this->rx_pin_ = -1;
  PinPrefs p{};
  this->pref_.save(&p);
  global_preferences->sync();
  if (this->pins_text_ != nullptr)
    this->pins_text_->publish_state("Ukendt");
  this->start_pin_search();
}

void KmpGateway::save_pins_() {
  if (!this->pins_known())
    return;
  PinPrefs p{PREF_MAGIC, (int8_t) this->tx_pin_, (int8_t) this->rx_pin_, this->baud_, (uint8_t) this->multi_ok_};
  PinPrefs old{};
  if (this->pref_.load(&old) && memcmp(&old, &p, sizeof(p)) == 0)
    return;
  this->pref_.save(&p);
  global_preferences->sync();
}

void KmpGateway::set_interval_s(uint32_t s) {
  if (s < 60)
    s = 60;
  if (s > 86400)
    s = 86400;
  this->interval_ms_ = s * 1000;
  this->settings_pref_.save(&s);
  global_preferences->sync();
}

void KmpGateway::set_status_(const std::string &s) {
  if (this->status_text_ != nullptr && (!this->status_text_->has_state() || this->status_text_->state != s))
    this->status_text_->publish_state(s);
  ESP_LOGI(TAG, "Status: %s", s.c_str());
}

void KmpGateway::publish_mqtt_(const std::string &key, const std::string &payload, bool retain) {
#ifdef USE_MQTT
  if (mqtt::global_mqtt_client != nullptr && mqtt::global_mqtt_client->is_connected())
    mqtt::global_mqtt_client->publish(this->mqtt_prefix_ + key, payload, 0, retain);
#endif
}

void KmpGateway::republish_all_() {
  for (auto &r : this->registers_)
    if (r.has_value)
      this->publish_mqtt_(r.key, r.last_text);
  if (this->has_alarm_bits_)
    this->publish_mqtt_("alarms", this->active_alarms_code_());
}

std::string KmpGateway::active_alarms_code_() const {
  uint32_t a = this->alarm_bits_ & 0x0FU;
  if (a == 0)
    return "OK";
  std::string s;
  auto add = [&](const char *w) {
    if (!s.empty())
      s += ",";
    s += w;
  };
  if (a & 0x01U)
    add("DRY");
  if (a & 0x02U)
    add("REVERSE");
  if (a & 0x04U)
    add("LEAK");
  if (a & 0x08U)
    add("BURST");
  return s;
}

std::string KmpGateway::active_alarms_da_() const {
  uint32_t a = this->alarm_bits_ & 0x0FU;
  if (a == 0)
    return "Ingen";
  std::string s;
  auto add = [&](const char *w) {
    if (!s.empty())
      s += ", ";
    s += w;
  };
  if (a & 0x01U)
    add("Tør måler");
  if (a & 0x02U)
    add("Baglæns vandstrøm");
  if (a & 0x04U)
    add("Lækage");
  if (a & 0x08U)
    add("Rørsprængning");
  return s;
}

// ---------------------------------------------------------------- loop

void KmpGateway::loop() {
  uint32_t now = millis();
  this->process_web_requests_();
  if (now - this->state_built_at_ >= 1000) {
    this->state_built_at_ = now;
    this->build_state_json_();
    this->build_settings_json_();
  }
  this->network_loop_();

  if (this->job_ == Job::NONE) {
    if (!this->pins_known()) {
      if (!this->auto_search_done_ && now - this->boot_ms_ > 20000)
        this->start_pin_search();
      return;
    }
    bool due;
    if (this->first_read_done_) {
      due = now - this->last_read_start_ >= this->interval_ms_;
    } else {
      // until the first good reading: try 10 s after boot, then every minute
      bool never_tried = this->reads_ok_ == 0 && this->reads_failed_ == 0;
      due = now - this->boot_ms_ > 10000 && (never_tried || now - this->last_read_start_ >= 60000);
    }
    if (this->read_pending_ || due) {
      this->read_pending_ = false;
      this->start_job_(Job::READ);
    }
    return;
  }

  if (this->waiting_) {
    this->poll_response_();
    return;
  }
  if (this->job_ == Job::NONE)
    return;
  if (this->queue_.empty()) {
    if (this->job_ != Job::SEARCH)
      this->finish_job_();
    return;
  }
  if ((int32_t) (now - this->next_send_at_) < 0)
    return;
  KmpRequest req = this->queue_.front();
  this->queue_.pop_front();
  this->send_request_(req);
}

}  // namespace esphome::kmp_gateway
