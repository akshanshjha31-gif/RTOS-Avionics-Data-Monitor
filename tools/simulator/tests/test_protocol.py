"""Protocol tests against ICD-001 rev A. Standard library only.

Run from tools/simulator:   python -m unittest discover -s tests -v
"""
import math
import struct
import unittest

from avsim.protocol import (
    COMMAND_LENGTHS, MAX_FRAME, MESSAGE_CLASSES, Ack, FaultInject, Frame, FrameParser,
    Info, MsgType, ParseError, SeqTracker, SensorData, SetMode, SimSensor, Status, Timing,
    crc16, encode_frame, encode_message, sat16,
)
from avsim.sensor_model import SensorModel, attitude_from_accel, gravity_g


class CrcTest(unittest.TestCase):
    def test_check_value(self):
        # ICD §2: CRC-16/CCITT-FALSE check value for "123456789" is 0x29B1
        self.assertEqual(crc16(b"123456789"), 0x29B1)

    def test_empty(self):
        self.assertEqual(crc16(b""), 0xFFFF)

    def test_incremental(self):
        self.assertEqual(crc16(b"6789", crc16(b"12345")), 0x29B1)


class FrameTest(unittest.TestCase):
    def test_ping_example_from_icd(self):
        # ICD §2: PING with SEQ = 1 is A5 5A 01 05 01 00 00 CRC_L CRC_H
        f = encode_frame(MsgType.PING, 1)
        self.assertEqual(f[:7], bytes([0xA5, 0x5A, 0x01, 0x05, 0x01, 0x00, 0x00]))
        self.assertEqual(struct.unpack("<H", f[7:])[0], crc16(f[2:7]))
        self.assertEqual(len(f), 9)

    def test_crc_covers_version_to_payload(self):
        f = encode_frame(0x42, 0xBEEF, b"\x01\x02\x03")
        self.assertEqual(f[4:6], b"\xEF\xBE")          # little-endian SEQ
        self.assertEqual(struct.unpack("<H", f[-2:])[0], crc16(f[2:-2]))

    def test_max_payload(self):
        self.assertEqual(len(encode_frame(1, 0, bytes(64))), MAX_FRAME)
        with self.assertRaises(ValueError):
            encode_frame(1, 0, bytes(65))

    def test_seq_wraps(self):
        self.assertEqual(encode_frame(5, 0x1_0001)[4:6], b"\x01\x00")


