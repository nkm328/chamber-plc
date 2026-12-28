"""AC 220V safety cutoff adapter via KC-certified TP-Link Tapo P110 smart plug."""

from __future__ import annotations

from dataclasses import dataclass
from datetime import datetime
from typing import List, Optional


@dataclass
class CutoffEvent:
    timestamp: str
    reason: str
    executed: bool
    note: str


class TapoSafetyCutoff:
    """Decouples high-voltage AC 220V printer shutdown from low-voltage MCU relays."""

    def __init__(self, host: Optional[str] = None, dry_run: bool = True) -> None:
        self.host = host
        self.dry_run = dry_run
        self.ac_power_on = True
        self.events: List[CutoffEvent] = []

    def emergency_cutoff(self, reason: str) -> CutoffEvent:
        ts = datetime.now().strftime("%Y-%m-%d %H:%M:%S")
        self.ac_power_on = False
        if self.dry_run or not self.host:
            ev = CutoffEvent(
                timestamp=ts,
                reason=reason,
                executed=True,
                note="DRY-RUN: Tapo P110 AC 220V OFF 시뮬레이션 완료",
            )
            self.events.append(ev)
            return ev

        # Real Tapo P110 local API integration hook (requires python-kasa / tapo credentials in .env)
        ev = CutoffEvent(
            timestamp=ts,
            reason=reason,
            executed=False,
            note=f"Tapo P110({self.host}) 실기기 제어는 .env 자격증명 연동 후 활성화",
        )
        self.events.append(ev)
        return ev

    def restore_power(self) -> None:
        self.ac_power_on = True
