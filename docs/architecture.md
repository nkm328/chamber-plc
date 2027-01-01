# 시스템 아키텍처 & PLC 상태 머신 (FSM) 설계

## 1. 대상 물리 환경
- **대상 프린터:** Bambu Lab A1 Combo (AMS Lite 외부 배치)
- **챔버 규격:** 9mm MDF 5장 + 3mm 투명 아크릴 전면 문 (외경 `700 × 770 × 740mm`, 내경 `682 × 761 × 722mm`)
- **냉각/배기:** 하부 메인보드 직결 찬공기 흡기팬(2핀 12V BLDC) + 상부 Ø100mm 배기팬(2핀 12V BLDC)

---

## 2. 4-Zone 전원 절연 아키텍처

| 구역 | 전압 | 구성 요소 | 안전 설계 근거 |
|---|---|---|---|
| **Zone 1 (AC 고전압)** | AC 220V | A1 본체 (자체 열 보호) + 천장 KFI 독립 연기감지기. 스마트 플러그 원격 차단은 옵션(미적용) | 저가 릴레이 AC 직접 배선 배제, MCU는 AC에 관여하지 않음 |
| **Zone 2 (현장 입력)** | 3.3V (Pull-up / I2C) | E-Stop(NC), RESET 버튼(보드 B1), AHT20(온습도), INA226 | E-Stop B접점(NC)으로 배선 단선 시 즉시 비상 정지, 50ms 디바운싱 |
| **Zone 3 (PLC 코어)** | 3.3V / 5V | NUCLEO-F401RE (내장 ST-LINK: SWD + USB 가상 COM) + (옵션) MAX3485 | FreeRTOS 100ms 스캔 루프 + 하드웨어 IWDG Watchdog(2초) |
| **Zone 4 (DC 부하)** | DC 12V (3A) | 포토커플러 절연 4CH 릴레이 + LM2596(`7.5V`/`5V`) + (옵션) 25kHz MOSFET | 포토커플러로 코일/부하 노이즈 절연, 2핀 BLDC 팬 무소음 절체 |

---

## 3. PLC 스캔 사이클 (100ms / 10Hz)

```text
[1. Input Scan]  DI 디바운싱(50ms) + AHT20/INA226 최신 샘플 읽기
       │
[2. Safety Check] E-Stop(NC) / 과열(≥55℃) / 센서 단선 / 과전류 판정 → 최우선 FAULT 래치
       │
[3. FSM Logic]   IDLE / RUN_AUTO / PURGE / MANUAL 상태 전이 및 히스테리시스(±2℃) 연산
       │
[4. Output Update] 4CH 릴레이(CH1~CH4) + PWM + Modbus 레지스터 갱신 + Watchdog Kick
```

---

## 4. 5-State FSM 상태 정의

| 상태 | 코드 | 진입 조건 | CH1 (ARGB 상태등 전원 / 색) | CH2 (팬 전원) | CH3 (알람/부저) | CH4 (배기 7.5↔12V) |
|---|---:|---|---|---|---|---|
| **IDLE** | `0` | 부팅 완료, PURGE 종료, FAULT 리셋 | HMI `MAN_LED` 추종 / **흰색** | OFF | OFF (녹색 대기) | LOW |
| **RUN_AUTO** | `1` | 온도 ≥ 30℃ 또는 HMI 운전 시작 | ON / **초록** | ON (하부 8V 상시) | OFF (녹색 운전) | 온도≥목표 시 HIGH (VOC 센서 미설치) (히스테리시스 -2℃) |
| **PURGE** | `2` | 출력 종료 또는 HMI 강제 환기 | ON / **파랑** | ON | 황색 점멸 | **HIGH (12V 최대, 기본 300초)** |
| **MANUAL** | `3` | HMI `AUTO_MODE=0` 전환 | HMI Coil 추종 / **주황** | HMI Coil 추종 | HMI Coil 추종 | HMI Coil 추종 *(안전 인터록 항상 우선)* |
| **FAULT** | `9` | E-Stop / 과열 / 센서 타임아웃 / 과전류 | ON / **빨강** | E-Stop시 OFF · 과열시 ON | **ON (적색 + 부저)** | 과열시 HIGH / E-Stop시 LOW |

- CH1 릴레이는 12V → LM2596(5V) 입력을 개폐해 ARGB 상태등 전원을 켜고 끕니다. 색은 펌웨어가 상태에 따라 Din 데이터로 지정합니다.
- 색 갱신은 색이 바뀌거나 CH1 재투입 후 약 200ms 뒤에만 수행합니다. WS2812 전송 중에는 인터럽트가 잠시(LED당 약 30µs) 막혀 Modbus 수신 바이트가 유실될 수 있기 때문입니다.

### FAULT 래치(Latch) & 복귀 규칙
- Fault 조건이 1회라도 성립하면 `FAULT` 상태가 **래치(유지)**됩니다.
- 모든 물리 이상 원인이 해소된 뒤 **물리 `RESET` 버튼** 또는 **HMI `CMD_RESET` Coil**이 들어와야만 `IDLE`로 복귀합니다.
- `FAULT` 진입 시 HMI는 스마트 플러그 차단 어댑터를 호출합니다. 현재는 하드웨어 미적용으로 **dry-run(로그만 기록)** 입니다.

---

## 5. 2핀 BLDC 쿨링팬 무소음 제어 전략
PC 케이스용 2핀 BLDC 팬에 저주파 PWM을 인가하면 내부 드라이버 칩에서 고주파 소음이 발생합니다.
- **기본 구성 (잡음 0%):** `LM2596`으로 `7.5V` 저소음 레일을 만들고, 릴레이 `CH4`의 `NC`에 `7.5V`, `NO`에 `12V`를 연결해 `OFF(CH2=0) / 7.5V 저속 / 12V 고속` 3단 무소음 제어.
- **심화 구성 (연속 PID):** `PA8`에서 `25kHz` 가청외 주파수 PWM 출력 → 로직레벨 MOSFET(`LR7843`) + 출력부 평활 필터(`470µF` + 쇼트키 다이오드).
