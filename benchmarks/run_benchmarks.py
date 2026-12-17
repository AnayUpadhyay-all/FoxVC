#!/usr/bin/env python3
"""
FoxVC Transparent & Reproducible Benchmark Runner
Measures:
  1. Compile Time (ms)
  2. Peak Memory Footprint (Max RSS in KB via os.wait4)
  3. Tight Loop Throughput (10,000,000 iterations)
  4. HTTP/1.1 Loopback Throughput (req/s & p50/p95 latency)
Compares: FoxVC VM, FoxVC AOT (`foxvc build`), C (gcc -O3), Rust, Go, and LuaJIT.
Uninstalled toolchains are reported honestly as N/A.
"""

import os
import platform
import shutil
import socket
import statistics
import subprocess
import sys
import tempfile
import threading
import time

ROOT = os.path.abspath(os.path.join(os.path.dirname(__file__), ".."))
SUITE = os.path.join(ROOT, "benchmarks", "suite")
FOXVC = os.path.join(ROOT, "bin", "foxvc")
WORK = "/tmp/fox_bench"
RESULTS_MD = os.path.join(ROOT, "benchmarks", "RESULTS.md")


def cmd_version(cmd):
    try:
        out = subprocess.check_output(cmd, stderr=subprocess.STDOUT, text=True, timeout=5)
        return out.strip().splitlines()[0]
    except Exception:
        return "unknown"


def run_timed(argv, runs=3):
    """Run argv `runs` times; return (median_ms, median_rss_kb, last_stdout)."""
    times = []
    rss_list = []
    last_out = ""
    for _ in range(runs):
        t0 = time.perf_counter()
        proc = subprocess.Popen(argv, stdout=subprocess.PIPE, stderr=subprocess.PIPE, text=True)
        _, status, rusage = os.wait4(proc.pid, 0)
        dt = (time.perf_counter() - t0) * 1000.0
        out = proc.stdout.read() if proc.stdout else ""
        err = proc.stderr.read() if proc.stderr else ""
        if proc.stdout:
            proc.stdout.close()
        if proc.stderr:
            proc.stderr.close()
        if os.WIFEXITED(status) and os.WEXITSTATUS(status) != 0:
            raise RuntimeError(f"Command failed ({argv}): {err}")
        times.append(dt)
        rss_list.append(rusage.ru_maxrss)
        last_out = out.strip()
    return statistics.median(times), statistics.median(rss_list), last_out