class MessageLayoutTest(unittest.TestCase):
    # ICD §4 payload lengths
    EXPECTED = {
        MsgType.SIM_SENSOR: 14, MsgType.SET_MODE: 1, MsgType.FAULT_INJECT: 4,
        MsgType.SENSOR_DATA: 27, MsgType.STATUS: 48, MsgType.ACK: 4, MsgType.FAULT_EVENT: 9,
        MsgType.TIMING: 46, MsgType.FAULT_COUNTERS: 16, MsgType.INFO: 17,
    }

    def test_lengths(self):
        for t, n in self.EXPECTED.items():
            self.assertEqual(MESSAGE_CLASSES[t].size(), n, MsgType(t).name)
        self.assertEqual(COMMAND_LENGTHS[MsgType.CLEAR_HISTORY], 0)
        self.assertEqual(COMMAND_LENGTHS[MsgType.PING], 0)

    def test_sim_sensor_layout(self):
        m = SimSensor(accel_mg=(1, -2, 1000), gyro_cdps=(-100, 200, -32768), temp_cc=2512)
        p = m.to_payload()
        self.assertEqual(p[0:2], b"\x01\x00")
        self.assertEqual(p[2:4], b"\xFE\xFF")          # -2, two's complement
        self.assertEqual(p[10:12], b"\x00\x80")        # -32768
        self.assertEqual(struct.unpack("<h", p[12:14])[0], 2512)
        self.assertEqual(SimSensor.from_payload(p), m)

    def test_fault_inject_layout(self):
        # Same bytes as tests/unit/test_msg_codec.c: id 2, enable, 1000 ms
        self.assertEqual(FaultInject(id=2, enable=1, duration_ms=1000).to_payload(),
                         bytes([2, 1, 0xE8, 0x03]))

    def test_sensor_data_offsets(self):
        m = SensorData(sample_seq=0x0102, tick_ms=0x03040506, accel_mg=(1, 2, 3), gyro_cdps=(4, 5, 6),
                       temp_cc=7, roll_cdeg=-18000, pitch_cdeg=9000, source=1, flags=0x0021)
        p = m.to_payload()
        self.assertEqual(p[0:2], b"\x02\x01")
        self.assertEqual(p[2:6], b"\x06\x05\x04\x03")
        self.assertEqual(struct.unpack_from("<h", p, 20)[0], -18000)
        self.assertEqual(struct.unpack_from("<h", p, 22)[0], 9000)
        self.assertEqual(p[24], 1)
        self.assertEqual(struct.unpack_from("<H", p, 25)[0], 0x0021)
        self.assertEqual(SensorData.from_payload(p), m)

    def test_status_offsets(self):
        m = Status(uptime_ms=1, system_state=2, source=1, active_faults=0x0004, history_faults=0x00FF,
                   heartbeat_ok_mask=0x1F, fi_active_mask=0x02, queue_overflows=3, uart_crc_errors=4,
                   uart_frame_errors=5, uart_seq_errors=6, uart_rx_ok=7, i2c_errors=8,
                   invalid_samples=9, diag_drops=10, seq_missing=11)
        p = m.to_payload()
        self.assertEqual(p[4], 2)
        self.assertEqual(p[10], 0x1F)
        self.assertEqual(p[11], 0x02)
        self.assertEqual(struct.unpack_from("<I", p, 16)[0], 4)
        self.assertEqual(struct.unpack_from("<I", p, 44)[0], 11)
        self.assertEqual(Status.from_payload(p), m)

    def test_timing_and_info_offsets(self):
        t = Timing(measured_rate_chz=5000, queue_hwm=8, stack_hwm_words=(1, 2, 3, 4, 5))
        p = t.to_payload()
        self.assertEqual(struct.unpack_from("<H", p, 32)[0], 5000)
        self.assertEqual(struct.unpack_from("<5H", p, 36), (1, 2, 3, 4, 5))
        i = Info(fw_minor=1, protocol_version=1, reset_cause=4, mpu_who_am_i=0x68,
                 sysclk_hz=72_000_000, last_crash_kind=3, last_crash_info=0xDEADBEEF)
        p = i.to_payload()
        self.assertEqual(p[4], 4)
        self.assertEqual(p[5], 0x68)
        self.assertEqual(struct.unpack_from("<I", p, 8)[0], 72_000_000)
        self.assertEqual(p[12], 3)
        self.assertEqual(struct.unpack_from("<I", p, 13)[0], 0xDEADBEEF)

    def test_decode_rejects_wrong_length(self):
        self.assertIsNone(Frame(MsgType.ACK, 0, b"\x00\x00\x00").decode())
        self.assertIsNone(Frame(0x7E, 0, b"").decode())
        self.assertEqual(Frame(MsgType.ACK, 0, Ack(5, 2, 3).to_payload()).decode(), Ack(5, 2, 3))

    def test_sat16(self):
        self.assertEqual(sat16(40000), 32767)
        self.assertEqual(sat16(-40000), -32768)
        self.assertEqual(sat16(1.6), 2)


