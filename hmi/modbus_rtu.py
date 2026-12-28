"""Pure-Python Modbus RTU Master + CRC-16 + Chamber PLC register definitions."""

from __future__ import annotations

from dataclasses import dataclass
from enum import IntEnum, IntFlag
import struct
from typing import Iterable, List, Optional


class PlcState(IntEnum):
    IDLE = 0
    RUN_AUTO = 1
    PURGE = 2
    MANUAL = 3
    FAULT = 9

    @property
    def label(self) -> str:
        return {
            PlcState.IDLE: "IDLE (대기)",
            PlcState.RUN_AUTO: "RUN_AUTO (자동 제어)",
            PlcState.PURGE: "PURGE (잔여가스 배기)",
            PlcState.MANUAL: "MANUAL (수동 제어)",
            PlcState.FAULT: "FAULT (비상 차단 래치)",
        }[self]


class FaultMask(IntFlag):
    NONE = 0x0000
    ESTOP = 0x0001
    OVERTEMP = 0x0002
    SENSOR_TIMEOUT = 0x0004
    OVERCURRENT = 0x0008
    FAN_OPEN = 0x0010

    def describe(self) -> List[str]:
        names = [
            (FaultMask.ESTOP, "E-STOP (비상정지/단선)"),
            (FaultMask.OVERTEMP, "과열 차단 (≥임계치)"),
            (FaultMask.SENSOR_TIMEOUT, "I2C 센서 통신 두절"),
            (FaultMask.OVERCURRENT, "12V 과전류 차단"),
            (FaultMask.FAN_OPEN, "쿨링팬 단선/고장"),
        ]
        return [txt for bit, txt in names if self & bit]


# Zero-based Modbus addresses matching docs/modbus_map.md
COIL_AUTO_MODE = 0
COIL_CMD_RUN = 1
COIL_CMD_PURGE = 2
COIL_CMD_RESET = 3
COIL_MAN_LED = 4
COIL_MAN_FAN_PWR = 5
COIL_MAN_ALARM = 6
COIL_MAN_EXH_HIGH = 7

HOLD_TARGET_TEMP_X10 = 0
HOLD_OVERTEMP_LIM_X10 = 1
HOLD_VOC_LIM = 2
HOLD_OVERCURR_MA = 3
HOLD_PURGE_SEC = 4
HOLD_HMI_HEARTBEAT = 5


@dataclass
class PlcTelemetry:
    state: PlcState = PlcState.IDLE
    fault_mask: FaultMask = FaultMask.NONE
    temp_c: float = 25.0
    humid_rh: float = 45.0
    voc_index: int = 50
    curr_ma: int = 0
    estop_tripped: bool = False
    door_open: bool = False
    reset_pressed: bool = False
    ch1_led: bool = False
    ch2_fan_pwr: bool = False
    ch3_alarm: bool = False
    ch4_exh_high: bool = False
    exh_pwm_pct: int = 0
    purge_rem_s: int = 0

    @classmethod
    def from_input_registers(cls, regs: Iterable[int]) -> "PlcTelemetry":
        r = list(regs)
        if len(r) < 10:
            raise ValueError(f"Expected 10 input registers, got {len(r)}")
        temp_signed = struct.unpack(">h", struct.pack(">H", r[2] & 0xFFFF))[0]
        di = r[6]
        do = r[7]
        return cls(
            state=PlcState(r[0]),
            fault_mask=FaultMask(r[1]),
            temp_c=temp_signed / 10.0,
            humid_rh=r[3] / 10.0,
            voc_index=r[4],
            curr_ma=r[5],
            estop_tripped=bool(di & 0x01),
            door_open=bool(di & 0x02),
            reset_pressed=bool(di & 0x04),
            ch1_led=bool(do & 0x01),
            ch2_fan_pwr=bool(do & 0x02),
            ch3_alarm=bool(do & 0x04),
            ch4_exh_high=bool(do & 0x08),
            exh_pwm_pct=r[8],
            purge_rem_s=r[9],
        )


def modbus_crc16(data: bytes) -> int:
    crc = 0xFFFF
    for byte in data:
        crc ^= byte
        for _ in range(8):
            if crc & 0x0001:
                crc = (crc >> 1) ^ 0xA001
            else:
                crc >>= 1
    return crc & 0xFFFF


def append_crc(payload: bytes) -> bytes:
    crc = modbus_crc16(payload)
    return payload + struct.pack("<H", crc)


def verify_crc(frame: bytes) -> bool:
    if len(frame) < 5:
        return False
    expected = modbus_crc16(frame[:-2])
    actual = struct.unpack("<H", frame[-2:])[0]
    return expected == actual


def build_read_frame(slave_id: int, func_code: int, start_addr: int, count: int) -> bytes:
    return append_crc(struct.pack(">BBHH", slave_id, func_code, start_addr, count))


def build_write_coil_frame(slave_id: int, addr: int, value: bool) -> bytes:
    return append_crc(struct.pack(">BBHH", slave_id, 0x05, addr, 0xFF00 if value else 0x0000))


def build_write_register_frame(slave_id: int, addr: int, value: int) -> bytes:
    return append_crc(struct.pack(">BBHH", slave_id, 0x06, addr, value & 0xFFFF))


def parse_read_registers_response(frame: bytes, expected_slave: int, expected_fc: int) -> List[int]:
    if not verify_crc(frame):
        raise ValueError("Modbus CRC mismatch")
    if frame[0] != expected_slave:
        raise ValueError(f"Unexpected slave id {frame[0]}")
    if frame[1] == (expected_fc | 0x80):
        raise RuntimeError(f"Modbus exception code 0x{frame[2]:02X}")
    if frame[1] != expected_fc:
        raise ValueError(f"Unexpected function code 0x{frame[1]:02X}")
    byte_count = frame[2]
    if len(frame) != 3 + byte_count + 2 or byte_count % 2 != 0:
        raise ValueError("Invalid Modbus register response length")
    count = byte_count // 2
    return list(struct.unpack(f">{count}H", frame[3 : 3 + byte_count]))


class SerialModbusMaster:
    """Modbus RTU Master over USB-UART or RS-485 adapter using pyserial."""

    def __init__(self, port: str, baudrate: int = 115200, slave_id: int = 1, timeout: float = 0.25):
        import serial  # lazy import so tests run even without opening ports

        self.slave_id = slave_id
        self._ser = serial.Serial(port=port, baudrate=baudrate, timeout=timeout)

    def close(self) -> None:
        if self._ser and self._ser.is_open:
            self._ser.close()

    def _transact(self, req: bytes, expected_len: int) -> bytes:
        self._ser.reset_input_buffer()
        self._ser.write(req)
        self._ser.flush()
        resp = self._ser.read(expected_len)
        if len(resp) < 5 or not verify_crc(resp):
            raise TimeoutError(f"Invalid/incomplete Modbus response ({len(resp)} bytes)")
        return resp

    def read_telemetry(self) -> PlcTelemetry:
        req = build_read_frame(self.slave_id, 0x04, 0, 10)
        resp = self._transact(req, 3 + 20 + 2)
        regs = parse_read_registers_response(resp, self.slave_id, 0x04)
        return PlcTelemetry.from_input_registers(regs)

    def write_coil(self, addr: int, value: bool) -> None:
        req = build_write_coil_frame(self.slave_id, addr, value)
        self._transact(req, 8)

    def write_holding(self, addr: int, value: int) -> None:
        req = build_write_register_frame(self.slave_id, addr, value)
        self._transact(req, 8)
