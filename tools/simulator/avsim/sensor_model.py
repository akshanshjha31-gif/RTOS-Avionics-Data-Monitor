"""Simulated IMU measurements for SIM_SENSOR frames.

Produces accelerometer (milli-g), gyro (0.01 deg/s) and temperature (0.01 C)
values for a unit held at a given roll/pitch, optionally rocking sinusoidally
about the roll axis, with Gaussian noise from a seeded generator so a run can
be repeated exactly.

The gravity vector matches the firmware's accelerometer attitude
(firmware/Application/processing.c):
    roll  = atan2(ay, az)
    pitch = atan2(-ax, sqrt(ay^2 + az^2))
"""
from __future__ import annotations

import math
import random
from dataclasses import dataclass, field
from typing import Optional

from .protocol import SimSensor, sat16


def gravity_g(roll_deg: float, pitch_deg: float) -> tuple:
    """Accelerometer reading (g) of a static unit at the given attitude."""
    r, p = math.radians(roll_deg), math.radians(pitch_deg)
    return (-math.sin(p), math.sin(r) * math.cos(p), math.cos(r) * math.cos(p))


def attitude_from_accel(ax: float, ay: float, az: float) -> tuple:
    """Inverse of gravity_g(), as computed by the firmware. Returns degrees."""
    roll = math.degrees(math.atan2(ay, az))
    pitch = math.degrees(math.atan2(-ax, math.hypot(ay, az)))
    return roll, pitch


@dataclass
class SensorModel:
    roll_deg: float = 0.0
    pitch_deg: float = 0.0
    wobble_deg: float = 0.0          # amplitude of a sinusoidal roll motion
    wobble_hz: float = 0.2
    temp_c: float = 25.0
    gyro_bias_dps: tuple = (0.0, 0.0, 0.0)
    accel_noise_mg: float = 4.0      # 1-sigma
    gyro_noise_dps: float = 0.05
    temp_noise_c: float = 0.02
    seed: Optional[int] = None
    # Fixed override (milli-g) for any axis, e.g. {0: 5000} for an out-of-range X.
    accel_override_mg: dict = field(default_factory=dict)
    _rng: random.Random = field(init=False, repr=False)

    def __post_init__(self):
        self._rng = random.Random(self.seed)

    def attitude(self, t: float) -> tuple:
        """(roll, pitch, roll_rate) in degrees and deg/s at time t seconds."""
        w = 2.0 * math.pi * self.wobble_hz
        roll = self.roll_deg + self.wobble_deg * math.sin(w * t)
        roll_rate = self.wobble_deg * w * math.cos(w * t)
        return roll, self.pitch_deg, roll_rate

    def sample(self, t: float) -> SimSensor:
        roll, pitch, roll_rate = self.attitude(t)
        g = gravity_g(roll, pitch)
        n = self._rng.gauss
        accel = [g[i] * 1000.0 + n(0.0, self.accel_noise_mg) for i in range(3)]
        for axis, value in self.accel_override_mg.items():
            accel[axis] = value
        gyro_true = (roll_rate, 0.0, 0.0)   # body rate about X for a roll motion
        gyro = [(gyro_true[i] + self.gyro_bias_dps[i] + n(0.0, self.gyro_noise_dps)) * 100.0
                for i in range(3)]
        temp = (self.temp_c + n(0.0, self.temp_noise_c)) * 100.0
        return SimSensor(accel_mg=tuple(sat16(a) for a in accel),
                         gyro_cdps=tuple(sat16(x) for x in gyro),
                         temp_cc=sat16(temp))
