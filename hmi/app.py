"""PySide6 Industrial HMI / SCADA Dashboard for Bambu Lab A1 Chamber PLC."""

from __future__ import annotations

from collections import deque
import csv
from datetime import datetime
from pathlib import Path
import sys
from typing import Deque, List, Optional, Tuple

from PySide6.QtCore import Qt, QTimer
from PySide6.QtGui import QColor, QFont, QPainter, QPainterPath, QPen
from PySide6.QtWidgets import (
    QApplication,
    QCheckBox,
    QComboBox,
    QDoubleSpinBox,
    QFileDialog,
    QFrame,
    QGridLayout,
    QGroupBox,
    QHBoxLayout,
    QLabel,
    QMainWindow,
    QMessageBox,
    QPushButton,
    QSpinBox,
    QTableWidget,
    QTableWidgetItem,
    QVBoxLayout,
    QWidget,
)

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
    HOLD_OVERTEMP_LIM_X10,
    HOLD_TARGET_TEMP_X10,
    FaultMask,
    PlcState,
    PlcTelemetry,
    SerialModbusMaster,
)
from .simulator import ChamberPlcSimulator
from .tapo_cutoff import TapoSafetyCutoff


STYLE_SHEET = """
QMainWindow, QWidget {
    background-color: #0f131a;
    color: #e6edf3;
    font-family: "Malgun Gothic", "Segoe UI", sans-serif;
    font-size: 12.5px;
}
QGroupBox {
    background-color: #161c26;
    border: 1px solid #263042;
    border-radius: 8px;
    margin-top: 10px;
    padding: 12px 10px 10px 10px;
    font-weight: 700;
    color: #9fb0c7;
}
QGroupBox::title {
    subcontrol-origin: margin;
    left: 10px;
    padding: 0 6px;
}
QFrame[card="true"] {
    background-color: #161c26;
    border: 1px solid #263042;
    border-radius: 8px;
}
QPushButton {
    background-color: #222c3c;
    border: 1px solid #33425a;
    border-radius: 6px;
    padding: 6px 12px;
    font-weight: 600;
    color: #e6edf3;
}
QPushButton:hover {
    background-color: #2c394d;
    border-color: #4c6284;
}
QPushButton:disabled {
    background-color: #151a23;
    color: #556173;
    border-color: #202836;
}
QPushButton[role="primary"] {
    background-color: #2563eb;
    border-color: #3b82f6;
    color: #ffffff;
}
QPushButton[role="primary"]:hover { background-color: #1d4ed8; }
QPushButton[role="danger"] {
    background-color: #b91c1c;
    border-color: #ef4444;
    color: #ffffff;
}
QPushButton[role="danger"]:hover { background-color: #991b1b; }
QPushButton[role="warn"] {
    background-color: #b45309;
    border-color: #f59e0b;
    color: #ffffff;
}
QComboBox, QSpinBox, QDoubleSpinBox {
    background-color: #0f131a;
    border: 1px solid #33425a;
    border-radius: 5px;
    padding: 4px 8px;
    color: #e6edf3;
}
QTableWidget {
    background-color: #0f131a;
    alternate-background-color: #141a24;
    border: 1px solid #263042;
    gridline-color: #202836;
    border-radius: 6px;
}
QHeaderView::section {
    background-color: #1b2230;
    color: #9fb0c7;
    padding: 5px;
    border: none;
    border-bottom: 1px solid #263042;
    font-weight: 700;
}
"""


