import tempfile
import unittest
from pathlib import Path

from causes import classify, source_map


class Attribution(unittest.TestCase):
    def test_far_call_is_not_a_function_entry(self):
        with tempfile.TemporaryDirectory() as d:
            src = Path(d) / "aot_cold0.c"
            src.write_text(
                "L21e90174: {\n FIP(0x174, 0);\n { u32 sp = esp;\n sp -= 2; ST16(ss_base + sp, 0x179u);\n }\n CHAIN(0xe4c, 661, 0);\n}\n"
            )
            rows = source_map(src, range(0))
            self.assertEqual((rows[4], rows[6]), ("access", "blocks"))

    def test_slow_store_and_fast_path(self):
        rows = [
            (0x326, "access", "sub", "a5,a1,s4"),
            (0x32A, "access", "bltu", "a5,s5,504"),
            (0x32E, "access", "lw", "a2,20(sp)"),
            (0x330, "access", "mv", "a0,s0"),
            (0x332, "access", "auipc", "ra,0x174"),
            (0x336, "access", "jalr", "1020(ra)"),
            (0x33A, "access", "beqz", "a0,50c"),
            (0x33E, "restart", "li", "a5,50"),
            (0x342, "writeback", "mv", "s9,s1"),
            (0x344, "writeback", "j", "668"),
            (0x504, "access", "lw", "a5,20(sp)"),
            (0x506, "access", "add", "a1,a1,s2"),
            (0x508, "access", "sh", "a5,0(a1)"),
        ]
        self.assertEqual(
            list(classify(rows)),
            [
                "checks",
                "checks",
                "spills",
                "slow",
                "slow",
                "slow",
                "slow",
                "restart",
                "frame",
                "exit",
                "spills",
                "address",
                "work",
            ],
        )

    def test_address_changes_at_marker(self):
        with tempfile.TemporaryDirectory() as d:
            src = Path(d) / "aot_cold0.c"
            src.write_text(
                "L20000010: {\n COUNT(2);\n FIP(0x10, 0);\n ST8(t31,eax);\n FIP(0x11, 0);\n ST8(t31,eax);\n}\n"
            )
            rows = source_map(src, range(0x20011, 0x20012))
            self.assertEqual(
                rows[2:], ["steps", "restart", "access", "data", "data", "frame"]
            )

    def test_cold_helper_skips_exit_on_success(self):
        rows = [
            (0, "access", "jal", "80 <ip_ld8>"),
            (4, "access", "j", "90"),
            (8, "access", "mv", "s2,a0"),
        ]
        self.assertEqual(list(classify(rows)), ["slow", "exit", "work"])

    def test_taken_failure_skips_normal_continuation(self):
        rows = [
            (0, "access", "jal", "80"),
            (4, "access", "bnez", "a1,c"),
            (8, "access", "mv", "s2,a0"),
            (12, "access", "li", "a5,42"),
            (16, "access", "j", "90"),
        ]
        self.assertEqual(
            list(classify(rows)), ["slow", "slow", "work", "restart", "exit"]
        )


if __name__ == "__main__":
    unittest.main()
