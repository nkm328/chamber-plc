"""Physics-based Chamber Thermal + PLC FSM simulator (matches firmware/lib/plc_core)."""

from __future__ import annotations

from dataclasses import dataclass
from typing import Dict
from .modbus_rtu import (
    COIL_AUTO_MODE,
    COIL_CMD_PURGE,
    COIL_CMD_RESET,
    COIL_CMD_RUN,
    COIL_MAN_ALARM,
    COIL_MAN_EXH_HIGH,
    COIL_MAN_FAN_PWR,
    COIL_MAN_LED,
    HOLD_HMI_HEARTBEAT,
    HOLD_OVERCURR_MA,
    HOLD_OVERTEMP_LIM_X10,
    HOLD_PURGE_SEC,
    HOLD_TARGET_TEMP_X10,
    HOLD_VOC_LIM,
    FaultMask,
    PlcState,
    PlcTelemetry,
)


# Mirrors firmware/lib/plc_core/plc_types.h Config defaults (not Modbus-writable)
AUTO_START_TEMP_X10 = 300   # 30.0 C auto-enter RUN_AUTO
TEMP_HYST_X10 = 20          # 2.0 C
AUTO_STOP_SEC = 300         # auto-started run ends after 5 min at <= 28.0 C

@dataclass
class SimPlantState:
    ambient_c: float = 24.0
    temp_c: float = 25.0
    humid_rh: float = 46.0
    printer_heating: bool = False
    estop_nc_open: bool = False
    sensor_disconnected: bool = False
    inject_overcurrent: bool = False
    inject_fan_open: bool = False


