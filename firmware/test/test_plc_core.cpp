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

    // Temp hits target 40.0C -> CH4 switches to 12V high speed
    in.temp_x10 = 405;
    s = ctrl.tick(in, 100);
    assert(s.outputs.ch4_exh_high == true);
    assert(s.exh_pwm_pct == 100);

    // Hysteresis check: 39.0C (> 40.0 - 2.0) stays HIGH
    in.temp_x10 = 390;
    s = ctrl.tick(in, 100);
    assert(s.outputs.ch4_exh_high == true);

    // Drops to 37.5C (<= 38.0C) -> returns to 7.5V low-noise speed
    in.temp_x10 = 375;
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
    in.temp_x10 = 560; // 56.0C >= 55.0C limit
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
    assert(temp_val == 560);
    std::printf("[PASS] test_overtemp_emergency_exhaust_and_modbus\n");
}

int main() {
    test_idle_light_and_auto_run();
    test_estop_nc_latch_and_reset();
    test_overtemp_emergency_exhaust_and_modbus();
    std::printf("ALL C++ PLC CORE TESTS PASSED!\n");
    return 0;
}
