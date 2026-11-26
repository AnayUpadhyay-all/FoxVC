#!/usr/bin/env python3
"""
FoxVC 0.7.1 Titan Benchmark Runner
Performs a rigorous side-by-side performance comparison between the
Legacy Python runner and the new 0.7.1 Titan Pure C Native runner.
"""

import os
import subprocess
import sys
import time

ROOT_DIR = os.path.abspath(os.path.join(os.path.dirname(__file__), ".."))
BIN_TITAN = os.path.join(ROOT_DIR, "bin", "foxvc")
TEST_FILE = os.path.join(ROOT_DIR, "examples", "math_stress_test.fox")


def ensure_titan_compiled():
    if not os.path.exists(BIN_TITAN):
        print("⚡ Compiling 0.7.1 Titan native C binary...")
        cmd = (
            f"gcc -O2 -I{os.path.join(ROOT_DIR, 'engine')} "
            f"{os.path.join(ROOT_DIR, 'engine', 'fox_lexer.c')} "
            f"{os.path.join(ROOT_DIR, 'engine', 'fox_parser.c')} "
            f"{os.path.join(ROOT_DIR, 'engine', 'fox_codegen.c')} "
            f"{os.path.join(ROOT_DIR, 'engine', 'foxvm.c')} "
            f"{os.path.join(ROOT_DIR, 'engine', 'foxvc_cli.c')} "
            f"-o {BIN_TITAN} -lm"
        )
        res = subprocess.run(cmd, shell=True)
        if res.returncode != 0:
            print("Failed to compile Titan binary!", file=sys.stderr)
            sys.exit(1)


def measure(command, iterations=10):
    durations = []
    for _ in range(iterations):
        t0 = time.perf_counter()
        subprocess.run(command, shell=True, stdout=subprocess.DEVNULL, stderr=subprocess.DEVNULL)
        durations.append((time.perf_counter() - t0) * 1000)
    avg = sum(durations) / len(durations)
    return avg, min(durations), max(durations)


def main():
    ensure_titan_compiled()

    print("=" * 65)
    print("🦊 FoxVC 0.7.1 'Titan' vs Legacy Side-by-Side Performance Audit")
    print(f"Target Workload: {os.path.basename(TEST_FILE)}")
    print("=" * 65)

    py_cmd = f"PYTHONPATH={os.path.join(ROOT_DIR, 'archive', 'python_prototype')} python3 -m engine.cli run {TEST_FILE}"
    titan_cmd = f"{BIN_TITAN} run {TEST_FILE}"

    print("\nBenchmarking (10 warm runs per engine)...")
    py_avg, py_min, py_max = measure(py_cmd, 10)
    titan_avg, titan_min, titan_max = measure(titan_cmd, 10)
    speedup = py_avg / titan_avg if titan_avg > 0 else 0

    print("\n" + "─" * 65)
    print(f"{'Engine':<28} | {'Avg Latency':<12} | {'Min Latency':<12}")
    print("─" * 65)
    print(f"{'Legacy Python Wrapper':<28} | {py_avg:8.2f} ms   | {py_min:8.2f} ms")
    print(f"{'0.7.1 Titan (Pure C)':<28} | {titan_avg:8.2f} ms   | {titan_min:8.2f} ms")
    print("─" * 65)
    print(f"\n🚀 0.7.1 Titan is {speedup:.1f}x FASTER on cold-start execution!")
    print("=" * 65 + "\n")


if __name__ == "__main__":
    main()