class ParserTest(unittest.TestCase):
    def test_round_trip_all_messages(self):
        p = FrameParser()
        stream = b""
        msgs = [cls() for cls in MESSAGE_CLASSES.values()]
        for i, m in enumerate(msgs):
            stream += encode_message(m, i)
        out = p.feed(stream)
        self.assertEqual([f.decode() for f in out], msgs)
        self.assertEqual([f.seq for f in out], list(range(len(msgs))))

    def test_byte_by_byte(self):
        p = FrameParser()
        frame = encode_message(SetMode(1), 7)
        out = []
        for b in frame:
            out += p.feed(bytes([b]))
        self.assertEqual(len(out), 1)
        self.assertEqual(out[0].decode(), SetMode(1))

    def test_resync_after_garbage_and_repeated_sync1(self):
        p = FrameParser()
        frame = encode_frame(MsgType.PING, 3)
        out = p.feed(b"\x00\xA5\x00\xFF\xA5" + b"\xA5" + frame[1:])  # "A5 A5 5A" still syncs
        self.assertEqual(len(out), 1)
        self.assertIsInstance(out[0], Frame)

    def test_version_error(self):
        out = FrameParser().feed(bytes([0xA5, 0x5A, 0x7F]))
        self.assertEqual(out, [ParseError.VERSION])

    def test_length_rejected_before_payload(self):
        p = FrameParser()
        out = p.feed(bytes([0xA5, 0x5A, 0x01, 0x01, 0, 0, 65]))
        self.assertEqual(out, [ParseError.LENGTH])
        self.assertTrue(p.idle)
        # and the parser recovers on the next good frame
        self.assertIsInstance(p.feed(encode_frame(5, 1))[0], Frame)

    def test_crc_error(self):
        bad = bytearray(encode_frame(MsgType.PING, 1))
        bad[-1] ^= 0x80
        self.assertEqual(FrameParser().feed(bytes(bad)), [ParseError.CRC])

    def test_interbyte_timeout(self):
        p = FrameParser(interbyte_timeout=0.020)
        f = encode_frame(MsgType.PING, 1)
        self.assertEqual(p.feed(f[:5], now=0.000), [])
        self.assertEqual(p.feed(f[5:], now=0.019), [Frame(5, 1, b"")])      # gap 19 ms: fine
        self.assertEqual(p.feed(f[:5], now=1.000), [])
        out = p.feed(f, now=1.030)                                          # gap 30 ms
        self.assertEqual(out[0], ParseError.TIMEOUT)
        self.assertIsInstance(out[1], Frame)


class SeqTrackerTest(unittest.TestCase):
    def test_rules(self):
        t = SeqTracker()
        self.assertEqual(t.check(10), (SeqTracker.FIRST, 0))
        self.assertEqual(t.check(11), (SeqTracker.IN_ORDER, 0))
        self.assertEqual(t.check(11), (SeqTracker.DUPLICATE, 0))
        self.assertEqual(t.check(15), (SeqTracker.GAP, 3))
        self.assertEqual(t.check(14), (SeqTracker.OUT_OF_ORDER, 0))

    def test_wrap(self):
        t = SeqTracker()
        t.check(0xFFFF)
        self.assertEqual(t.check(0), (SeqTracker.IN_ORDER, 0))
        t.check(0x8000 + 0)  # delta 0x8000 -> out of order
        self.assertEqual(t.last, 0)


class SensorModelTest(unittest.TestCase):
    def test_gravity_matches_firmware_attitude(self):
        for roll, pitch in ((0, 0), (10, -5), (-30, 20), (170, 45), (0, -80)):
            r, p = attitude_from_accel(*gravity_g(roll, pitch))
            self.assertAlmostEqual(r, roll, places=6)
            self.assertAlmostEqual(p, pitch, places=6)

    def test_magnitude_one_g(self):
        g = gravity_g(23, -41)
        self.assertAlmostEqual(math.sqrt(sum(x * x for x in g)), 1.0, places=9)

    def test_seed_is_repeatable(self):
        a = SensorModel(roll_deg=5, seed=42)
        b = SensorModel(roll_deg=5, seed=42)
        self.assertEqual([a.sample(i / 50) for i in range(20)], [b.sample(i / 50) for i in range(20)])

    def test_override_and_no_noise(self):
        m = SensorModel(accel_noise_mg=0, gyro_noise_dps=0, temp_noise_c=0, temp_c=30,
                        accel_override_mg={0: 5000})
        s = m.sample(0.0)
        self.assertEqual(s.accel_mg, (5000, 0, 1000))
        self.assertEqual(s.gyro_cdps, (0, 0, 0))
        self.assertEqual(s.temp_cc, 3000)


if __name__ == "__main__":
    unittest.main()
