# 배선도 (Netlist) · 시운전 순서

> 기준: `docs/wiring_bom.md` 확정 BOM, 펌웨어 `firmware/src/pins_f401re.h`.
> 실물 시험(`§4`)에서 확인된 내용에 따라 갱신한다. 표시 `⚠`는 시험 중 확인이 필요한 항목.

---

## 1. 전원 계통

```text
[12V 3A 어댑터] ─ DC잭 단자 ─┬─ 12V(+) 분배 ─┬─ 릴레이 DC+            (코일 전원)
                              │               ├─ 릴레이 CH1 COM ─(NO)─ LM2596 #3 IN+ ─► 5.0V ─ ARGB 상태등
                              │               ├─ 릴레이 CH2 COM ─(NO)─ INA226 IN+ → IN- ─┬─ LM2596 #1 IN+ ─► 8.0V ─ 흡기팬
                              │               │                                          ├─ LM2596 #2 IN+ ─► 7.5V ─ CH4 NC
                              │               │                                          └─ CH4 NO (12V 직결)
                              │               └─ 릴레이 CH3 COM ─(NO)─ 경보 부저(+)
                              │                                  CH4 COM ─────────────── 배기팬(+)
                              └─ GND(-) 분배 ─ 릴레이 DC- · LM2596 IN-/OUT- · 팬(-) · 부저(-) · LED GND · Nucleo GND
[PC USB] ─ Nucleo ST-LINK (Mini-USB) ─ Nucleo 3.3V ─ AHT20 VIN · INA226 VCC
```

