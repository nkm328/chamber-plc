#pragma once

#include <cstdint>

namespace plc {

enum class State : uint16_t {
    IDLE     = 0,
    RUN_AUTO = 1,
    PURGE    = 2,
    MANUAL   = 3,
    FAULT    = 9,
};

enum FaultBits : uint16_t {
    FAULT_NONE           = 0x0000,
    FAULT_ESTOP          = 0x0001, // E-Stop NC opened or broken wire
    FAULT_OVERTEMP       = 0x0002, // Chamber temp >= overtemp_lim
    FAULT_SENSOR_TIMEOUT = 0x0004, // BME680 / INA226 I2C timeout
    FAULT_OVERCURRENT    = 0x0008, // Fan branch current >= overcurr_ma
    FAULT_FAN_OPEN       = 0x0010, // Fan power ON but current < 30mA
};

struct RawInputs {
    bool estop_nc_open     = false; // true when B-contact NC is open (tripped/wire break)
    bool reset_btn_pressed = false; // true when physical reset button pressed

    int16_t  temp_x10      = 250;   // 0.1 degC (25.0C)
    uint16_t humid_x10     = 450;   // 0.1 %RH
    uint16_t voc_index     = 50;    // 0..500
    uint16_t curr_ma       = 0;     // 12V rail current in mA
    bool     sensor_ok     = true;  // false if I2C poll failed
};

struct Outputs {
    bool ch1_led      = false; // 5V ARGB status light bar power (via LM2596 5V)
    bool ch2_fan_pwr  = false;
    bool ch3_alarm    = false;
    bool ch4_exh_high = false; // false=7.5V low-noise, true=12V max exhaust
    uint8_t exh_pwm_pct = 0;   // 0..100% (0/50/100 in 3-step mode, or continuous PID)
};

struct Config {
    // Chamber temperature hold (A1 open-frame printer in an enclosure, PLA/PETG):
    //   keep the chamber below ~35C to avoid PLA heat creep / soft parts.
    int16_t  auto_start_temp_x10 = 300;  // 30.0C auto-enter RUN_AUTO (7.5V low-noise exhaust)
    int16_t  target_temp_x10     = 350;  // 35.0C switch exhaust to 12V max (hold limit)
    int16_t  temp_hyst_x10       = 20;   // 2.0C hysteresis (12V -> 7.5V at <= 33.0C)
    int16_t  overtemp_lim_x10    = 500;  // 50.0C FAULT (emergency max exhaust + alarm)
    uint16_t auto_stop_sec       = 300;  // auto-started run ends after 5 min at <= start - hyst (28.0C)
    uint16_t voc_lim             = 180;  // VOC high-speed threshold
    uint16_t voc_hyst            = 25;   // VOC hysteresis
    uint16_t overcurr_ma         = 700;  // 0.7A FAULT cutoff (fan branch, INA226 R100 max ~0.82A)
    uint16_t fan_open_min_ma     = 30;   // <30mA when fan ON -> fan open fault
    uint16_t purge_sec           = 300;  // 5 minutes post-print purge
    uint16_t hmi_timeout_ms      = 10000;// 10s manual-mode heartbeat timeout
    uint16_t sensor_fail_limit   = 5;    // consecutive failed scans -> fault
    uint16_t fan_open_delay_ms   = 3000; // 3s grace time after turning fan ON
};

struct HmiCoils {
    bool auto_mode    = true;
    bool cmd_run      = false;
    bool cmd_purge    = false;
    bool cmd_reset    = false;
    bool man_led      = false;
    bool man_fan_pwr  = false;
    bool man_alarm    = false;
    bool man_exh_high = false;
};

struct Snapshot {
    State    state          = State::IDLE;
    uint16_t fault_mask     = FAULT_NONE;
    int16_t  temp_x10       = 250;
    uint16_t humid_x10      = 450;
    uint16_t voc_index      = 50;
    uint16_t curr_ma        = 0;
    uint16_t di_bits        = 0;
    uint16_t do_bits        = 0;
    uint16_t exh_pwm_pct    = 0;
    uint16_t purge_rem_s    = 0;
    Outputs  outputs{};
};

} // namespace plc
