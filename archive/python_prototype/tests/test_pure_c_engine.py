"""
Tests for FoxVC Pure C Native Engine (fox_lexer, fox_parser, fox_codegen, bin/foxvc).
Verifies complete native C toolchain execution with zero Python dependency at runtime.
"""

import os
import subprocess
import tempfile
import unittest

ROOT_DIR = os.path.abspath(os.path.join(os.path.dirname(__file__), ".."))
BIN_FOXVC = os.path.join(ROOT_DIR, "bin", "foxvc")


class TestPureCEngine(unittest.TestCase):
    @classmethod
    def setUpClass(cls):
        # Ensure bin/foxvc is compiled
        if not os.path.exists(BIN_FOXVC):
            cmd = (
                f"gcc -O2 -I{os.path.join(ROOT_DIR, 'engine')} "
                f"{os.path.join(ROOT_DIR, 'engine', 'fox_lexer.c')} "
                f"{os.path.join(ROOT_DIR, 'engine', 'fox_parser.c')} "
                f"{os.path.join(ROOT_DIR, 'engine', 'fox_codegen.c')} "
                f"{os.path.join(ROOT_DIR, 'engine', 'foxvm.c')} "
                f"{os.path.join(ROOT_DIR, 'engine', 'foxvc_cli.c')} "
                f"-o {BIN_FOXVC} -lm"
            )
            res = subprocess.run(cmd, shell=True, capture_output=True, text=True)
            if res.returncode != 0:
                raise RuntimeError(f"Failed to compile native C binary: {res.stderr}")

    def test_version_output(self):
        res = subprocess.run([BIN_FOXVC, "--version"], capture_output=True, text=True)
        self.assertEqual(res.returncode, 0)
        self.assertIn("FoxVC Native C Engine", res.stdout)
        self.assertIn("0.7.1-Titan", res.stdout)

    def test_arithmetic_and_variables(self):
        code = "lock a = 40\nlock b = 2\nsay a + b"
        res = subprocess.run([BIN_FOXVC, "-e", code], capture_output=True, text=True)
        self.assertEqual(res.returncode, 0)
        self.assertEqual(res.stdout.strip(), "42")

    def test_strings_and_say(self):
        code = 'say "FoxVC pure C is lightning fast!"'
        res = subprocess.run([BIN_FOXVC, "-e", code], capture_output=True, text=True)
        self.assertEqual(res.returncode, 0)
        self.assertEqual(res.stdout.strip(), "FoxVC pure C is lightning fast!")

    def test_recursive_fibonacci_with_tco(self):
        code = (
            "act fib(n, a, b)\n"
            "    pick n == 0\n"
            "        emit a\n"
            "    emit fib(n - 1, b, a + b)\n"
            "say fib(10, 0, 1)"
        )
        res = subprocess.run([BIN_FOXVC, "-e", code], capture_output=True, text=True)
        self.assertEqual(res.returncode, 0)
        self.assertEqual(res.stdout.strip(), "55")

    def test_deep_recursion_50_tco(self):
        # Fib(50) with TCO: constant O(1) stack space in pure C
        code = (
            "act fib(n, a, b)\n"
            "    pick n == 0\n"
            "        emit a\n"
            "    emit fib(n - 1, b, a + b)\n"
            "say fib(50, 0, 1)"
        )
        res = subprocess.run([BIN_FOXVC, "-e", code], capture_output=True, text=True)
        self.assertEqual(res.returncode, 0)
        self.assertTrue("1.25863e+10" in res.stdout or "12586269025" in res.stdout)

    def test_loop_accumulation(self):
        code = (
            "lock sum = 0\n"
            "lock i = 1\n"
            "spin i <= 100\n"
            "    sum = sum + i\n"
            "    i = i + 1\n"
            "say sum"
        )
        res = subprocess.run([BIN_FOXVC, "-e", code], capture_output=True, text=True)
        self.assertEqual(res.returncode, 0)
        self.assertEqual(res.stdout.strip(), "5050")

    def test_direct_c_transpile_and_build(self):
        with tempfile.NamedTemporaryFile("w", suffix=".fox", delete=False) as f:
            f.write("lock a = 120\nlock b = 8\nsay a * b\n")
            src_path = f.name

        out_bin = src_path + ".bin"
        try:
            # 1. Test emit-c
            res_emit = subprocess.run([BIN_FOXVC, "emit-c", src_path], capture_output=True, text=True)
            self.assertEqual(res_emit.returncode, 0)
            self.assertIn("#include <stdio.h>", res_emit.stdout)
            self.assertIn("int main(int argc, char** argv)", res_emit.stdout)

            # 2. Test build (transpile -> gcc -O3)
            res_build = subprocess.run([BIN_FOXVC, "build", src_path, "-o", out_bin], capture_output=True, text=True)
            self.assertEqual(res_build.returncode, 0)
            self.assertTrue(os.path.exists(out_bin))

            # 3. Test running the bare-metal machine binary
            res_run = subprocess.run([out_bin], capture_output=True, text=True)
            self.assertEqual(res_run.returncode, 0)
            self.assertEqual(res_run.stdout.strip(), "960")
        finally:
            if os.path.exists(src_path):
                os.remove(src_path)
            if os.path.exists(out_bin):
                os.remove(out_bin)


if __name__ == "__main__":
    unittest.main()
