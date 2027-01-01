"""Automated tests for Modbus RTU framing, Chamber PLC Simulator FSM, and PySide6 HMI."""

from __future__ import annotations

import os
import struct
import unittest

from hmi.modbus_rtu import (
    COIL_AUTO_MODE,
    COIL_CMD_PURGE,
    COIL_CMD_RESET,
    COIL_CMD_RUN,
    COIL_MAN_EXH_HIGH,
    COIL_MAN_FAN_PWR,
    COIL_MAN_LED,
    HOLD_OVERTEMP_LIM_X10,
    FaultMask,
    PlcState,
    PlcTelemetry,
    append_crc,
    build_read_frame,
    build_write_coil_frame,
    modbus_crc16,
    parse_read_registers_response,
    verify_crc,
)
from hmi.simulator import ChamberPlcSimulator


class ModbusRtuTests(unittest.TestCase):
    def test_crc16_known_vector(self) -> None:
        # Standard Modbus RTU test frame: slave=1, FC=04, addr=0, count=10
        frame = build_read_frame(1, 0x04, 0, 10)
        self.assertEqual(len(frame), 8)
        self.assertTrue(verify_crc(frame))
        # Flip one bit -> CRC must fail
        corrupted = bytearray(frame)
        corrupted[3] ^= 0x01
        self.assertFalse(verify_crc(bytes(corrupted)))

    def test_parse_input_registers_to_telemetry(self) -> None:
        regs = [
            int(PlcState.RUN_AUTO),
            int(FaultMask.NONE),
            385,   # 38.5 C
            442,   # 44.2 %RH
            0,     # VOC (no sensor fitted)
            310,   # mA
            0x01,  # E-Stop tripped
            0x0B,  # CH1 + CH2 + CH4
            100,   # pwm %
            0,
        ]
        payload = struct.pack(">BBB", 1, 0x04, len(regs) * 2) + struct.pack(f">{len(regs)}H", *regs)
        resp = append_crc(payload)
        parsed = parse_read_registers_response(resp, expected_slave=1, expected_fc=0x04)
        tel = PlcTelemetry.from_input_registers(parsed)
        self.assertEqual(tel.state, PlcState.RUN_AUTO)
        self.assertAlmostEqual(tel.temp_c, 38.5)
        self.assertAlmostEqual(tel.humid_rh, 44.2)
        self.assertTrue(tel.estop_tripped)
        self.assertTrue(tel.ch1_led and tel.ch2_fan_pwr and tel.ch4_exh_high)
        self.assertFalse(tel.ch3_alarm)

    def test_write_coil_frame(self) -> None:
        f_on = build_write_coil_frame(1, COIL_CMD_RESET, True)
        self.assertTrue(verify_crc(f_on))
        self.assertEqual(f_on[4:6], b"\xFF\x00")
        f_off = build_write_coil_frame(1, COIL_CMD_RESET, False)
        self.assertEqual(f_off[4:6], b"\x00\x00")


