#pragma once

#include <Arduino.h>

// ============================================================================
// STM32F411CEU6 BlackPill Pin Definitions (Bambu Lab A1 Chamber PLC)
// ============================================================================

// Digital Inputs (internal pull-up)
constexpr uint8_t PIN_DI_ESTOP_NC  = PA0;  // B-contact NC -> GND (HIGH = tripped/wire break)
constexpr uint8_t PIN_DI_DOOR_SW   = PA1;  // MC-38 reed switch -> GND (HIGH = door open)
constexpr uint8_t PIN_DI_RESET_BTN = PA2;  // Momentary tactile -> GND (LOW = pressed)

// Digital Outputs (4CH Optocoupler Isolated Relay Module, Active-Low by default)
constexpr uint8_t PIN_DO_RLY_LED      = PB0;   // CH1: 12V COB LED
constexpr uint8_t PIN_DO_RLY_FAN_PWR  = PB1;   // CH2: 12V Fan Main Power Interlock
constexpr uint8_t PIN_DO_RLY_ALARM    = PB2;   // CH3: 12V Buzzer / Alarm Lamp
constexpr uint8_t PIN_DO_RLY_EXH_HIGH = PB10;  // CH4: Exhaust 7.5V (NC) <-> 12V (NO)

// Optional 25kHz MOSFET PWM Output (TIM1_CH1)
constexpr uint8_t PIN_PWM_EXHAUST = PA8;

// I2C1 (BME680 0x76 + INA226 0x40)
constexpr uint8_t PIN_I2C_SCL = PB6;
constexpr uint8_t PIN_I2C_SDA = PB7;

// RS-485 MAX485 (USART1)
constexpr uint8_t PIN_RS485_TX = PA9;
constexpr uint8_t PIN_RS485_RX = PA10;
constexpr uint8_t PIN_RS485_DE = PA11;  // HIGH = transmit, LOW = receive

// Status LED (BlackPill onboard active-low LED)
constexpr uint8_t PIN_STATUS_LED = PC13;
