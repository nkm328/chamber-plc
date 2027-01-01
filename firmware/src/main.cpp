#include <Arduino.h>
#include <Wire.h>
#include <IWatchdog.h>
#include <STM32FreeRTOS.h>
#include <Adafruit_AHTX0.h>
#include <INA226.h>
#include <Adafruit_NeoPixel.h>

#include "pins_f401re.h"
#include "plc_fsm.h"
#include "modbus_rtu.h"

#ifndef PLC_RELAY_ACTIVE_LOW
#define PLC_RELAY_ACTIVE_LOW 1
#endif

// ARGB status light bar: number of LEDs used and brightness cap (0..255).
// Brightness is capped to keep 5V current low (max ~60mA/LED at full white).
#ifndef PLC_LED_COUNT
#define PLC_LED_COUNT 20
#endif
#ifndef PLC_LED_BRIGHTNESS
#define PLC_LED_BRIGHTNESS 80
#endif

// RS-485 transceiver is optional; Modbus RTU always runs on the ST-LINK VCP (Serial).
#ifndef PLC_ENABLE_RS485
#define PLC_ENABLE_RS485 0
#endif

namespace {

constexpr uint8_t  MODBUS_SLAVE_ID = 1;
constexpr uint32_t SCAN_PERIOD_MS  = 100;  // 10Hz deterministic PLC scan cycle
constexpr uint32_t WDT_TIMEOUT_US  = 2000000; // 2.0s Hardware Independent Watchdog
// Sensor dead time: if the sensor task has not refreshed the shared values
// within this window (task stuck, I2C bus lock-up, ...), the data is treated
// as invalid -> sensor_ok=false -> FAULT_SENSOR_TIMEOUT after sensor_fail_limit scans.
#ifndef PLC_SENSOR_DEADTIME_MS
#define PLC_SENSOR_DEADTIME_MS 1500   // 3 sensor polls (500ms each)
#endif
constexpr uint32_t SENSOR_DEADTIME_MS = PLC_SENSOR_DEADTIME_MS;

plc::PlcController g_plc;
plc::ModbusRtuSlave g_modbus(MODBUS_SLAVE_ID, g_plc);
SemaphoreHandle_t g_plc_mutex = nullptr;

Adafruit_AHTX0 g_aht;  // AHT20 temp/humidity (0x38). BMP280 on the same module is unused.
INA226 g_ina(0x40);
bool g_aht_ready = false;
bool g_ina_ready = false;

Adafruit_NeoPixel g_led(PLC_LED_COUNT, PIN_LED_DATA, NEO_GRB + NEO_KHZ800);

#if PLC_ENABLE_RS485
HardwareSerial SerialRS485(PIN_RS485_RX, PIN_RS485_TX);
#endif

struct SharedSensors {
    int16_t  temp_x10  = 250;
    uint16_t humid_x10 = 450;
    uint16_t voc_index = 0;  // No VOC sensor fitted (AHT20): VOC exhaust condition never triggers
    uint16_t curr_ma   = 0;
    bool     ok        = false;
    uint32_t stamp_ms  = 0;     // millis() of the last sensor-task update
} g_sensors;

inline void write_relay(uint8_t pin, bool on) {
#if PLC_RELAY_ACTIVE_LOW
    digitalWrite(pin, on ? LOW : HIGH);
#else
    digitalWrite(pin, on ? HIGH : LOW);
#endif
}

void apply_outputs(const plc::Outputs& out) {
    write_relay(PIN_DO_RLY_LED,      out.ch1_led);
    write_relay(PIN_DO_RLY_FAN_PWR,  out.ch2_fan_pwr);
    write_relay(PIN_DO_RLY_ALARM,    out.ch3_alarm);
    write_relay(PIN_DO_RLY_EXH_HIGH, out.ch4_exh_high);

    const uint32_t pwm_val = (static_cast<uint32_t>(out.exh_pwm_pct) * 255U) / 100U;
    analogWrite(PIN_PWM_EXHAUST, pwm_val);
}

// Status light colour per PLC state (0xRRGGBB)
uint32_t state_color(plc::State st) {
    switch (st) {
        case plc::State::IDLE:     return 0xFFFFFF; // white
        case plc::State::RUN_AUTO: return 0x00FF00; // green
        case plc::State::PURGE:    return 0x0000FF; // blue
        case plc::State::MANUAL:   return 0xFF8C00; // amber
        case plc::State::FAULT:    return 0xFF0000; // red
    }
    return 0;
}

// Refresh the ARGB bar only when needed: colour change, or shortly after CH1
// re-powers the bar (LEDs come up blank). show() disables interrupts for
// ~30us per LED, so frequent refreshes could drop Modbus UART bytes.
void update_status_light(const plc::Snapshot& snap) {
    constexpr uint32_t NONE = 0xFF000000;
    static uint32_t sent_color = NONE;
    static bool     prev_power = false;
    static uint8_t  settle_scans = 0;

    const bool power = snap.outputs.ch1_led;
    if (power && !prev_power) {
        settle_scans = 2;      // wait ~200ms for the 5V rail to come up
        sent_color = NONE;
    }
    prev_power = power;
    if (!power) {
        sent_color = NONE;
        return;
    }
    if (settle_scans > 0) {
        --settle_scans;
        return;
    }
    const uint32_t color = state_color(snap.state);
    if (color != sent_color) {
        g_led.fill(color);
        g_led.show();
        sent_color = color;
    }
}

// FreeRTOS Task 1: Deterministic 100ms PLC Scan Cycle + Watchdog Kick
void task_plc_scan(void*) {
    TickType_t last_wake = xTaskGetTickCount();
    uint8_t hb_div = 0;

    for (;;) {
        plc::RawInputs raw{};
        raw.estop_nc_open     = (digitalRead(PIN_DI_ESTOP_NC)  == HIGH);
        raw.reset_btn_pressed = (digitalRead(PIN_DI_RESET_BTN) == LOW);

        if (xSemaphoreTake(g_plc_mutex, pdMS_TO_TICKS(20)) == pdTRUE) {
            raw.temp_x10  = g_sensors.temp_x10;
            raw.humid_x10 = g_sensors.humid_x10;
            raw.voc_index = g_sensors.voc_index;
            raw.curr_ma   = g_sensors.curr_ma;
            // Stale data (sensor task stuck, e.g. I2C bus lock-up) counts as a failure
            raw.sensor_ok = g_sensors.ok &&
                            (millis() - g_sensors.stamp_ms) < SENSOR_DEADTIME_MS;

            const plc::Snapshot snap = g_plc.tick(raw, SCAN_PERIOD_MS);
            apply_outputs(snap.outputs);
            xSemaphoreGive(g_plc_mutex);
            update_status_light(snap);
        }

        // 1Hz status heartbeat LED (LD2 / PA5)
        if (++hb_div >= 5) {
            hb_div = 0;
            digitalWrite(PIN_STATUS_LED, !digitalRead(PIN_STATUS_LED));
        }

        IWatchdog.reload();
        vTaskDelayUntil(&last_wake, pdMS_TO_TICKS(SCAN_PERIOD_MS));
    }
}

// FreeRTOS Task 2: I2C Sensor Polling (AHT20 + INA226, 500ms period)
void task_sensors(void*) {
    for (;;) {
        bool ok = false;
        int16_t  t_x10 = g_sensors.temp_x10;
        uint16_t h_x10 = g_sensors.humid_x10;
        uint16_t curr  = g_sensors.curr_ma;

        sensors_event_t ev_humid;
        sensors_event_t ev_temp;
        if (g_aht_ready && g_aht.getEvent(&ev_humid, &ev_temp)) {
            t_x10 = static_cast<int16_t>(ev_temp.temperature * 10.0f);
            h_x10 = static_cast<uint16_t>(ev_humid.relative_humidity * 10.0f);
            ok = true;
        }

        // INA226 failure is reported as a sensor fault, not as a false "fan open"
        const bool ina_ok = g_ina_ready && g_ina.isConnected();
        if (ina_ok) {
            const float ma = g_ina.getCurrent_mA();
            curr = (ma > 0.0f) ? static_cast<uint16_t>(ma) : 0;
        }
        ok = ok && ina_ok;

        if (xSemaphoreTake(g_plc_mutex, pdMS_TO_TICKS(20)) == pdTRUE) {
            g_sensors.temp_x10  = t_x10;
            g_sensors.humid_x10 = h_x10;
            g_sensors.curr_ma   = curr;
            g_sensors.ok        = ok;
            g_sensors.stamp_ms  = millis();
            xSemaphoreGive(g_plc_mutex);
        }

        vTaskDelay(pdMS_TO_TICKS(500));
    }
}

// FreeRTOS Task 3: Modbus RTU Slave on ST-LINK VCP (Serial = USART2) and optional RS-485 (USART1)
void process_modbus_stream(Stream& io, bool rs485_dir_ctrl) {
    static uint8_t rx_buf[64];
    static uint8_t tx_buf[64];
    std::size_t len = 0;
    uint32_t last_rx = millis();

    while (io.available() > 0 && len < sizeof(rx_buf)) {
        rx_buf[len++] = static_cast<uint8_t>(io.read());
        last_rx = millis();
        // Wait briefly for inter-byte arrival (Modbus 3.5 char silence ~1-3ms)
        while (io.available() == 0 && (millis() - last_rx) < 4) {
            delay(1);
        }
    }

    if (len < 8) return;

    std::size_t resp_len = 0;
    if (xSemaphoreTake(g_plc_mutex, pdMS_TO_TICKS(20)) == pdTRUE) {
        resp_len = g_modbus.handle_frame(rx_buf, len, tx_buf, sizeof(tx_buf));
        xSemaphoreGive(g_plc_mutex);
    }

    if (resp_len > 0) {
        if (rs485_dir_ctrl) {
            digitalWrite(PIN_RS485_DE, HIGH);
            delayMicroseconds(50);
        }
        io.write(tx_buf, resp_len);
        io.flush();
        if (rs485_dir_ctrl) {
            delayMicroseconds(50);
            digitalWrite(PIN_RS485_DE, LOW);
        }
    }
}

void task_modbus(void*) {
    for (;;) {
#if PLC_ENABLE_RS485
        if (SerialRS485.available() > 0) {
            process_modbus_stream(SerialRS485, true);
        }
#endif
        if (Serial.available() > 0) {
            process_modbus_stream(Serial, false);
        }
        vTaskDelay(pdMS_TO_TICKS(5));
    }
}

} // namespace