- **GND는 한 점으로 모은다**: 12V(-), Nucleo GND, 릴레이 DC-, 모든 LM2596 GND, 센서 GND.
- Nucleo는 USB 전원으로만 동작한다. **12V를 Nucleo 핀에 연결하지 않는다.**
- LM2596 3개는 **부하 연결 전에** 멀티미터로 출력 전압을 맞춘다 (#1 8.0V, #2 7.5V, #3 5.0V).

---

## 2. 신호 배선 (Nucleo 기준)

| Nucleo 핀 | 헤더 위치 | 연결 대상 | 선 | 비고 |
|---|---|---|---|---|
| `PA0` | `A0` | 비상정지 단자 `1` | M-F 점퍼 | 단자 `2` → GND. 정상=LOW, 눌림/단선=HIGH |
| `PC13` | 보드 `B1` | (내장 버튼) | - | FAULT 리셋 |
| `PB0` | `A3` | 릴레이 `IN1` | M-F | CH1 상태등 전원 |
| `PB1` | `CN10-24` (Morpho) | 릴레이 `IN2` | F-F | CH2 팬 주전원 |
| `PB2` | `CN10-22` (Morpho) | 릴레이 `IN3` | F-F | CH3 경보 부저 |
| `PB10` | `D6` | 릴레이 `IN4` | M-F | CH4 배기 7.5V ↔ 12V |
| `PA7` | `D11` | `330Ω` → ARGB `Din` | M-M + 저항 | 상태등 데이터 |
| `PB8` | `D15` | AHT20 `SCL`, INA226 `SCL` | M-F | I2C1 SCL (병렬) |
| `PB9` | `D14` | AHT20 `SDA`, INA226 `SDA` | M-F | I2C1 SDA (병렬) |
| `3V3` | 전원 헤더 | AHT20 `VIN`, INA226 `VCC` | M-F | 센서 전원 **3.3V** |
| `GND` | 전원 헤더 | 센서 GND, 릴레이 `DC-`, 비상정지 단자 `2`, 공통 GND | M-F | |
| `PA2/PA3` | - | - | - | ST-LINK USB 시리얼 전용, 사용 금지 |

- ⚠ `CN10` Morpho 핀 번호는 배선 전에 보드 실크 / UM1724로 재확인.
- Arduino 헤더(암)는 **M(수)** 점퍼, Morpho 핀(수)은 **F(암)** 점퍼를 쓴다.

---

## 3. 모듈별 단자 연결

### 릴레이 모듈 HW-280 (12V 코일, H 트리거)

| 단자 | 연결 |
|---|---|
| `DC+` / `DC-` | 12V(+) / 공통 GND |
| `IN1`~`IN4` | Nucleo `PB0` · `PB1` · `PB2` · `PB10` |
| H/L 점퍼 ×4 | 모두 **H + 가운데** |
| CH1 `COM` / `NO` | 12V(+) / LM2596 #3 `IN+` |
| CH2 `COM` / `NO` | 12V(+) / INA226 `IN+` |
| CH3 `COM` / `NO` | 12V(+) / 부저(+) |
| CH4 `COM` / `NC` / `NO` | 배기팬(+) / LM2596 #2 `OUT+` (7.5V) / INA226 `IN-` 쪽 12V |

### INA226 (R100, 팬 회로 전용)

| 핀 | 연결 |
|---|---|
| `VCC` / `GND` | Nucleo 3.3V / GND |
| `SCL` / `SDA` | Nucleo `PB8` / `PB9` |
| `IN+` | 릴레이 CH2 `NO` |
| `IN-` | 팬 분기점 (LM2596 #1·#2 `IN+`, CH4 `NO`) |
| `VBS` | `IN-`와 연결 |
| `ALE` | 미사용 |

### AHT20 + BMP280

| 핀 | 연결 |
|---|---|
| `VIN` / `GND` | Nucleo 3.3V / GND |
| `SCL` / `SDA` | Nucleo `PB8` / `PB9` |

### ARGB 상태등

| 핀 | 연결 |
|---|---|
| `5V` | LM2596 #3 `OUT+` (5.0V) + `1000µF` 콘덴서(+) |
| `GND` | LM2596 #3 `OUT-` + 콘덴서(-) + 공통 GND |
| `Din` | `330Ω` 경유 Nucleo `PA7` |
| `Dout` | 미사용 (바 끝) |

### 팬 (12V 2선, 메인보드 4핀 커넥터)

| 커넥터 핀 | 흡기팬 | 배기팬 |
|---|---|---|
| `2` (+12V) | LM2596 #1 `OUT+` (8V) | 릴레이 CH4 `COM` |
| `1` (GND) | 공통 GND | 공통 GND |

---

## 4. 시운전 순서 (모듈 단위)

각 단계가 통과해야 다음 단계로 간다. 🟢 = 지금 가능, 🟡 = 12V 어댑터 필요, 🔴 = 점퍼선·저항 등 추가 부품 필요.

| # | 단계 | 필요 | 확인 기준 |
|---|---|---|---|
| 1 | 🟢 비상정지 도통 확인 | 멀티미터 | 단자 `1-2` 평소 도통(삐), 누르면 끊김, 돌리면 복귀 |
| 2 | 🟢 Nucleo 단독 동작 | USB | bring-up 펌웨어 업로드, LD2 1Hz 점멸, 시리얼에 `B1 reset button: PRESSED` 표시 |
| 3 | 🟡 LM2596 전압 조정 | 어댑터, 멀티미터 | 무부하 출력 #1 8.0V · #2 7.5V · #3 5.0V (±0.1V) |
| 4 | 🟡 릴레이 단독 딸깍 | 어댑터 | `DC+/DC-` 12V, `IN1`을 Nucleo 3.3V에 대면 동작, 떼면 복귀 |
| 5 | 🔴 I2C 스캔 | 점퍼선 | `0x38`(AHT20), `0x40`(INA226), `0x76/0x77`(BMP280) 검출 |
| 6 | 🔴 릴레이 ← Nucleo 제어 | 점퍼선 | 각 `IN` 핀 순차 ON/OFF. ⚠ **Nucleo RESET을 누르고 있는 동안 릴레이 4개 모두 OFF 유지** |
| 7 | 🔴 ARGB 상태등 | 330Ω, 콘덴서 | 5색 표시, 깜빡임 없음 (깨지면 74AHCT125 추가) |
| 8 | 🔴 팬 + INA226 | 전원 배선, 분배 단자 | 7.5V/12V 절체 동작, 실측 전류 기록 → `OVERCURR_MA` 조정 |
| 9 | 🔴 통합 | 전체 | 전체 펌웨어 + HMI Modbus 연결, 상태 전이·FAULT·리셋 확인 |

### bring-up 펌웨어 (모듈 시험 전용)

PLC 로직·FreeRTOS 없이 시리얼 명령으로 모듈을 하나씩 시험한다. 소스: `firmware/src/bringup/bringup.cpp`

```bash
cd firmware
pio run -e bringup -t upload      # 업로드
pio device monitor -e bringup     # 시리얼 모니터 (115200)
```

| 키 | 동작 | 시운전 단계 |
|---|---|---|
| `h` | 도움말 | - |
| (자동) | LD2 1Hz 점멸, B1 · 비상정지(PA0) 변화 출력 | 2 |
| `s` | I2C 스캔 | 5 |
| `1`~`4` / `0` | 릴레이 CH1~CH4 토글 / 전체 OFF | 6 |
| `l` | ARGB 색 순환 (흰·초록·파랑·주황·빨강·끔) | 7 |
| `t` / `i` | AHT20 온습도 / INA226 전압·전류 1회 읽기 | 5, 8 |

시험이 끝나면 본 펌웨어로 되돌린다: `pio run -e nucleo_f401re -t upload`

