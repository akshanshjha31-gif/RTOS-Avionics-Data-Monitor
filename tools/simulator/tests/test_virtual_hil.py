"""End-to-end tests: Link + HIL scenarios against the virtual MCU.

These check that the tool works (commands, ACK matching, timing measurements,
report verdicts). They say nothing about the firmware. They run in real time,
about 1 minute in total.
"""
import time
import unittest

from avsim.hil import Ctx, Result, SCENARIOS, VirtualOperator
from avsim.link import Link
from avsim.protocol import AckResult, Injection, MsgType, Source
from avsim.virtual_mcu import VirtualMcu


def make(seed=1, **kw):
    vm = VirtualMcu(seed=seed, **kw)
    link = Link(vm.transport()).start()
    return vm, link


class LinkTest(unittest.TestCase):
    def setUp(self):
        self.vm, self.link = make()

    def tearDown(self):
        self.link.close()

    def test_commands(self):
        self.assertEqual(self.link.ping().result, AckResult.OK)
        self.assertEqual(self.link.set_mode(Source.SIMULATED).result, AckResult.OK)
        self.assertEqual(self.link.command(0x7E).result, AckResult.UNKNOWN_TYPE)
        self.assertEqual(self.link.command(MsgType.PING, b"\x00").result, AckResult.BAD_LENGTH)
        self.assertEqual(self.link.command(MsgType.SET_MODE, b"\x07").result, AckResult.BAD_PARAM)
        self.assertEqual(self.link.fault_inject(9, True).result, AckResult.BAD_PARAM)
        self.assertEqual(self.link.clear_history().result, AckResult.OK)

    def test_periodic_reports(self):
        st = self.link.wait_status(timeout=2.5)
        self.assertIsNotNone(st)
        self.assertIn(MsgType.TIMING, self.link.latest)
        self.assertIn(MsgType.INFO, self.link.latest)      # boot INFO
        self.assertEqual(self.link.mcu_frames_missing, 0)

    def test_duplicate_seq_rejected(self):
        self.link.ping()
        st0 = self.link.wait_status(timeout=2.5)
        # replay the last sequence number: dropped silently, no ACK
        from avsim.protocol import encode_frame
        seq = self.link.next_seq()
        self.link.send_raw(encode_frame(MsgType.CLEAR_HISTORY, seq))
        self.link.send_raw(encode_frame(MsgType.CLEAR_HISTORY, seq))
        st1 = self.link.wait_status(timeout=2.5, since=self.link.mark())
        self.assertEqual(st1.uart_seq_errors - st0.uart_seq_errors, 1)


class NoFaultInjectionTest(unittest.TestCase):
    def test_ack_disabled(self):
        vm, link = make(fault_injection=False)
        try:
            self.assertEqual(link.fault_inject(Injection.I2C_FAIL, True, 100).result, AckResult.DISABLED)
            ctx = Ctx(link, VirtualOperator(vm), log=lambda s: None, seed=1)
            res = Result("HIL-05", "x")
            SCENARIOS["HIL-05"][1](ctx, res)
            self.assertEqual(res.verdict, "SKIPPED")
        finally:
            link.close()


class ScenarioTest(unittest.TestCase):
    """Every scenario must pass against the virtual MCU (HIL-08 needs a visual check)."""

    def run_scenario(self, sid, **ctx_kw):
        vm, link = make()
        try:
            time.sleep(0.8)        # past the start-up grace period
            ctx = Ctx(link, VirtualOperator(vm), log=lambda s: None, seed=1, **ctx_kw)
            res = Result(sid, SCENARIOS[sid][0])
            SCENARIOS[sid][1](ctx, res)
            return res
        finally:
            link.close()

    def assertVerdict(self, res, expected="PASS"):
        detail = "\n".join(f"{c.passed}: {c.name}: {c.detail}" for c in res.checks)
        self.assertEqual(res.verdict, expected, f"{res.id}\n{detail}\n{res.notes}")

    def test_hil01(self):
        self.assertVerdict(self.run_scenario("HIL-01", nominal_s=3.5))

    def test_hil02(self):
        self.assertVerdict(self.run_scenario("HIL-02"))

    def test_hil03(self):
        self.assertVerdict(self.run_scenario("HIL-03"))

    def test_hil04(self):
        self.assertVerdict(self.run_scenario("HIL-04"))

    def test_hil05(self):
        self.assertVerdict(self.run_scenario("HIL-05"))

    def test_hil06(self):
        self.assertVerdict(self.run_scenario("HIL-06"))

    def test_hil07(self):
        self.assertVerdict(self.run_scenario("HIL-07"))

    def test_hil08(self):
        res = self.run_scenario("HIL-08")
        self.assertVerdict(res, "INCOMPLETE")      # LED check needs a person
        self.assertEqual([c for c in res.checks if c.passed is False], [])

    def test_hil09(self):
        self.assertVerdict(self.run_scenario("HIL-09"))

    def test_hil10(self):
        self.assertVerdict(self.run_scenario("HIL-10"))

    def test_hil11_short(self):
        self.assertVerdict(self.run_scenario("HIL-11", long_run_s=4))


if __name__ == "__main__":
    unittest.main()
