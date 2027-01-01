#pragma once

#include <Arduino.h>

// ============================================================================
// NUCLEO-F401RE Pin Definitions (Bambu Lab A1 Chamber PLC)
//  - STM32F401RET6: Cortex-M4F 84MHz, 512KB Flash, 96KB RAM
//  - On-board ST-LINK/V2-1: SWD upload/debug + Virtual COM Port (USART2)
//  - Reserved by the board, do NOT use: PA2/PA3 (ST-LINK VCP), PA13/PA14 (SWD)
//  - Header names in comments: Arduino (Dx/Ax) or Morpho (CN7/CN10 pin)
// ============================================================================

// Digital Inputs (internal pull-up)
constexpr uint8_t PIN_DI_ESTOP_NC  = PA0;   // A0     : E-Stop NC contact -> GND (HIGH = tripped/wire break)
constexpr uint8_t PIN_DI_RESET_BTN = PC13;  // B1     : On-board blue USER button (LOW = pressed, ext. pull-up)

// Digital Outputs (4CH Optocoupler Isolated Relay Module)
// Trigger polarity follows PLC_RELAY_ACTIVE_LOW (set per module jumper in platformio.ini)
constexpr uint8_t PIN_DO_RLY_LED      = PB0;   // A3     : CH1 ARGB light bar 5V power (12V -> LM2596 5V)
constexpr uint8_t PIN_DO_RLY_FAN_PWR  = PB1;   // CN10-24: CH2 12V Fan Main Power Interlock
constexpr uint8_t PIN_DO_RLY_ALARM    = PB2;   // CN10-22: CH3 12V Buzzer / Alarm Lamp
constexpr uint8_t PIN_DO_RLY_EXH_HIGH = PB10;  // D6     : CH4 Exhaust 7.5V (NC) <-> 12V (NO)

// ARGB (WS2812B-type) status light bar data line -> 330R series -> bar Din
constexpr uint8_t PIN_LED_DATA = PA7;        // D11

// Optional 25kHz MOSFET PWM Output (TIM1_CH1)
constexpr uint8_t PIN_PWM_EXHAUST = PA8;     // D7

// I2C1 on Arduino header (AHT20 0x38 + INA226 0x40; BMP280 0x76/0x77 unused)
constexpr uint8_t PIN_I2C_SCL = PB8;         // D15
constexpr uint8_t PIN_I2C_SDA = PB9;         // D14

// Optional RS-485 (USART1, MAX3485 3.3V transceiver) - enabled by PLC_ENABLE_RS485=1
constexpr uint8_t PIN_RS485_TX = PA9;        // D8
constexpr uint8_t PIN_RS485_RX = PA10;       // D2
constexpr uint8_t PIN_RS485_DE = PA11;       // CN10-14: HIGH = transmit, LOW = receive

// Status LED (on-board green LD2, active-high)
constexpr uint8_t PIN_STATUS_LED = PA5;      // D13