class TrendChartWidget(QFrame):
    """Lightweight real-time dual-series chart (Temperature C & VOC Index)."""

    def __init__(self, max_points: int = 120) -> None:
        super().__init__()
        self.setProperty("card", True)
        self.setMinimumHeight(185)
        self._temps: Deque[float] = deque(maxlen=max_points)
        self._vocs: Deque[int] = deque(maxlen=max_points)
        self.overtemp_c: float = 55.0
        self.target_c: float = 40.0

    def push(self, temp_c: float, voc: int) -> None:
        self._temps.append(temp_c)
        self._vocs.append(voc)
        self.update()

    def paintEvent(self, event) -> None:  # noqa: N802
        super().paintEvent(event)
        p = QPainter(self)
        p.setRenderHint(QPainter.Antialiasing)
        r = self.rect().adjusted(44, 24, -44, -22)

        # Grid
        p.setPen(QPen(QColor("#232d3f"), 1))
        for i in range(5):
            y = r.top() + int(r.height() * i / 4)
            p.drawLine(r.left(), y, r.right(), y)

        # Left Y-axis labels (Temp 20..70 C)
        p.setPen(QColor("#94a3b8"))
        p.setFont(QFont("Consolas", 8))
        t_min, t_max = 20.0, 70.0
        for i, val in enumerate((70, 58, 45, 33, 20)):
            y = r.top() + int(r.height() * i / 4)
            p.drawText(6, y + 4, f"{val}°C")

        # Right Y-axis labels (VOC 0..400)
        for i, val in enumerate((400, 300, 200, 100, 0)):
            y = r.top() + int(r.height() * i / 4)
            p.drawText(r.right() + 6, y + 4, f"{val}")

        def y_for_temp(t: float) -> float:
            ratio = (max(t_min, min(t_max, t)) - t_min) / (t_max - t_min)
            return r.bottom() - ratio * r.height()

        def y_for_voc(v: float) -> float:
            ratio = max(0.0, min(400.0, v)) / 400.0
            return r.bottom() - ratio * r.height()

        # Overtemp dashed line
        p.setPen(QPen(QColor("#ef4444"), 1.2, Qt.DashLine))
        y_ot = int(y_for_temp(self.overtemp_c))
        p.drawLine(r.left(), y_ot, r.right(), y_ot)
        p.drawText(r.left() + 4, y_ot - 4, f"과열 차단 {self.overtemp_c:.0f}°C")

        # Target temp dotted line
        p.setPen(QPen(QColor("#38bdf8"), 1.0, Qt.DotLine))
        y_tg = int(y_for_temp(self.target_c))
        p.drawLine(r.left(), y_tg, r.right(), y_tg)

        # Legend
        p.setPen(QColor("#fb923c"))
        p.drawText(r.left(), 15, "━━ 온도 (°C)")
        p.setPen(QColor("#34d399"))
        p.drawText(r.left() + 92, 15, "━━ VOC 지수")

        n = len(self._temps)
        if n < 2:
            return

        step_x = r.width() / max(1, (self._temps.maxlen or 120) - 1)
        x_start = r.right() - step_x * (n - 1)

        # VOC path
        voc_path = QPainterPath()
        for idx, v in enumerate(self._vocs):
            x = x_start + idx * step_x
            y = y_for_voc(v)
            voc_path.moveTo(x, y) if idx == 0 else voc_path.lineTo(x, y)
        p.setPen(QPen(QColor("#34d399"), 1.8))
        p.drawPath(voc_path)

        # Temp path
        temp_path = QPainterPath()
        for idx, t in enumerate(self._temps):
            x = x_start + idx * step_x
            y = y_for_temp(t)
            temp_path.moveTo(x, y) if idx == 0 else temp_path.lineTo(x, y)
        p.setPen(QPen(QColor("#fb923c"), 2.2))
        p.drawPath(temp_path)


class KpiCard(QFrame):
    def __init__(self, title: str, unit: str, accent: str) -> None:
        super().__init__()
        self.setProperty("card", True)
        lay = QVBoxLayout(self)
        lay.setContentsMargins(12, 10, 12, 10)
        lay.setSpacing(2)
        lbl_t = QLabel(title)
        lbl_t.setStyleSheet("color: #8b9bb4; font-size: 11px; font-weight: 700;")
        self.val_lbl = QLabel("--")
        self.val_lbl.setStyleSheet(f"color: {accent}; font-size: 22px; font-weight: 800; font-family: Consolas;")
        self.unit_lbl = QLabel(unit)
        self.unit_lbl.setStyleSheet("color: #64748b; font-size: 11px;")
        lay.addWidget(lbl_t)
        lay.addWidget(self.val_lbl)
        lay.addWidget(self.unit_lbl)

    def set_value(self, text: str) -> None:
        self.val_lbl.setText(text)