class SimulatorFsmTests(unittest.TestCase):
    def test_status_light_auto_run_and_hysteresis(self) -> None:
        sim = ChamberPlcSimulator()
        self.assertEqual(sim.telemetry.state, PlcState.IDLE)

        # IDLE: status light OFF by default
        t = sim.step(0.2)
        self.assertFalse(t.ch1_led)
        self.assertFalse(t.ch2_fan_pwr)

        # Enter RUN_AUTO via coil -> status light ON
        sim.write_coil(COIL_CMD_RUN, True)
        sim.plant.temp_c = 34.0
        t = sim.step(0.2)
        self.assertEqual(t.state, PlcState.RUN_AUTO)
        self.assertTrue(t.ch1_led)
        self.assertTrue(t.ch2_fan_pwr)
        self.assertFalse(t.ch4_exh_high)

        # Cross 35.0 C -> CH4 switches to 12V high speed
        sim.plant.temp_c = 35.5
        t = sim.step(0.2)
        self.assertTrue(t.ch4_exh_high)

        # Hysteresis band (34.0 C > 33.0 C) keeps CH4 HIGH
        sim.plant.temp_c = 34.0
        t = sim.step(0.2)
        self.assertTrue(t.ch4_exh_high)

        # Drop below 33.0 C -> returns to 7.5V low-noise mode
        sim.plant.temp_c = 32.2
        t = sim.step(0.2)
        self.assertFalse(t.ch4_exh_high)

    def test_auto_stop_after_cooldown(self) -> None:
        sim = ChamberPlcSimulator()
        sim.plant.ambient_c = 20.0
        sim.plant.temp_c = 30.5
        t = sim.step(0.2)
        self.assertEqual(t.state, PlcState.RUN_AUTO)

        # Chamber cools to <= 28.0 C and stays there for 300 s -> PURGE
        sim.plant.temp_c = 25.0
        for _ in range(int(300 / 0.2) - 1):
            t = sim.step(0.2)
        self.assertEqual(t.state, PlcState.RUN_AUTO)
        t = sim.step(0.2)
        self.assertEqual(t.state, PlcState.PURGE)

    def test_hmi_start_is_not_auto_stopped(self) -> None:
        sim = ChamberPlcSimulator()
        sim.plant.ambient_c = 20.0
        sim.plant.temp_c = 25.0
        sim.write_coil(COIL_CMD_RUN, True)
        for _ in range(int(400 / 0.2)):
            t = sim.step(0.2)
        self.assertEqual(t.state, PlcState.RUN_AUTO)

    def test_estop_nc_latch_and_manual_reset(self) -> None:
        sim = ChamberPlcSimulator()
        sim.write_coil(COIL_CMD_RUN, True)
        sim.step(0.2)

        sim.plant.estop_nc_open = True
        t = sim.step(0.2)
        self.assertEqual(t.state, PlcState.FAULT)
        self.assertIn(FaultMask.ESTOP, t.fault_mask)
        self.assertFalse(t.ch2_fan_pwr)
        self.assertTrue(t.ch3_alarm)

        # Reset while E-Stop still open MUST be rejected
        sim.write_coil(COIL_CMD_RESET, True)
        t = sim.step(0.2)
        self.assertEqual(t.state, PlcState.FAULT)

        # Release E-Stop -> remains latched until reset
        sim.plant.estop_nc_open = False
        t = sim.step(0.2)
        self.assertEqual(t.state, PlcState.FAULT)

        # Reset after cause cleared -> returns to IDLE
        sim.write_coil(COIL_CMD_RESET, True)
        t = sim.step(0.2)
        self.assertEqual(t.state, PlcState.IDLE)
        self.assertEqual(t.fault_mask, FaultMask.NONE)

    def test_overtemp_emergency_exhaust_and_purge(self) -> None:
        sim = ChamberPlcSimulator()
        sim.write_holding(HOLD_OVERTEMP_LIM_X10, 550)
        sim.plant.temp_c = 56.5
        t = sim.step(0.2)
        self.assertEqual(t.state, PlcState.FAULT)
        self.assertIn(FaultMask.OVERTEMP, t.fault_mask)
        # Safe overtemp keeps emergency max exhaust ON
        self.assertTrue(t.ch2_fan_pwr and t.ch4_exh_high)

        # Cool down & reset -> test PURGE
        sim.plant.temp_c = 28.0
        sim.write_coil(COIL_CMD_RESET, True)
        sim.step(0.2)
        sim.write_coil(COIL_CMD_PURGE, True)
        t = sim.step(0.2)
        self.assertEqual(t.state, PlcState.PURGE)
        self.assertTrue(t.ch4_exh_high)
        self.assertGreater(t.purge_rem_s, 0)

    def test_manual_mode_override_still_enforces_safety(self) -> None:
        sim = ChamberPlcSimulator()
        sim.write_coil(COIL_AUTO_MODE, False)
        sim.write_coil(COIL_MAN_LED, True)
        sim.write_coil(COIL_MAN_FAN_PWR, True)
        sim.write_coil(COIL_MAN_EXH_HIGH, True)
        t = sim.step(0.2)
        self.assertEqual(t.state, PlcState.MANUAL)
        self.assertTrue(t.ch1_led and t.ch2_fan_pwr and t.ch4_exh_high)

        # Safety interlock MUST override manual mode
        sim.plant.inject_overcurrent = True
        t = sim.step(0.2)
        self.assertEqual(t.state, PlcState.FAULT)
        self.assertIn(FaultMask.OVERCURRENT, t.fault_mask)
        self.assertFalse(t.ch2_fan_pwr)


class HmiSmokeTests(unittest.TestCase):
    @classmethod
    def setUpClass(cls) -> None:
        os.environ.setdefault("QT_QPA_PLATFORM", "offscreen")
        from PySide6.QtWidgets import QApplication

        cls.app = QApplication.instance() or QApplication([])

    def test_hmi_window_fault_log_and_reset(self) -> None:
        from hmi.app import ChamberHmiWindow

        win = ChamberHmiWindow()
        win.timer.stop()
        win._on_tick()
        rows_before = len(win.alarm_rows)

        # Inject E-Stop through simulator -> HMI must log the interlock trip
        win.sim.plant.estop_nc_open = True
        win._on_tick()
        self.assertEqual(win.sim.telemetry.state, PlcState.FAULT)
        self.assertGreater(len(win.alarm_rows), rows_before)

        # Clear E-Stop & press HMI reset
        win.sim.plant.estop_nc_open = False
        win._send_reset()
        win._on_tick()
        self.assertEqual(win.sim.telemetry.state, PlcState.IDLE)
        win.close()


if __name__ == "__main__":
    unittest.main()
