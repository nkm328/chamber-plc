# Modbus RTU 레지스터 맵 & Fault 비트마스크 규격

- **프로토콜:** Modbus RTU (RS-485 `MAX485` 또는 USB-UART)
- **기본 통신 파라미터:** `115200 bps`, `8N1`, Slave ID `1`
- **오류 검출:** 표준 Modbus `CRC-16` (다항식 `0xA001`, Little-Endian 전송)

---

## 1. Coils (`0x0001 ~ 0x0008` · Read `FC01` / Write Single `FC05`)

| 주소 (1-based) | Zero-based | 이름 | 설명 |
|---|---:|---|---|
| `0x0001` | `0` | `AUTO_MODE` | `1` = 자동 제어(`IDLE/RUN_AUTO/PURGE`), `0` = 수동(`MANUAL`) |
| `0x0002` | `1` | `CMD_RUN` | 자동 모드 운전 시작/정지 트리거 (`1` = RUN_AUTO 진입, `0` = PURGE 전환) |
| `0x0003` | `2` | `CMD_PURGE` | 수동 5분 강제 환기 시작 (`1` Write 시 PURGE 진입) |
| `0x0004` | `3` | `CMD_RESET` | `FAULT` 래치 원격 해제 (`1` Write 시 원인 해소 확인 후 IDLE 복귀) |
| `0x0005` | `4` | `MAN_LED` | CH1 ARGB 상태등 전원 (`1=ON`). IDLE·MANUAL에서 사용 |
| `0x0006` | `5` | `MAN_FAN_PWR` | 수동 모드 CH2 팬 주전원 릴레이 (`1=ON`) |
| `0x0007` | `6` | `MAN_ALARM` | 수동 모드 CH3 알람/부저 릴레이 (`1=ON`) |
| `0x0008` | `7` | `MAN_EXH_HIGH` | 수동 모드 CH4 배기 고속(12V) 절체 (`1=12V, 0=7.5V`) |

---

## 2. Input Registers (`30001 ~ 30010` · Read `FC04`)

| 주소 | Offset | 이름 | 단위 / 스케일 | 설명 |
|---|---:|---|---|---|
| `30001` | `0` | `FSM_STATE` | enum | `0=IDLE, 1=RUN_AUTO, 2=PURGE, 3=MANUAL, 9=FAULT` |
| `30002` | `1` | `FAULT_CODE` | bitmask | 아래 Fault 비트마스크 참조 (`0` = 정상) |
| `30003` | `2` | `TEMP_X10` | `0.1 ℃` (signed) | 챔버 내부 온도 (예: `385` = `38.5℃`) |
| `30004` | `3` | `HUMID_X10` | `0.1 %RH` | 챔버 상대습도 (예: `452` = `45.2%`) |
| `30005` | `4` | `VOC_INDEX` | `0 ~ 500` | VOC 공기질 지수. **현재 VOC 센서 미설치로 항상 `0`** (BME680 장착 시 사용) |
| `30006` | `5` | `CURR_MA` | `mA` | INA226 12V 부하 소비전류 |
| `30007` | `6` | `DI_BITS` | bitmask | `bit0=E_STOP_TRIPPED`, `bit1=예약(도어 제거)`, `bit2=RESET_BTN` |
| `30008` | `7` | `DO_BITS` | bitmask | `bit0=CH1_STATUS_LIGHT`, `bit1=CH2_FAN_PWR`, `bit2=CH3_ALARM`, `bit3=CH4_EXH_HIGH` |
| `30009` | `8` | `EXH_PWM_PCT` | `0 ~ 100 %` | 배기팬 PWM 듀티율 (2단 절체 시 `0 / 50 / 100`) |
| `30010` | `9` | `PURGE_REM_S` | `sec` | PURGE 남은 시간 (초) |

---

## 3. Holding Registers (`40001 ~ 40006` · Read `FC03` / Write `FC06`)

| 주소 | Offset | 이름 | 기본값 | 설명 |
|---|---:|---|---:|---|
| `40001` | `0` | `TARGET_TEMP_X10` | `350` (`35.0℃`) | 배기 고속 전환 온도 = 챔버 유지 상한 (히스테리시스 `-2.0℃`) |
| `40002` | `1` | `OVERTEMP_LIM_X10` | `500` (`50.0℃`) | 과열 비상 차단 임계치 (`FAULT` 진입) |
| `40003` | `2` | `VOC_LIM` | `180` | 배기 고속 전환 VOC 임계치 (히스테리시스 `-25`). VOC 센서 미설치 시 무효 |
| `40004` | `3` | `OVERCURR_MA` | `700` (`0.7A`) | 팬 회로 과전류 비상 차단 임계치 (INA226 R100 측정 한계 약 `0.82A`) |
| `40005` | `4` | `PURGE_SEC` | `300` (`5분`) | 종료 후 잔여 가스 배기 시간 (초) |
| `40006` | `5` | `HMI_HEARTBEAT` | `0` | HMI가 1초마다 증가시키는 카운터 (수동 모드 10초 무응답 시 안전 복귀) |

---

## 4. Fault Code 비트마스크 (`30002`)

| 비트 | 16진수 | 이름 | 원인 |
|---:|---|---|---|
| `bit 0` | `0x0001` | `FAULT_ESTOP` | 물리 비상정지 버튼 눌림 또는 B접점(NC) 단선 |
| `bit 1` | `0x0002` | `FAULT_OVERTEMP` | 챔버 온도 ≥ `OVERTEMP_LIM` (기본 `50.0℃`) |
| `bit 2` | `0x0004` | `FAULT_SENSOR_TIMEOUT` | AHT20 / INA226 I2C 응답 연속 실패, 또는 센서 태스크 정지(1.5초 이상 갱신 없음) |
| `bit 3` | `0x0008` | `FAULT_OVERCURRENT` | 팬 회로 전류 ≥ `OVERCURR_MA` (기본 `0.7A`) |
| `bit 4` | `0x0010` | `FAULT_FAN_OPEN` | 팬 전원 ON 상태에서 전류 < `30mA` 지속 (팬 단선/고장) |