class ChamberPlcSimulator:
    """In-process PLC FSM + Chamber thermal simulator for hardware-free HMI testing."""

    def __init__(self) -> None:
        self.plant = SimPlantState()
        self.coils: Dict[int, bool] = {
            COIL_AUTO_MODE: True,
            COIL_CMD_RUN: False,
            COIL_CMD_PURGE: False,
            COIL_CMD_RESET: False,
            COIL_MAN_LED: False,
            COIL_MAN_FAN_PWR: False,
            COIL_MAN_ALARM: False,
            COIL_MAN_EXH_HIGH: False,
        }
        self.holding: Dict[int, int] = {
            HOLD_TARGET_TEMP_X10: 350,    # 35.0 C (12V max exhaust / hold limit)
            HOLD_OVERTEMP_LIM_X10: 500,   # 50.0 C
            HOLD_VOC_LIM: 180,
            HOLD_OVERCURR_MA: 700,
            HOLD_PURGE_SEC: 300,
            HOLD_HMI_HEARTBEAT: 0,
        }

        self.state = PlcState.IDLE
        self.latched_faults = FaultMask.NONE
        self._exh_high_latched = False
        self._auto_started = False
        self._cool_ms = 0
        self._sensor_fail_cnt = 0
        self._fan_low_curr_ms = 0
        self._purge_rem_ms = 0
        self._hb_elapsed_ms = 0
        self._hb_seen = False
        self._last_hb = 0
        self._last_fan_pwr = False

        self.telemetry = PlcTelemetry()
        self.step(0.1)

    def write_coil(self, addr: int, value: bool) -> None:
        if addr not in self.coils:
            raise KeyError(f"Unknown coil {addr}")
        self.coils[addr] = bool(value)

    def write_holding(self, addr: int, value: int) -> None:
        if addr not in self.holding:
            raise KeyError(f"Unknown holding register {addr}")
        self.holding[addr] = int(value)
        if addr == HOLD_HMI_HEARTBEAT:
            if not self._hb_seen or value != self._last_hb:
                self._last_hb = value
                self._hb_elapsed_ms = 0
                self._hb_seen = True

    def read_telemetry(self) -> PlcTelemetry:
        return self.telemetry

    def step(self, dt_s: float = 0.2) -> PlcTelemetry:
        dt_ms = int(round(dt_s * 1000))
        p = self.plant

        # 1. Update simulated chamber thermal physics
        heat_rate = 1.6 if p.printer_heating else 0.0  # C/s (accelerated for demo visibility)
        cooling_rate = 0.15
        if self.telemetry.ch2_fan_pwr:
            cooling_rate += 1.9 if self.telemetry.ch4_exh_high else 0.9
        p.temp_c += (heat_rate - cooling_rate * (p.temp_c - p.ambient_c) * 0.08) * dt_s
        p.temp_c = max(p.ambient_c, min(75.0, p.temp_c))

        p.humid_rh = max(20.0, min(80.0, 56.0 - (p.temp_c - 20.0) * 0.45))

        # Estimate fan-branch current (mA): INA226 measures only after relay CH2
        if p.inject_overcurrent:
            curr_ma = 810  # near INA226 R100 full scale (~820mA)
        elif p.inject_fan_open:
            curr_ma = 10
        else:
            curr_ma = 0
            if self.telemetry.ch2_fan_pwr:
                curr_ma += 380 if self.telemetry.ch4_exh_high else 240

        # 2. Safety evaluation (mirrors firmware/lib/plc_core/plc_fsm.cpp)
        active = FaultMask.NONE
        if p.estop_nc_open:
            active |= FaultMask.ESTOP

        temp_x10 = int(round(p.temp_c * 10))
        voc_int = 0  # No VOC sensor fitted (AHT20), same as firmware

        if p.sensor_disconnected:
            self._sensor_fail_cnt += 1
            if self._sensor_fail_cnt >= 3:
                active |= FaultMask.SENSOR_TIMEOUT
        else:
            self._sensor_fail_cnt = 0
            if temp_x10 >= self.holding[HOLD_OVERTEMP_LIM_X10]:
                active |= FaultMask.OVERTEMP
            if curr_ma >= self.holding[HOLD_OVERCURR_MA]:
                active |= FaultMask.OVERCURRENT

        if self._last_fan_pwr and not p.sensor_disconnected and curr_ma < 30:
            self._fan_low_curr_ms += dt_ms
            if self._fan_low_curr_ms >= 2000:
                active |= FaultMask.FAN_OPEN
        else:
            self._fan_low_curr_ms = 0

        if active != FaultMask.NONE:
            self.latched_faults |= active
            self.state = PlcState.FAULT
            self.coils[COIL_CMD_RUN] = False
            self.coils[COIL_CMD_PURGE] = False

        reset_req = self.coils[COIL_CMD_RESET]
        self.coils[COIL_CMD_RESET] = False

        # 3. FSM transitions
        if self.state == PlcState.FAULT:
            if reset_req and active == FaultMask.NONE:
                self.latched_faults = FaultMask.NONE
                self._exh_high_latched = False
                self._auto_started = False
                self._cool_ms = 0
                self._purge_rem_ms = 0
                self.coils[COIL_AUTO_MODE] = True
                self.state = PlcState.IDLE
        elif not self.coils[COIL_AUTO_MODE]:
            if self._hb_seen:
                self._hb_elapsed_ms += dt_ms
                if self._hb_elapsed_ms >= 10000:
                    self.coils[COIL_AUTO_MODE] = True
                    self.state = PlcState.IDLE
                else:
                    self.state = PlcState.MANUAL
            else:
                self.state = PlcState.MANUAL
        else:
            if self.state == PlcState.MANUAL:
                self.state = PlcState.IDLE

            if self.coils[COIL_CMD_PURGE]:
                self.coils[COIL_CMD_PURGE] = False
                self.coils[COIL_CMD_RUN] = False
                self._purge_rem_ms = self.holding[HOLD_PURGE_SEC] * 1000
                self.state = PlcState.PURGE

            if self.state == PlcState.IDLE:
                if self.coils[COIL_CMD_RUN]:
                    self._auto_started = False  # HMI start: runs until HMI stop
                    self._cool_ms = 0
                    self.state = PlcState.RUN_AUTO
                elif not p.sensor_disconnected and temp_x10 >= AUTO_START_TEMP_X10:
                    self.coils[COIL_CMD_RUN] = True
                    self._auto_started = True   # temperature start: auto-stop allowed
                    self._cool_ms = 0
                    self.state = PlcState.RUN_AUTO
            elif self.state == PlcState.RUN_AUTO:
                target_t = self.holding[HOLD_TARGET_TEMP_X10]
                voc_lim = self.holding[HOLD_VOC_LIM]
                if temp_x10 >= target_t or voc_int >= voc_lim:
                    self._exh_high_latched = True
                elif temp_x10 <= (target_t - TEMP_HYST_X10) and voc_int <= max(0, voc_lim - 25):
                    self._exh_high_latched = False

                # Auto-stop: temperature-started run ends after AUTO_STOP_SEC at <= start - hyst
                if (self._auto_started and not p.sensor_disconnected
                        and temp_x10 <= AUTO_START_TEMP_X10 - TEMP_HYST_X10):
                    self._cool_ms += dt_ms
                    if self._cool_ms >= AUTO_STOP_SEC * 1000:
                        self.coils[COIL_CMD_RUN] = False
                        self._auto_started = False
                        self._cool_ms = 0
                else:
                    self._cool_ms = 0

                if not self.coils[COIL_CMD_RUN]:
                    self._purge_rem_ms = self.holding[HOLD_PURGE_SEC] * 1000
                    self.state = PlcState.PURGE
            elif self.state == PlcState.PURGE:
                if self.coils[COIL_CMD_RUN]:
                    self.state = PlcState.RUN_AUTO
                else:
                    self._purge_rem_ms = max(0, self._purge_rem_ms - dt_ms)
                    if self._purge_rem_ms == 0:
                        self.state = PlcState.IDLE

        # 4. Outputs
        ch1 = ch2 = ch3 = ch4 = False
        pwm = 0
        # CH1 = ARGB status light bar power (colour chosen by firmware per state)
        if self.state == PlcState.IDLE:
            ch1 = self.coils[COIL_MAN_LED]
        elif self.state == PlcState.RUN_AUTO:
            ch1 = True
            ch2 = True
            ch4 = self._exh_high_latched
            pwm = 100 if ch4 else 50
        elif self.state == PlcState.PURGE:
            ch1 = True
            ch2 = True
            ch4 = True
            pwm = 100
        elif self.state == PlcState.MANUAL:
            ch1 = self.coils[COIL_MAN_LED]
            ch2 = self.coils[COIL_MAN_FAN_PWR]
            ch3 = self.coils[COIL_MAN_ALARM]
            ch4 = self.coils[COIL_MAN_EXH_HIGH] and ch2
            pwm = (100 if ch4 else 50) if ch2 else 0
        elif self.state == PlcState.FAULT:
            estop_or_oc = bool(self.latched_faults & (FaultMask.ESTOP | FaultMask.OVERCURRENT))
            overtemp = bool(self.latched_faults & FaultMask.OVERTEMP)
            ch1 = True
            ch2 = overtemp and not estop_or_oc
            ch3 = True
            ch4 = overtemp and not estop_or_oc
            pwm = 100 if ch2 else 0

        self._last_fan_pwr = ch2

        self.telemetry = PlcTelemetry(
            state=self.state,
            fault_mask=self.latched_faults,
            temp_c=round(p.temp_c, 1),
            humid_rh=round(p.humid_rh, 1),
            voc_index=voc_int,
            curr_ma=curr_ma,
            estop_tripped=p.estop_nc_open,
            reset_pressed=False,
            ch1_led=ch1,
            ch2_fan_pwr=ch2,
            ch3_alarm=ch3,
            ch4_exh_high=ch4,
            exh_pwm_pct=pwm,
            purge_rem_s=(self._purge_rem_ms + 999) // 1000,
        )
        return self.telemetry