def http_load(port, total_reqs=2000, workers=8):
    """Lightweight HTTP/1.1 loopback load generator returning (req_per_sec, p50_ms, p95_ms)."""
    req = b"GET /ping HTTP/1.1\r\nHost: 127.0.0.1\r\nConnection: close\r\n\r\n"
    per_worker = total_reqs // workers
    latencies = []
    lock = threading.Lock()
    errors = 0

    def worker(n):
        nonlocal errors
        local_lats = []
        for _ in range(n):
            t0 = time.perf_counter()
            try:
                with socket.create_connection(("127.0.0.1", port), timeout=3.0) as s:
                    s.sendall(req)
                    while s.recv(512):
                        pass
                local_lats.append((time.perf_counter() - t0) * 1000.0)
            except OSError:
                with lock:
                    errors += 1
        with lock:
            latencies.extend(local_lats)

    # Wait until server is listening
    deadline = time.time() + 5.0
    while time.time() < deadline:
        try:
            with socket.create_connection(("127.0.0.1", port), timeout=0.2) as s:
                s.sendall(req)
                while s.recv(512):
                    pass
            break
        except OSError:
            time.sleep(0.05)

    t_start = time.perf_counter()
    threads = [threading.Thread(target=worker, args=(per_worker - (1 if i == 0 else 0),)) for i in range(workers)]
    for t in threads:
        t.start()
    for t in threads:
        t.join()
    elapsed = time.perf_counter() - t_start

    ok = len(latencies) + 1  # +1 warmup
    latencies.sort()
    p50 = latencies[len(latencies) // 2] if latencies else 0.0
    p95 = latencies[int(len(latencies) * 0.95)] if latencies else 0.0
    return ok / elapsed if elapsed > 0 else 0.0, p50, p95, errors


def main():
    os.makedirs(WORK, exist_ok=True)
    if not os.path.exists(FOXVC):
        subprocess.check_call(["make", "-C", ROOT, "release"])

    has_gcc = shutil.which("gcc") is not None
    has_rust = shutil.which("rustc") is not None
    has_go = shutil.which("go") is not None
    has_luajit = shutil.which("luajit") is not None

    versions = {
        "FoxVC": cmd_version([FOXVC, "--version"]),
        "C (gcc)": cmd_version(["gcc", "--version"]) if has_gcc else "Not installed",
        "Rust (rustc)": cmd_version(["rustc", "--version"]) if has_rust else "Not installed",
        "Go (go)": cmd_version(["go", "version"]) if has_go else "Not installed",
        "LuaJIT": cmd_version(["luajit", "-v"]) if has_luajit else "Not installed",
    }

    print("=" * 72)
    print("FoxVC Reproducible Benchmark Suite")
    for k, v in versions.items():
        print(f"  {k:<14}: {v}")
    print("=" * 72)

    # 1. Compile Time + 2. Tight Loop (10M) + 3. Peak RSS
    loop_rows = []

    # FoxVC VM (compile = emit-c check or parse; run = foxvc run)
    fox_aot_bin = os.path.join(WORK, "loop_fox_aot")
    c_ms, _, _ = run_timed([FOXVC, "build", os.path.join(SUITE, "loop.fox"), "-o", fox_aot_bin], runs=3)
    r_ms, r_rss, out = run_timed([fox_aot_bin], runs=3)
    loop_rows.append(("FoxVC AOT (`foxvc build`)", f"{c_ms:.1f} ms", f"{r_ms:.1f} ms", f"{int(r_rss)} KB", out))

    vm_ms, vm_rss, vm_out = run_timed([FOXVC, "run", os.path.join(SUITE, "loop.fox")], runs=3)
    loop_rows.append(("FoxVC VM (`foxvc run`)", "0.0 ms (JIT/VM)", f"{vm_ms:.1f} ms", f"{int(vm_rss)} KB", vm_out))

    if has_gcc:
        c_bin = os.path.join(WORK, "loop_c")
        c_ms, _, _ = run_timed(["gcc", "-O3", os.path.join(SUITE, "loop.c"), "-o", c_bin], runs=3)
        r_ms, r_rss, out = run_timed([c_bin], runs=3)
        loop_rows.append(("C (`gcc -O3`)", f"{c_ms:.1f} ms", f"{r_ms:.1f} ms", f"{int(r_rss)} KB", out))
    else:
        loop_rows.append(("C (`gcc -O3`)", "N/A", "N/A", "N/A", "-"))

    if has_rust:
        rs_bin = os.path.join(WORK, "loop_rs")
        c_ms, _, _ = run_timed(["rustc", "-O", os.path.join(SUITE, "loop.rs"), "-o", rs_bin], runs=3)
        r_ms, r_rss, out = run_timed([rs_bin], runs=3)
        loop_rows.append(("Rust (`rustc -O`)", f"{c_ms:.1f} ms", f"{r_ms:.1f} ms", f"{int(r_rss)} KB", out))
    else:
        loop_rows.append(("Rust (`rustc -O`)", "N/A (not installed)", "N/A", "N/A", "-"))

    if has_go:
        go_bin = os.path.join(WORK, "loop_go")
        c_ms, _, _ = run_timed(["go", "build", "-o", go_bin, os.path.join(SUITE, "loop.go")], runs=3)
        r_ms, r_rss, out = run_timed([go_bin], runs=3)
        loop_rows.append(("Go (`go build`)", f"{c_ms:.1f} ms", f"{r_ms:.1f} ms", f"{int(r_rss)} KB", out))
    else:
        loop_rows.append(("Go (`go build`)", "N/A (not installed)", "N/A", "N/A", "-"))

    if has_luajit:
        r_ms, r_rss, out = run_timed(["luajit", os.path.join(SUITE, "loop.lua")], runs=3)
        loop_rows.append(("LuaJIT (`luajit`)", "0.0 ms (JIT)", f"{r_ms:.1f} ms", f"{int(r_rss)} KB", out))
    else:
        loop_rows.append(("LuaJIT (`luajit`)", "N/A (not installed)", "N/A", "N/A", "-"))

    # 4. HTTP/1.1 Loopback Throughput (2000 reqs, 8 threads)
    http_rows = []
    total_http = 2000

    if has_gcc:
        http_c_bin = os.path.join(WORK, "http_c")
        http_so = os.path.join(WORK, "libfoxhttp.so")
        subprocess.check_call(["gcc", "-O3", os.path.join(SUITE, "http_c.c"), "-o", http_c_bin])
        subprocess.check_call(["gcc", "-O3", "-DBUILD_SHARED", "-shared", "-fPIC", os.path.join(SUITE, "http_c.c"), "-o", http_so])

        # C native HTTP server
        p_c = subprocess.Popen([http_c_bin, "18901", str(total_http)])
        rps, p50, p95, errs = http_load(18901, total_http)
        p_c.wait(timeout=10)
        http_rows.append(("C (`gcc -O3` POSIX socket)", f"{rps:,.0f} req/s", f"{p50:.2f} ms", f"{p95:.2f} ms", str(errs)))

        # FoxVC C FFI driving libfoxhttp.so
        p_fox = subprocess.Popen([FOXVC, "run", os.path.join(SUITE, "http_fox_ffi.fox")])
        rps, p50, p95, errs = http_load(18902, total_http)
        p_fox.wait(timeout=10)
        http_rows.append(("FoxVC + C FFI (`libfoxhttp.so`)", f"{rps:,.0f} req/s", f"{p50:.2f} ms", f"{p95:.2f} ms", str(errs)))

    if has_rust:
        rs_http = os.path.join(WORK, "http_rs")
        subprocess.check_call(["rustc", "-O", os.path.join(SUITE, "http_rust.rs"), "-o", rs_http])
        p_rs = subprocess.Popen([rs_http, "18903", str(total_http)])
        rps, p50, p95, errs = http_load(18903, total_http)
        p_rs.wait(timeout=10)
        http_rows.append(("Rust (`std::net`)", f"{rps:,.0f} req/s", f"{p50:.2f} ms", f"{p95:.2f} ms", str(errs)))
    else:
        http_rows.append(("Rust (`std::net`)", "N/A (not installed)", "N/A", "N/A", "-"))

    if has_go:
        go_http = os.path.join(WORK, "http_go")
        subprocess.check_call(["go", "build", "-o", go_http, os.path.join(SUITE, "http_go.go")])
        p_go = subprocess.Popen([go_http, "18904"])
        rps, p50, p95, errs = http_load(18904, total_http)
        p_go.terminate()
        p_go.wait(timeout=5)
        http_rows.append(("Go (`net/http`)", f"{rps:,.0f} req/s", f"{p50:.2f} ms", f"{p95:.2f} ms", str(errs)))
    else:
        http_rows.append(("Go (`net/http`)", "N/A (not installed)", "N/A", "N/A", "-"))

    if has_luajit:
        p_lj = subprocess.Popen(["luajit", os.path.join(SUITE, "http_luajit.lua"), "18905", str(total_http)])
        rps, p50, p95, errs = http_load(18905, total_http)
        p_lj.wait(timeout=10)
        http_rows.append(("LuaJIT + FFI (`libfoxhttp.so`)", f"{rps:,.0f} req/s", f"{p50:.2f} ms", f"{p95:.2f} ms", str(errs)))
    else:
        http_rows.append(("LuaJIT + FFI (`libfoxhttp.so`)", "N/A (not installed)", "N/A", "N/A", "-"))

    # Write transparent Markdown report
    lines = [
        "# FoxVC Reproducible Benchmark Results",
        "",
        "Generated by `python3 benchmarks/run_benchmarks.py`.",
        "",
        "## Host & Toolchain Environment",
        f"- **OS / Kernel:** `{platform.system()} {platform.release()} ({platform.machine()})`",
        f"- **CPU Cores:** `{os.cpu_count()}`",
        "",
        "| Target | Version / Status |",
        "| :--- | :--- |",
    ]
    for k, v in versions.items():
        lines.append(f"| {k} | `{v}` |")

    lines += [
        "",
        "## 1. Compile Time, Tight Loop (10,000,000 iterations) & Peak Memory (RSS)",
        "Workload: `sum += (i * 3) + 1` for `i = 0..9,999,999` (3-run median).",
        "",
        "| Runtime / Compiler | Compile Time | Loop Runtime | Peak RSS | Output |",
        "| :--- | ---: | ---: | ---: | ---: |",
    ]
    for row in loop_rows:
        lines.append(f"| {row[0]} | {row[1]} | {row[2]} | {row[3]} | `{row[4]}` |")

    lines += [
        "",
        "## 2. HTTP/1.1 Loopback Throughput (2,000 `GET /ping` requests, 8 client threads)",
        "Note: FoxVC drives the exact same `libfoxhttp.so` C shared library via its zero-dependency C FFI (`cOpen`/`cBind`/`cCall`).",
        "",
        "| Server | Throughput | p50 Latency | p95 Latency | Errors |",
        "| :--- | ---: | ---: | ---: | ---: |",
    ]
    for row in http_rows:
        lines.append(f"| {row[0]} | {row[1]} | {row[2]} | {row[3]} | {row[4]} |")

    lines += [
        "",
        "## Reproduce",
        "```bash",
        "make release",
        "python3 benchmarks/run_benchmarks.py",
        "```",
    ]

    with open(RESULTS_MD, "w", encoding="utf-8") as f:
        f.write("\n".join(lines) + "\n")

    print("\n".join(lines))
    print(f"\n✓ Saved report to {RESULTS_MD}")


if __name__ == "__main__":
    main()
