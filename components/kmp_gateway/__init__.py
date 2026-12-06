import esphome.codegen as cg
import esphome.config_validation as cv
from esphome.core import CORE
from esphome.components import sensor, text_sensor, time, web_server_base
from esphome.const import CONF_ID, STATE_CLASS_TOTAL_INCREASING

CODEOWNERS = []
DEPENDENCIES = ["network"]
AUTO_LOAD = ["sensor", "text_sensor", "web_server_base"]

kmp_ns = cg.esphome_ns.namespace("kmp_gateway")
KmpGateway = kmp_ns.class_("KmpGateway", cg.Component)

CONF_TX_PIN = "tx_pin"
CONF_RX_PIN = "rx_pin"
CONF_BAUD = "baud_rate"
CONF_UART_NUM = "uart_num"
CONF_CAND_TX = "candidate_tx_pins"
CONF_CAND_RX = "candidate_rx_pins"
CONF_ROOT = "mqtt_root"
CONF_REGISTERS = "registers"
CONF_REGISTER = "register"
CONF_KEY = "key"
CONF_MONOTONIC = "monotonic"
CONF_WEB_BASE = "web_server_base_id"

# ESP32 (classic). Flash pins 6-11 and UART0 (1/3) are never touched.
# Arduino's Serial2 default (RX16/TX17) is tried first.
DEFAULT_TX = [17, 16, 4, 5, 13, 14, 18, 19, 21, 22, 23, 25, 26, 27, 32, 33, 2, 15, 12]
DEFAULT_RX = [16, 17, 4, 5, 13, 14, 18, 19, 21, 22, 23, 25, 26, 27, 32, 33, 34, 35, 36, 39, 2, 15, 12]

REGISTER_SCHEMA = sensor.sensor_schema().extend(
    {
        cv.Required(CONF_REGISTER): cv.hex_uint16_t,
        cv.Required(CONF_KEY): cv.string,
        cv.Optional(CONF_MONOTONIC, default=False): cv.boolean,
    }
)

CONFIG_SCHEMA = cv.Schema(
    {
        cv.GenerateID(): cv.declare_id(KmpGateway),
        cv.Optional(CONF_TX_PIN, default=-1): cv.int_range(-1, 33),
        cv.Optional(CONF_RX_PIN, default=-1): cv.int_range(-1, 39),
        cv.Optional(CONF_BAUD, default=1200): cv.one_of(1200, 2400, 9600, int=True),
        cv.Optional(CONF_UART_NUM, default=2): cv.int_range(1, 2),
        cv.Optional(CONF_CAND_TX, default=DEFAULT_TX): cv.ensure_list(cv.int_range(0, 33)),
        cv.Optional(CONF_CAND_RX, default=DEFAULT_RX): cv.ensure_list(cv.int_range(0, 39)),
        cv.Optional(CONF_ROOT, default="kamstir"): cv.string,
        cv.Optional(CONF_REGISTERS, default=[]): cv.ensure_list(REGISTER_SCHEMA),
        cv.GenerateID(CONF_WEB_BASE): cv.use_id(web_server_base.WebServerBase),
        cv.Optional("time_id"): cv.use_id(time.RealTimeClock),
        cv.Optional("version", default=""): cv.string,
        cv.Required("web_password"): cv.string,
        cv.Optional("read_interval", default="15min"): cv.All(
            cv.positive_time_period_seconds, cv.Range(min=cv.TimePeriod(seconds=60), max=cv.TimePeriod(seconds=86400))
        ),
        cv.Optional("status"): text_sensor.text_sensor_schema(),
        cv.Optional("ir_pins"): text_sensor.text_sensor_schema(),
        cv.Optional("meter_info"): text_sensor.text_sensor_schema(),
        cv.Optional("scan_result"): text_sensor.text_sensor_schema(),
        cv.Optional("reads_ok"): sensor.sensor_schema(
            accuracy_decimals=0, state_class=STATE_CLASS_TOTAL_INCREASING
        ),
        cv.Optional("reads_failed"): sensor.sensor_schema(
            accuracy_decimals=0, state_class=STATE_CLASS_TOTAL_INCREASING
        ),
        cv.Optional("glitches"): sensor.sensor_schema(
            accuracy_decimals=0, state_class=STATE_CLASS_TOTAL_INCREASING
        ),
    }
).extend(cv.COMPONENT_SCHEMA)


def _validate_pins(config):
    for p in (6, 7, 8, 9, 10, 11, 1, 3):
        if p in config[CONF_CAND_TX] or p in config[CONF_CAND_RX]:
            raise cv.Invalid(f"GPIO{p} is reserved (flash/USB serial) and cannot be a candidate")
    if any(p >= 34 for p in config[CONF_CAND_TX]):
        raise cv.Invalid("GPIO34-39 are input only and cannot transmit")
    return config


CONFIG_SCHEMA = cv.All(CONFIG_SCHEMA, _validate_pins)


async def to_code(config):
    var = cg.new_Pvariable(config[CONF_ID])
    await cg.register_component(var, config)
    cg.add(var.set_default_pins(config[CONF_TX_PIN], config[CONF_RX_PIN]))
    cg.add(var.set_baud_rate(config[CONF_BAUD]))
    cg.add(var.set_uart_num(config[CONF_UART_NUM]))
    cg.add(var.set_mqtt_root(config[CONF_ROOT]))
    mq = CORE.config.get("mqtt") or {}
    cg.add(var.set_mqtt_defaults(str(mq.get("broker", "")), int(mq.get("port", 1883)), str(mq.get("username", ""))))
    cg.add(var.set_version(config["version"]))
    cg.add(var.set_default_password(config["web_password"]))
    cg.add(var.set_default_interval(config["read_interval"].total_seconds))
    if "time_id" in config:
        t = await cg.get_variable(config["time_id"])
        cg.add(var.set_time(t))
    await cg.get_variable(config[CONF_WEB_BASE])
    for p in config[CONF_CAND_TX]:
        cg.add(var.add_candidate_tx(p))
    for p in config[CONF_CAND_RX]:
        cg.add(var.add_candidate_rx(p))
    for r in config[CONF_REGISTERS]:
        s = await sensor.new_sensor(r)
        unit = r.get("unit_of_measurement", "")
        cg.add(var.add_register(r[CONF_REGISTER], r[CONF_KEY], r[CONF_MONOTONIC], s, str(r.get("name", r[CONF_KEY])), unit))
    for key, setter in (
        ("status", "set_status_text"),
        ("ir_pins", "set_pins_text"),
        ("meter_info", "set_meter_text"),
        ("scan_result", "set_scan_text"),
    ):
        if key in config:
            t = await text_sensor.new_text_sensor(config[key])
            cg.add(getattr(var, setter)(t))
    for key, setter in (
        ("reads_ok", "set_reads_ok_sensor"),
        ("reads_failed", "set_reads_failed_sensor"),
        ("glitches", "set_glitches_sensor"),
    ):
        if key in config:
            s = await sensor.new_sensor(config[key])
            cg.add(getattr(var, setter)(s))
