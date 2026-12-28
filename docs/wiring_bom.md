# STM32F411 BlackPill 핀맵 · 배선 · BOM

## 1. STM32F411CEU6 (BlackPill) 핀맵

| 구분 | 신호명 | STM32 핀 | 전기적 특성 / 연결 |
|---|---|---|---|
| **DI 0** | `E_STOP_NC` | `PA0` | 내부 `PULL-UP`, B접점(NC) → GND. **정상=LOW, 눌림/단선=HIGH** |
| **DI 1** | `DOOR_SW` | `PA1` | 내부 `PULL-UP`, MC-38 리드 스위치 → GND. 닫힘=LOW, 열림=HIGH |
| **DI 2** | `RESET_BTN` | `PA2` | 내부 `PULL-UP`, 택트 스위치 → GND. 눌림=LOW (FAULT 래치 해제) |
| **DO 0** | `RLY_LED` | `PB0` | 4CH 절연 릴레이 `IN1` (12V COB LED) |
| **DO 1** | `RLY_FAN_PWR` | `PB1` | 4CH 절연 릴레이 `IN2` (12V 팬 주전원 인터록) |
| **DO 2** | `RLY_ALARM` | `PB2` | 4CH 절연 릴레이 `IN3` (12V 부저 / 경광등) |
| **DO 3** | `RLY_SPEED` | `PB10` | 4CH 절연 릴레이 `IN4` (배기팬 `NC=7.5V ↔ NO=12V` 절체) |
| **PWM** | `EXHAUST_PWM` | `PA8` (`TIM1_CH1`) | (심화 옵션) 25kHz MOSFET 게이트 구동 |
| **I2C1** | `SCL` / `SDA` | `PB6` / `PB7` | BME680 (`0x76`) + INA226 (`0x40`), `4.7kΩ` 풀업 |
| **UART1** | `TX` / `RX` / `DE` | `PA9` / `PA10` / `PA11` | `MAX485` RS-485 Modbus RTU (또는 USB CDC) |
| **STATUS** | `LED_BUILT_IN` | `PC13` | 보드 하트비트 LED (1Hz 점멸) |
| **DEBUG** | `SWDIO` / `SWCLK` | `PA13` / `PA14` | `ST-Link V2` 하드웨어 디버거 연결 |

---

## 2. 릴레이 CH4 무소음 2단 팬 절체 배선 (`LM2596` 활용)

```text
12V 3A 어댑터(+) ──► [CH2 COM] ──(NO)──► 분기점 (팬 주전원 인터록)
                                            ├──► LM2596 #1 (8.0V) ──► 하부 보드 흡기팬(+)
                                            ├──► LM2596 #2 (7.5V) ──► [CH4 NC]
                                            └──► 12.0V 직결 ────────► [CH4 NO]
                                                                          │
                                                                      [CH4 COM] ──► 상부 배기팬(+)
```
- `CH2 = OFF` → 흡기·배기 팬 전원 완전 차단
- `CH2 = ON, CH4 = OFF(NC)` → 배기팬 `7.5V` 저소음 운전
- `CH2 = ON, CH4 = ON(NO)` → 배기팬 `12.0V` 최대 배기 운전

---

## 3. 핵심 부품 BOM (PLC 제어기 추가분)

| 품목 | 모델 / 스펙 | 수량 | 용도 |
|---|---|---:|---|
| MCU 보드 | `STM32F411CEU6 BlackPill` | 1 | 메인 PLC 제어기 (ARM Cortex-M4) |
| 디버거 | `ST-Link V2` (SWD) | 1 | 브레이크포인트·레지스터 하드웨어 디버깅 |
| 릴레이 모듈 | 포토커플러 절연 `4채널 5V 릴레이` | 1 | 12V DC 부하 ON/OFF 및 2단 절체 |
| 환경 센서 | `BME680` (I2C) | 1 | 챔버 온도 · 습도 · VOC 가스 감지 |
| 전류 센서 | `INA226` (I2C) | 1 | 12V 소비전류 계측 및 팬 단선·과전류 진단 |
| RS-485 모듈 | `MAX485` (또는 USB-to-RS485) | 2 | Modbus RTU 산업 통신 버스 |
| 안전 입력 | 비상정지 버튼(`1NO 1NC`), `MC-38` 도어 스위치 | 각 1 | B접점 인터록 · 문 열림 감지 |
| 강압 모듈 | `LM2596S LED` (`ZX-052` 단자대형) | 2~3 | `5V`(MCU) + `8V`(흡기) + `7.5V`(배기 저속) |
| AC 차단 | `TP-Link Tapo P110` (KC 인증) | 1 | 비상 시 A1 본체 AC 220V 원격 차단 |
| 검증 장비 | `24MHz 8채널 USB 로직 애널라이저` | 1 | I2C · Modbus RTU 파형 캡처 검증 |
