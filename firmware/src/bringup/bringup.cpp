// ============================================================================
// Bring-up (module test) firmware for NUCLEO-F401RE
//   pio run -e bringup -t upload      then      pio device monitor -e bringup
//
// No FreeRTOS, no watchdog, no PLC logic: each module is exercised by hand
// from the serial monitor (ST-LINK VCP, 115200 baud).
//
//   h        help
//   s        I2C scan (expect 0x38 AHT20, 0x40 INA226, 0x76/0x77 BMP280)
//   1..4     toggle relay CH1..CH4 (prints pin level)
//   0        all relays OFF
//   l        ARGB bar colour cycle (white/green/blue/amber/red/off)
//   i        read INA226 bus voltage / current once
//   t        read AHT20 temperature / humidity once
//
// Always on: LD2 blinks at 1Hz; B1 (PC13) and E-Stop (PA0) changes are printed.
// ============================================================================
#include <Arduino.h>
#include <Wire.h>
#include <Adafruit_NeoPixel.h>
#include <Adafruit_AHTX0.h>
#include <INA226.h>

#include "../pins_f401re.h"

#ifndef PLC_RELAY_ACTIVE_LOW
#define PLC_RELAY_ACTIVE_LOW 0
#endif
#ifndef PLC_LED_COUNT
#define PLC_LED_COUNT 20
#endif
#ifndef PLC_LED_BRIGHTNESS
#define PLC_LED_BRIGHTNESS 80
#endif

namespace {

const uint8_t RELAY_PINS[4] = {PIN_DO_RLY_LED, PIN_DO_RLY_FAN_PWR, PIN_DO_RLY_ALARM, PIN_DO_RLY_EXH_HIGH};
const char*   RELAY_NAMES[4] = {"CH1 status light", "CH2 fan power", "CH3 buzzer", "CH4 exhaust 12V"};
bool relay_on[4] = {false, false, false, false};

Adafruit_NeoPixel g_led(PLC_LED_COUNT, PIN_LED_DATA, NEO_GRB + NEO_KHZ800);
Adafruit_AHTX0 g_aht;
INA226 g_ina(0x40);

bool last_b1 = false;
bool last_estop = false;
uint32_t last_blink = 0;
uint8_t led_step = 0;

void write_relay(uint8_t ch, bool on) {
    relay_on[ch] = on;
#if PLC_RELAY_ACTIVE_LOW
    digitalWrite(RELAY_PINS[ch], on ? LOW : HIGH);
#else
    digitalWrite(RELAY_PINS[ch], on ? HIGH : LOW);
#endif
    Serial.print("  ");
    Serial.print(RELAY_NAMES[ch]);
    Serial.print(on ? " -> ON" : " -> OFF");
    Serial.print("  (IN");
    Serial.print(ch + 1);
    Serial.print(" pin = ");
    Serial.print(digitalRead(RELAY_PINS[ch]) ? "HIGH 3.3V" : "LOW 0V");
    Serial.println(")");
}

void print_help() {
    Serial.println();
    Serial.println("=== chamber-plc bring-up (NUCLEO-F401RE) ===");
    Serial.println(" h: help   s: I2C scan   1-4: toggle relay   0: all relays OFF");
    Serial.println(" l: ARGB colour step   i: INA226 read   t: AHT20 read");
    Serial.println(" LD2 blinks 1Hz. B1 / E-Stop changes are printed automatically.");
    Serial.print(" relay trigger: ");
    Serial.println(PLC_RELAY_ACTIVE_LOW ? "LOW (L jumper)" : "HIGH (H jumper)");
}

void i2c_scan() {
    Serial.println("I2C scan (SCL=PB8/D15, SDA=PB9/D14):");
    uint8_t found = 0;
    for (uint8_t addr = 1; addr < 127; ++addr) {
        Wire.beginTransmission(addr);
        if (Wire.endTransmission() == 0) {
            Serial.print("  found 0x");
            if (addr < 16) Serial.print('0');
            Serial.print(addr, HEX);
            if (addr == 0x38) Serial.print("  AHT20");
            if (addr == 0x40) Serial.print("  INA226");
            if (addr == 0x76 || addr == 0x77) Serial.print("  BMP280");
            Serial.println();
            ++found;
        }
    }
    if (found == 0) Serial.println("  nothing found - check 3.3V/GND/SCL/SDA wiring");
}

void led_cycle() {
    static const uint32_t COLORS[] = {0xFFFFFF, 0x00FF00, 0x0000FF, 0xFF8C00, 0xFF0000, 0x000000};
    static const char*    NAMES[]  = {"white (IDLE)", "green (RUN_AUTO)", "blue (PURGE)",
                                      "amber (MANUAL)", "red (FAULT)", "off"};
    g_led.fill(COLORS[led_step]);
    g_led.show();
    Serial.print("ARGB -> ");
    Serial.println(NAMES[led_step]);
    led_step = static_cast<uint8_t>((led_step + 1) % 6);
}

void ina_read() {
    if (!g_ina.begin()) {
        Serial.println("INA226 not responding at 0x40");
        return;
    }
    g_ina.setMaxCurrentShunt(0.8f, 0.1f);   // R100 shunt
    Serial.print("INA226: bus ");
    Serial.print(g_ina.getBusVoltage(), 3);
    Serial.print(" V, current ");
    Serial.print(g_ina.getCurrent_mA(), 1);
    Serial.println(" mA");
}

void aht_read() {
    if (!g_aht.begin()) {
        Serial.println("AHT20 not responding at 0x38");
        return;
    }
    sensors_event_t hum, temp;
    g_aht.getEvent(&hum, &temp);
    Serial.print("AHT20: ");
    Serial.print(temp.temperature, 1);
    Serial.print(" C, ");
    Serial.print(hum.relative_humidity, 1);
    Serial.println(" %RH");
}

void report_inputs(bool force) {
    const bool b1 = digitalRead(PIN_DI_RESET_BTN) == LOW;      // pressed = LOW
    const bool estop = digitalRead(PIN_DI_ESTOP_NC) == HIGH;   // tripped / open = HIGH
    if (force || b1 != last_b1) {
        Serial.print("B1 reset button: ");
        Serial.println(b1 ? "PRESSED" : "released");
    }
    if (force || estop != last_estop) {
        Serial.print("E-Stop (PA0): ");
        Serial.println(estop ? "TRIPPED / OPEN (HIGH)" : "normal / closed (LOW)");
    }
    last_b1 = b1;
    last_estop = estop;
}

} // namespace