void setup() {
    pinMode(PIN_DI_ESTOP_NC,  INPUT_PULLUP);
    pinMode(PIN_DI_RESET_BTN, INPUT_PULLUP);

    pinMode(PIN_DO_RLY_LED,      OUTPUT);
    pinMode(PIN_DO_RLY_FAN_PWR,  OUTPUT);
    pinMode(PIN_DO_RLY_ALARM,    OUTPUT);
    pinMode(PIN_DO_RLY_EXH_HIGH, OUTPUT);
    pinMode(PIN_PWM_EXHAUST,     OUTPUT);
    pinMode(PIN_STATUS_LED,      OUTPUT);

    // Safe default state before scheduler starts
    apply_outputs(plc::Outputs{});
    g_led.begin();                 // data line idles LOW
    g_led.setBrightness(PLC_LED_BRIGHTNESS);
    g_led.clear();
    digitalWrite(PIN_STATUS_LED, LOW);

#if PLC_ENABLE_RS485
    pinMode(PIN_RS485_DE, OUTPUT);
    digitalWrite(PIN_RS485_DE, LOW);
#endif

    analogWriteFrequency(25000); // 25kHz ultrasonic PWM for optional MOSFET control

    Serial.begin(115200);  // ST-LINK Virtual COM Port (USART2, PA2/PA3)
#if PLC_ENABLE_RS485
    SerialRS485.begin(115200);
#endif

    Wire.setSCL(PIN_I2C_SCL);
    Wire.setSDA(PIN_I2C_SDA);
    Wire.begin();

    g_aht_ready = g_aht.begin();  // AHT20 default address 0x38

    g_ina_ready = g_ina.begin();
    if (g_ina_ready) {
        // R100 (0.1 ohm) shunt module: full scale 81.92mV / 0.1 = ~0.82A.
        // INA226 sits on the fan branch only (after relay CH2), not the whole 12V rail.
        g_ina.setMaxCurrentShunt(0.8f, 0.1f);
    }

    g_plc_mutex = xSemaphoreCreateMutex();

    IWatchdog.begin(WDT_TIMEOUT_US);

    xTaskCreate(task_plc_scan, "plc_scan", 512, nullptr, 3, nullptr);
    xTaskCreate(task_sensors,  "sensors",  512, nullptr, 2, nullptr);
    xTaskCreate(task_modbus,   "modbus",   512, nullptr, 2, nullptr);

    vTaskStartScheduler();
}

void loop() {
    // Unused under FreeRTOS
}
