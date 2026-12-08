"""Background SIM_SENSOR stream at a fixed rate."""
from __future__ import annotations

import threading
import time
from typing import Optional

from .link import Link
from .sensor_model import SensorModel


class SimStreamer:
    """Sends model.sample(t) every 1/rate_hz seconds until stopped.

    `model` may be replaced while running (e.g. to switch to out-of-range data).
    """

    def __init__(self, link: Link, model: SensorModel, rate_hz: float = 50.0):
        self.link = link
        self.model = model
        self.rate_hz = rate_hz
        self.sent = 0
        self.last_send_t: Optional[float] = None
        self._stop = threading.Event()
        self._thread: Optional[threading.Thread] = None

    @property
    def running(self) -> bool:
        return self._thread is not None and self._thread.is_alive()

    def start(self) -> "SimStreamer":
        self._stop.clear()
        self._thread = threading.Thread(target=self._run, name="avsim-sim", daemon=True)
        self._thread.start()
        return self

    def stop(self) -> None:
        self._stop.set()
        if self._thread is not None:
            self._thread.join(timeout=1.0)

    def _run(self) -> None:
        period = 1.0 / self.rate_hz
        t0 = time.perf_counter()
        k = 0
        while not self._stop.is_set():
            delay = t0 + k * period - time.perf_counter()
            if delay > 0:
                if self._stop.wait(delay):
                    break
            elif delay < -0.5:          # fell far behind (PC busy): re-anchor
                t0, k = time.perf_counter(), 0
            self.link.sim_sensor(self.model.sample(k * period))
            self.last_send_t = time.monotonic()
            self.sent += 1
            k += 1
