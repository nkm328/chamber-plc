#include <cassert>
#include <cstdio>
#include <cstring>
#include "plc_fsm.h"
#include "modbus_rtu.h"

using namespace plc;

static void test_idle_light_and_auto_run() {
    PlcController ctrl;
    RawInputs in{};
    in.temp_x10 = 240;
    in.curr_ma  = 0;

    // IDLE: status light OFF by default, follows HMI lamp coil
    auto s = ctrl.tick(in, 100);
    assert(s.state == State::IDLE);
    assert(s.outputs.ch1_led == false);
    assert(s.outputs.ch2_fan_pwr == false);
    ctrl.coils().man_led = true;
    s = ctrl.tick(in, 100);
    assert(s.outputs.ch1_led == true);
    ctrl.coils().man_led = false;

    // Temp reaches 30.0C -> auto-enters RUN_AUTO (status light always ON)
    in.temp_x10 = 310;
    in.curr_ma  = 220;
    s = ctrl.tick(in, 100);
    assert(s.state == State::RUN_AUTO);
    assert(s.outputs.ch1_led == true);
    assert(s.outputs.ch2_fan_pwr == true);
    assert(s.outputs.ch4_exh_high == false);
    assert(s.exh_pwm_pct == 50);

    // Temp hits target 35.0C -> CH4 switches to 12V high speed
    in.temp_x10 = 355;
    s = ctrl.tick(in, 100);
    assert(s.outputs.ch4_exh_high == true);
    assert(s.exh_pwm_pct == 100);

    // Hysteresis check: 34.0C (> 35.0 - 2.0) stays HIGH
    in.temp_x10 = 340;
    s = ctrl.tick(in, 100);
    assert(s.outputs.ch4_exh_high == true);

    // Drops to 32.5C (<= 33.0C) -> returns to 7.5V low-noise speed
    in.temp_x10 = 325;
    s = ctrl.tick(in, 100);
    assert(s.outputs.ch4_exh_high == false);
    std::printf("[PASS] test_idle_light_and_auto_run\n");
}

static void test_estop_nc_latch_and_reset() {
    PlcController ctrl;
    RawInputs in{};
    in.temp_x10 = 350;
    in.curr_ma  = 250;
    ctrl.tick(in, 100);

    // E-Stop NC wire break/press -> IMMEDIATE FAULT, fan power OFF, alarm ON
    in.estop_nc_open = true;
    auto s = ctrl.tick(in, 10);
    assert(s.state == State::FAULT);
    assert((s.fault_mask & FAULT_ESTOP) != 0);
    assert(s.outputs.ch2_fan_pwr == false);
    assert(s.outputs.ch3_alarm == true);

    // Release E-Stop -> stays LATCHED in FAULT until explicit reset
    in.estop_nc_open = false;
    s = ctrl.tick(in, 100);
    assert(s.state == State::FAULT);
    assert((s.fault_mask & FAULT_ESTOP) != 0);

    // Physical reset button -> clears latch and returns to IDLE
    in.temp_x10 = 250;
    in.reset_btn_pressed = true;
    s = ctrl.tick(in, 100);
    assert(s.state == State::IDLE);
    assert(s.fault_mask == FAULT_NONE);
    std::printf("[PASS] test_estop_nc_latch_and_reset\n");
}

static void test_overtemp_emergency_exhaust_and_modbus() {
    PlcController ctrl;
    ModbusRtuSlave mb(1, ctrl);
    RawInputs in{};
    in.temp_x10 = 510; // 51.0C >= 50.0C limit
    in.curr_ma  = 300;

    auto s = ctrl.tick(in, 100);
    assert(s.state == State::FAULT);
    assert((s.fault_mask & FAULT_OVERTEMP) != 0);
    // Safe overtemp (no E-Stop/overcurrent) keeps max emergency exhaust ON
    assert(s.outputs.ch2_fan_pwr == true);
    assert(s.outputs.ch4_exh_high == true);

    // Build FC04 Read Input Registers (addr=0, count=3: state, fault, temp)
    uint8_t req[8] = {0x01, 0x04, 0x00, 0x00, 0x00, 0x03, 0x00, 0x00};
    uint16_t crc = modbus_crc16(req, 6);
    req[6] = static_cast<uint8_t>(crc & 0xFF);
    req[7] = static_cast<uint8_t>((crc >> 8) & 0xFF);

    uint8_t resp[32] = {};
    const std::size_t n = mb.handle_frame(req, sizeof(req), resp, sizeof(resp));
    assert(n == 11);
    assert(resp[0] == 0x01 && resp[1] == 0x04 && resp[2] == 6);
    const uint16_t state_val = static_cast<uint16_t>((resp[3] << 8) | resp[4]);
    const uint16_t fault_val = static_cast<uint16_t>((resp[5] << 8) | resp[6]);
    const uint16_t temp_val  = static_cast<uint16_t>((resp[7] << 8) | resp[8]);
    assert(state_val == static_cast<uint16_t>(State::FAULT));
    assert(fault_val == FAULT_OVERTEMP);
    assert(temp_val == 510);
    std::printf("[PASS] test_overtemp_emergency_exhaust_and_modbus\n");
}

static void test_auto_stop_after_cooldown() {
    PlcController ctrl;
    RawInputs in{};
    in.curr_ma  = 220;

    // Temperature start (>= 30.0C) -> RUN_AUTO
    in.temp_x10 = 305;
    auto s = ctrl.tick(in, 100);
    assert(s.state == State::RUN_AUTO);

    // 29.0C is above the stop line (28.0C): keeps running
    in.temp_x10 = 290;
    for (int i = 0; i < 4000; ++i) s = ctrl.tick(in, 100);  // 400s
    assert(s.state == State::RUN_AUTO);

    // <= 28.0C for 300s -> PURGE
    in.temp_x10 = 275;
    for (int i = 0; i < 2999; ++i) s = ctrl.tick(in, 100);
    assert(s.state == State::RUN_AUTO);
    s = ctrl.tick(in, 100);
    assert(s.state == State::PURGE);

    // HMI start is NOT auto-stopped
    PlcController ctrl2;
    ctrl2.coils().cmd_run = true;
    for (int i = 0; i < 4000; ++i) s = ctrl2.tick(in, 100);
    assert(s.state == State::RUN_AUTO);
    std::printf("[PASS] test_auto_stop_after_cooldown\n");
}

int main() {
    test_idle_light_and_auto_run();
    test_estop_nc_latch_and_reset();
    test_overtemp_emergency_exhaust_and_modbus();
    test_auto_stop_after_cooldown();
    std::printf("ALL C++ PLC CORE TESTS PASSED!\n");
    return 0;
}