class IndicatorBadge(QLabel):
    def __init__(self, text: str) -> None:
        super().__init__(text)
        self.setAlignment(Qt.AlignCenter)
        self.setMinimumHeight(30)
        self.set_state(False)

    def set_state(self, active: bool, active_bg: str = "#059669") -> None:
        if active:
            self.setStyleSheet(
                f"background:{active_bg}; color:#ffffff; border-radius:6px; font-weight:700; padding:4px 8px;"
            )
        else:
            self.setStyleSheet(
                "background:#1b2230; color:#64748b; border:1px solid #263042; border-radius:6px; font-weight:600; padding:4px 8px;"
            )


class ChamberHmiWindow(QMainWindow):
    def __init__(self) -> None:
        super().__init__()
        self.setWindowTitle("A1 Chamber PLC-HMI · STM32F411 / Modbus RTU SCADA")
        self.resize(1120, 740)

        self.sim = ChamberPlcSimulator()
        self.serial_master: Optional[SerialModbusMaster] = None
        self.tapo = TapoSafetyCutoff(dry_run=True)
        self.alarm_rows: List[Tuple[str, str, str, str]] = []
        self._last_state: Optional[PlcState] = None
        self._last_fault: FaultMask = FaultMask.NONE
        self._hb_seq = 0
        self._hb_tick = 0

        self._build_ui()
        self._log_event("INFO", "HMI 시작", "내장 PLC + 챔버 열역학 시뮬레이터 모드로 연결됨")

        self.timer = QTimer(self)
        self.timer.timeout.connect(self._on_tick)
        self.timer.start(200)

    @property
    def _backend(self):
        return self.serial_master if self.serial_master is not None else self.sim

    def _build_ui(self) -> None:
        root = QWidget()
        self.setCentralWidget(root)
        main = QVBoxLayout(root)
        main.setContentsMargins(14, 12, 14, 12)
        main.setSpacing(10)

        # Top header bar
        top = QHBoxLayout()
        self.state_badge = QLabel("IDLE (대기)")
        self.state_badge.setMinimumWidth(210)
        self.state_badge.setAlignment(Qt.AlignCenter)
        self.state_badge.setStyleSheet(
            "background:#1e293b; color:#e2e8f0; border-radius:7px; padding:7px 14px; font-size:14px; font-weight:800;"
        )

        self.ac_badge = QLabel("AC 220V (Tapo P110): ON")
        self.ac_badge.setStyleSheet(
            "background:#14532d; color:#bbf7d0; border-radius:7px; padding:6px 12px; font-weight:700;"
        )

        self.port_combo = QComboBox()
        self.port_combo.addItem("시뮬레이터 (내장 PLC)")
        self._refresh_ports()

        self.btn_connect = QPushButton("연결 적용")
        self.btn_connect.clicked.connect(self._apply_connection)

        self.btn_reset_fault = QPushButton("FAULT 리셋")
        self.btn_reset_fault.setProperty("role", "warn")
        self.btn_reset_fault.clicked.connect(self._send_reset)

        top.addWidget(self.state_badge)
        top.addWidget(self.ac_badge)
        top.addStretch(1)
        top.addWidget(QLabel("연결:"))
        top.addWidget(self.port_combo)
        top.addWidget(self.btn_connect)
        top.addWidget(self.btn_reset_fault)
        main.addLayout(top)

        # Middle split: Left Telemetry + Chart | Right PLC Control + Fault Injection
        mid = QHBoxLayout()
        mid.setSpacing(12)

        left = QVBoxLayout()
        left.setSpacing(10)

        # KPI Grid
        kpi_row = QHBoxLayout()
        self.kpi_temp = KpiCard("챔버 온도 (BME680)", "목표 40.0°C / 차단 55.0°C", "#fb923c")
        self.kpi_humid = KpiCard("상대 습도", "%RH", "#38bdf8")
        self.kpi_voc = KpiCard("VOC 공기질 지수", "기준 180 초과 시 12V 배기", "#34d399")
        self.kpi_curr = KpiCard("12V 부하 전류 (INA226)", "과전류 차단 2500mA", "#c084fc")
        for card in (self.kpi_temp, self.kpi_humid, self.kpi_voc, self.kpi_curr):
            kpi_row.addWidget(card)
        left.addLayout(kpi_row)

        # Live Trend Chart
        self.chart = TrendChartWidget()
        left.addWidget(self.chart)

        # I/O Indicator strip
        io_box = QGroupBox("실시간 PLC I/O 상태 (4CH 절연 릴레이 · 디지털 입력)")
        io_grid = QGridLayout(io_box)
        self.ind_ch1 = IndicatorBadge("DO0 · CH1 LED")
        self.ind_ch2 = IndicatorBadge("DO1 · CH2 팬 전원")
        self.ind_ch3 = IndicatorBadge("DO2 · CH3 알람/부저")
        self.ind_ch4 = IndicatorBadge("DO3 · CH4 배기 12V")
        self.ind_estop = IndicatorBadge("DI0 · E-STOP (NC)")
        self.ind_door = IndicatorBadge("DI1 · 도어 스위치")
        for idx, w in enumerate((self.ind_ch1, self.ind_ch2, self.ind_ch3, self.ind_ch4, self.ind_estop, self.ind_door)):
            io_grid.addWidget(w, idx // 3, idx % 3)
        left.addWidget(io_box)

        mid.addLayout(left, 3)

        # Right panel
        right = QVBoxLayout()
        right.setSpacing(10)

        # PLC Sequence Control
        ctrl_box = QGroupBox("PLC 운전 제어 (Modbus Coils / Holding)")
        ctrl_lay = QVBoxLayout(ctrl_box)

        mode_row = QHBoxLayout()
        self.btn_auto = QPushButton("자동 (AUTO)")
        self.btn_auto.setProperty("role", "primary")
        self.btn_manual = QPushButton("수동 (MANUAL)")
        self.btn_auto.clicked.connect(lambda: self._set_mode(True))
        self.btn_manual.clicked.connect(lambda: self._set_mode(False))
        mode_row.addWidget(self.btn_auto)
        mode_row.addWidget(self.btn_manual)
        ctrl_lay.addLayout(mode_row)

        seq_row = QHBoxLayout()
        self.btn_run = QPushButton("운전 시작")
        self.btn_stop = QPushButton("종료 → 환기")
        self.btn_purge = QPushButton("강제 환기")
        self.btn_run.clicked.connect(self._cmd_run_start)
        self.btn_stop.clicked.connect(self._cmd_run_stop)
        self.btn_purge.clicked.connect(self._cmd_purge)
        seq_row.addWidget(self.btn_run)
        seq_row.addWidget(self.btn_stop)
        seq_row.addWidget(self.btn_purge)
        ctrl_lay.addLayout(seq_row)

        # Setpoints
        sp_grid = QGridLayout()
        self.sp_target = QDoubleSpinBox()
        self.sp_target.setRange(25.0, 50.0)
        self.sp_target.setSingleStep(1.0)
        self.sp_target.setValue(40.0)
        self.sp_target.setSuffix(" °C")
        self.sp_target.valueChanged.connect(self._on_setpoint_changed)

        self.sp_overtemp = QDoubleSpinBox()
        self.sp_overtemp.setRange(45.0, 68.0)
        self.sp_overtemp.setSingleStep(1.0)
        self.sp_overtemp.setValue(55.0)
        self.sp_overtemp.setSuffix(" °C")
        self.sp_overtemp.valueChanged.connect(self._on_setpoint_changed)

        sp_grid.addWidget(QLabel("배기 고속 기준:"), 0, 0)
        sp_grid.addWidget(self.sp_target, 0, 1)
        sp_grid.addWidget(QLabel("과열 비상 차단:"), 1, 0)
        sp_grid.addWidget(self.sp_overtemp, 1, 1)
        ctrl_lay.addLayout(sp_grid)

        # Manual relay checkboxes
        self.chk_man_led = QCheckBox("수동 CH1 · 12V COB LED")
        self.chk_man_fan = QCheckBox("수동 CH2 · 12V 팬 주전원")
        self.chk_man_alarm = QCheckBox("수동 CH3 · 경보/부저 테스트")
        self.chk_man_high = QCheckBox("수동 CH4 · 배기 고속 (12V)")
        for chk, coil in (
            (self.chk_man_led, COIL_MAN_LED),
            (self.chk_man_fan, COIL_MAN_FAN_PWR),
            (self.chk_man_alarm, COIL_MAN_ALARM),
            (self.chk_man_high, COIL_MAN_EXH_HIGH),
        ):
            chk.setEnabled(False)
            chk.toggled.connect(lambda checked, c=coil: self._write_coil(c, checked))
            ctrl_lay.addWidget(chk)

        right.addWidget(ctrl_box)

        # Simulator Fault Injection panel
        self.sim_box = QGroupBox("시뮬레이터 현장 조건 / 고장 주입 (테스트용)")
        sim_lay = QVBoxLayout(self.sim_box)
        self.chk_sim_heat = QCheckBox("A1 프린터 가열 시뮬레이션 (온도·VOC 상승)")
        self.chk_sim_door = QCheckBox("챔버 전면 도어 열림 (MC-38)")
        self.chk_sim_estop = QCheckBox("E-STOP 비상정지 (B접점 NC 개방)")
        self.chk_sim_sensor = QCheckBox("I2C 센서 단선 주입 (BME680)")
        self.chk_sim_oc = QCheckBox("12V 과전류 주입 (2850mA)")

        self.chk_sim_heat.toggled.connect(lambda v: setattr(self.sim.plant, "printer_heating", v))
        self.chk_sim_door.toggled.connect(lambda v: setattr(self.sim.plant, "door_open", v))
        self.chk_sim_estop.toggled.connect(lambda v: setattr(self.sim.plant, "estop_nc_open", v))
        self.chk_sim_sensor.toggled.connect(lambda v: setattr(self.sim.plant, "sensor_disconnected", v))
        self.chk_sim_oc.toggled.connect(lambda v: setattr(self.sim.plant, "inject_overcurrent", v))

        for w in (self.chk_sim_heat, self.chk_sim_door, self.chk_sim_estop, self.chk_sim_sensor, self.chk_sim_oc):
            sim_lay.addWidget(w)

        btn_overheat = QPushButton("과열(58°C) 즉시 주입")
        btn_overheat.setProperty("role", "danger")
        btn_overheat.clicked.connect(self._inject_overheat)
        sim_lay.addWidget(btn_overheat)

        right.addWidget(self.sim_box)
        right.addStretch(1)
        mid.addLayout(right, 2)
        main.addLayout(mid)

        # Bottom Alarm & Event Log
        log_box = QGroupBox("알람 · 인터록 · 상태 전이 이력")
        log_lay = QVBoxLayout(log_box)
        log_head = QHBoxLayout()
        self.purge_lbl = QLabel("환기 잔여: 0s | 배기 듀티: 0%")
        self.purge_lbl.setStyleSheet("color:#94a3b8; font-family:Consolas;")
        btn_csv = QPushButton("이력 CSV 내보내기")
        btn_csv.clicked.connect(self._export_csv)
        log_head.addWidget(self.purge_lbl)
        log_head.addStretch(1)
        log_head.addWidget(btn_csv)
        log_lay.addLayout(log_head)

        self.log_table = QTableWidget(0, 4)
        self.log_table.setHorizontalHeaderLabels(["시각", "등급", "구분", "상세 내용"])
        self.log_table.horizontalHeader().setStretchLastSection(True)
        self.log_table.setAlternatingRowColors(True)
        self.log_table.setMaximumHeight(145)
        log_lay.addWidget(self.log_table)
        main.addWidget(log_box)

    def _refresh_ports(self) -> None:
        try:
            from serial.tools import list_ports

            for p in list_ports.comports():
                self.port_combo.addItem(f"{p.device} ({p.description})", p.device)
        except Exception:
            pass

    def _apply_connection(self) -> None:
        if self.serial_master:
            self.serial_master.close()
            self.serial_master = None

        port = self.port_combo.currentData()
        if not port:
            self.sim_box.setEnabled(True)
            self._log_event("INFO", "연결 전환", "내장 PLC 시뮬레이터 활성화")
            return

        try:
            self.serial_master = SerialModbusMaster(port=port)
            self.sim_box.setEnabled(False)
            self._log_event("INFO", "시리얼 연결", f"Modbus RTU 연결됨: {port}")
        except Exception as exc:
            QMessageBox.warning(self, "연결 실패", f"{port} 열기 실패:\n{exc}")
            self.port_combo.setCurrentIndex(0)

    def _write_coil(self, addr: int, val: bool) -> None:
        try:
            self._backend.write_coil(addr, val)
        except Exception as exc:
            self._log_event("WARN", "통신 오류", str(exc))

    def _set_mode(self, auto: bool) -> None:
        self._write_coil(COIL_AUTO_MODE, auto)
        for chk in (self.chk_man_led, self.chk_man_fan, self.chk_man_alarm, self.chk_man_high):
            chk.setEnabled(not auto)
        self.btn_auto.setProperty("role", "primary" if auto else "")
        self.btn_manual.setProperty("role", "" if auto else "primary")
        self.style().unpolish(self.btn_auto)
        self.style().polish(self.btn_auto)
        self.style().unpolish(self.btn_manual)
        self.style().polish(self.btn_manual)

    def _cmd_run_start(self) -> None:
        self._set_mode(True)
        self._write_coil(COIL_CMD_RUN, True)

    def _cmd_run_stop(self) -> None:
        self._write_coil(COIL_CMD_RUN, False)

    def _cmd_purge(self) -> None:
        self._set_mode(True)
        self._write_coil(COIL_CMD_PURGE, True)

    def _send_reset(self) -> None:
        self._write_coil(COIL_CMD_RESET, True)
        if not self.tapo.ac_power_on:
            self.tapo.restore_power()
            self._log_event("INFO", "AC 복구", "Tapo P110 AC 220V 전원 복구 준비 완료")

    def _on_setpoint_changed(self) -> None:
        t_x10 = int(round(self.sp_target.value() * 10))
        ot_x10 = int(round(self.sp_overtemp.value() * 10))
        self.chart.target_c = self.sp_target.value()
        self.chart.overtemp_c = self.sp_overtemp.value()
        try:
            self._backend.write_holding(HOLD_TARGET_TEMP_X10, t_x10)
            self._backend.write_holding(HOLD_OVERTEMP_LIM_X10, ot_x10)
        except Exception:
            pass

    def _inject_overheat(self) -> None:
        self.sim.plant.temp_c = max(self.sim.plant.temp_c, self.sp_overtemp.value() + 3.0)

    def _log_event(self, level: str, kind: str, detail: str) -> None:
        ts = datetime.now().strftime("%H:%M:%S")
        self.alarm_rows.append((ts, level, kind, detail))
        row = self.log_table.rowCount()
        self.log_table.insertRow(row)
        for col, text in enumerate((ts, level, kind, detail)):
            item = QTableWidgetItem(text)
            if level == "FAULT":
                item.setForeground(QColor("#f87171"))
            elif level == "WARN":
                item.setForeground(QColor("#fbbf24"))
            self.log_table.setItem(row, col, item)
        self.log_table.scrollToBottom()

    def _export_csv(self) -> None:
        path, _ = QFileDialog.getSaveFileName(
            self, "알람 이력 저장", str(Path.cwd() / "chamber_plc_alarms.csv"), "CSV Files (*.csv)"
        )
        if not path:
            return
        with open(path, "w", newline="", encoding="utf-8-sig") as f:
            writer = csv.writer(f)
            writer.writerow(["Time", "Level", "Category", "Detail"])
            writer.writerows(self.alarm_rows)
        self._log_event("INFO", "CSV 저장", Path(path).name)

    def _on_tick(self) -> None:
        self._hb_tick += 1
        if self._hb_tick >= 5:
            self._hb_tick = 0
            self._hb_seq = (self._hb_seq + 1) & 0xFFFF
            try:
                self._backend.write_holding(HOLD_HMI_HEARTBEAT, self._hb_seq)
            except Exception:
                pass

        try:
            t = self.sim.step(0.2) if self.serial_master is None else self.serial_master.read_telemetry()
        except Exception as exc:
            self._log_event("WARN", "폴링 실패", str(exc))
            return

        self._apply_telemetry(t)

    def _apply_telemetry(self, t: PlcTelemetry) -> None:
        # State badge styling
        badge_colors = {
            PlcState.IDLE: ("#1e293b", "#cbd5e1"),
            PlcState.RUN_AUTO: ("#065f46", "#a7f3d0"),
            PlcState.PURGE: ("#92400e", "#fde68a"),
            PlcState.MANUAL: ("#1d4ed8", "#dbeafe"),
            PlcState.FAULT: ("#991b1b", "#fecaca"),
        }
        bg, fg = badge_colors[t.state]
        self.state_badge.setText(t.state.label)
        self.state_badge.setStyleSheet(
            f"background:{bg}; color:{fg}; border-radius:7px; padding:7px 14px; font-size:14px; font-weight:800;"
        )

        # KPI cards
        self.kpi_temp.set_value(f"{t.temp_c:.1f} °C")
        self.kpi_humid.set_value(f"{t.humid_rh:.1f} %")
        self.kpi_voc.set_value(f"{t.voc_index}")
        self.kpi_curr.set_value(f"{t.curr_ma} mA")
        self.chart.push(t.temp_c, t.voc_index)

        # I/O indicators
        self.ind_ch1.set_state(t.ch1_led, "#ca8a04")
        self.ind_ch2.set_state(t.ch2_fan_pwr, "#059669")
        self.ind_ch3.set_state(t.ch3_alarm, "#dc2626")
        self.ind_ch4.set_state(t.ch4_exh_high, "#ea580c")
        self.ind_estop.set_state(t.estop_tripped, "#dc2626")
        self.ind_door.set_state(t.door_open, "#2563eb")

        self.purge_lbl.setText(f"환기 잔여: {t.purge_rem_s}s | 배기 듀티: {t.exh_pwm_pct}%")

        # State / Fault transition logging & AC 220V safety cutoff
        if self._last_state is not None and t.state != self._last_state:
            lvl = "FAULT" if t.state == PlcState.FAULT else "INFO"
            self._log_event(lvl, "상태 전이", f"{self._last_state.name} → {t.state.name}")
        self._last_state = t.state

        new_faults = t.fault_mask & ~self._last_fault
        if new_faults:
            desc = ", ".join(new_faults.describe())
            self._log_event("FAULT", "인터록 트립", desc)
            ev = self.tapo.emergency_cutoff(desc)
            self._log_event("FAULT", "AC 220V 차단", ev.note)
        self._last_fault = t.fault_mask

        if self.tapo.ac_power_on:
            self.ac_badge.setText("AC 220V (Tapo P110): ON")
            self.ac_badge.setStyleSheet(
                "background:#14532d; color:#bbf7d0; border-radius:7px; padding:6px 12px; font-weight:700;"
            )
        else:
            self.ac_badge.setText("AC 220V (Tapo P110): CUTOFF")
            self.ac_badge.setStyleSheet(
                "background:#7f1d1d; color:#fecaca; border-radius:7px; padding:6px 12px; font-weight:800;"
            )


def main() -> int:
    app = QApplication(sys.argv)
    app.setStyleSheet(STYLE_SHEET)
    win = ChamberHmiWindow()
    win.show()
    return app.exec()


if __name__ == "__main__":
    raise SystemExit(main())