void setup() {
    for (uint8_t ch = 0; ch < 4; ++ch) {
        pinMode(RELAY_PINS[ch], OUTPUT);
    }
    for (uint8_t ch = 0; ch < 4; ++ch) {
        relay_on[ch] = false;
#if PLC_RELAY_ACTIVE_LOW
        digitalWrite(RELAY_PINS[ch], HIGH);
#else
        digitalWrite(RELAY_PINS[ch], LOW);
#endif
    }
    pinMode(PIN_DI_ESTOP_NC, INPUT_PULLUP);
    pinMode(PIN_DI_RESET_BTN, INPUT_PULLUP);
    pinMode(PIN_STATUS_LED, OUTPUT);

    g_led.begin();
    g_led.setBrightness(PLC_LED_BRIGHTNESS);
    g_led.clear();
    g_led.show();

    Serial.begin(115200);
    Wire.setSCL(PIN_I2C_SCL);
    Wire.setSDA(PIN_I2C_SDA);
    Wire.begin();

    delay(300);
    print_help();
    report_inputs(true);
}

void loop() {
    if (millis() - last_blink >= 500) {
        last_blink = millis();
        digitalWrite(PIN_STATUS_LED, !digitalRead(PIN_STATUS_LED));
    }

    report_inputs(false);

    while (Serial.available() > 0) {
        const char c = static_cast<char>(Serial.read());
        switch (c) {
            case 'h': case 'H': print_help(); break;
            case 's': case 'S': i2c_scan(); break;
            case 'l': case 'L': led_cycle(); break;
            case 'i': case 'I': ina_read(); break;
            case 't': case 'T': aht_read(); break;
            case '0':
                for (uint8_t ch = 0; ch < 4; ++ch) write_relay(ch, false);
                break;
            case '1': case '2': case '3': case '4': {
                const uint8_t ch = static_cast<uint8_t>(c - '1');
                write_relay(ch, !relay_on[ch]);
                break;
            }
            default: break;
        }
    }
    delay(20);
}
