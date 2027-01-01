# Bambu Lab A1 Chamber PLC-HMI Control System

**STM32 NUCLEO-F401RE (ARM Cortex-M4 · FreeRTOS)** 기반의 산업용 PLC 아키텍처와 **PySide6 PC HMI/SCADA 대시보드**로 구현한 3D 프린터 챔버 자동제어·안전 인터록 시스템입니다.

---

## 주요 설계 특징 (Portfolio Highlights)

1. **4-Zone 전원 절연 & 안전 분리 (Safety-by-Design)**
   - **AC 220V (고전압):** 저가 DIY 릴레이 직접 배선을 배제하고, MCU는 AC 회로에 관여하지 않습니다. 프린터 자체 열 보호와 독립 연기감지기에 맡깁니다.
   - **DC 12V (부하 구동):** 포토커플러 절연 4채널 릴레이 모듈로 ARGB 상태등 전원·팬 주전원·경보 부저·2단 팬 절체(`7.5V ↔ 12V`)만 안전하게 제어합니다.
   - **3.3V/5V (제어 코어):** STM32F401RE + 하드웨어 Watchdog(`IWDG`) + B접점(`NC`) E-Stop으로 단선·펌웨어 정지 시 즉시 Fail-Safe 전환됩니다.
2. **산업용 PLC 스캔 구조 & 5-State FSM**
   - `100ms (10Hz)` 결정론적 스캔 사이클 (`입력 디바운싱 → 인터록 판정 → FSM 상태 전이 → 출력 갱신`).
   - 상태: `IDLE` · `RUN_AUTO` · `PURGE` · `MANUAL` · `FAULT (Latch)`.
   - **FAULT 래치(Latch):** 비상 원인이 사라져도 자동 재기동하지 않으며, 안전 확인 후 물리 `RESET` 버튼 또는 HMI Reset 명령으로만 복귀합니다.
3. **2핀 BLDC PC 팬 무소음 제어**
   - 저주파 PWM 시 발생하는 BLDC 고주파 소음을 피하기 위해 **LM2596(`7.5V`) + 릴레이 CH4(C–NC–NO) 3단 절체(`OFF / 7.5V / 12V`)**를 기본으로 지원하며, 심화 옵션으로 `25kHz` MOSFET PWM 출력 핀(`PA8`)을 제공합니다.
4. **표준 Modbus RTU (RS-485) + PySide6 HMI**
   - `CRC-16` 검증 포함 Modbus RTU 프로토콜(`FC01/03/04/05/06`)로 MCU(PLC)와 PC(HMI) 간 실시간 모니터링·원격 제어·CSV 알람 로그를 지원합니다.
   - 하드웨어 없이도 PC에서 열역학·센서·고장 주입을 즉시 검증할 수 있는 **내장 시뮬레이터**를 포함합니다.

---

## 폴더 구조

```text
chamber-plc/
├── docs/
│   ├── architecture.md      # 4-Zone 절연 구조, FSM 전이 규칙, Fail-Safe 설계
│   ├── modbus_map.md        # Modbus RTU 레지스터 맵 & Fault 코드 비트마스크
│   ├── wiring.md            # 배선 Netlist · 모듈 단위 시운전 순서
│   └── wiring_bom.md        # NUCLEO-F401RE 핀맵 · 배선 · BOM
├── firmware/
│   ├── platformio.ini       # NUCLEO-F401RE (nucleo_f401re) 빌드 설정
│   ├── lib/plc_core/        # 하드웨어 독립 C++17 PLC FSM + Modbus RTU 엔진
│   ├── src/                 # F401RE 핀맵 및 FreeRTOS 태스크 진입점
│   └── test/                # plc_core 단위 테스트 (C++)
├── hmi/
│   ├── modbus_rtu.py        # Modbus RTU 마스터 + CRC-16 + 레지스터 상수
│   ├── simulator.py         # 챔버 열역학 + PLC FSM 시뮬레이터
│   └── app.py               # PySide6 산업용 HMI / SCADA 데스크톱 앱
└── tests/
    └── test_hmi_and_plc.py  # 프로토콜 · 시뮬레이터 · HMI 자동화 테스트
```

---

## 빠른 실행

### 1. PySide6 HMI 대시보드 실행 (시뮬레이터 모드 — 하드웨어 없이 바로 실행)
```powershell
python -m hmi.app
```

### 2. Python 자동화 테스트 실행
```powershell
python -m unittest discover -s tests -v
```

### 3. STM32F401RE 펌웨어 빌드 (PlatformIO)
```powershell
cd firmware
pio run -e nucleo_f401re
```

---

## 문서 링크
- [시스템 아키텍처 & FSM 설계](docs/architecture.md)
- [Modbus RTU 레지스터 & Fault 규격](docs/modbus_map.md)
- [NUCLEO-F401RE 핀맵 · 배선 · BOM](docs/wiring_bom.md)
- [배선도 (Netlist) · 시운전 순서](docs/wiring.md)
