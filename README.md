<div align="center">

# 🦊 FoxVC programming language by Anay upadhyay

**A lightweight, zero-dependency C scripting language and bytecode virtual machine with 25 deterministic keywords, constant $O(1)$ tail-call optimization, and instant standalone native compilation.**

[![License: MIT](https://img.shields.io/badge/License-MIT-blue.svg)](LICENSE)
[![WASM Playground](https://img.shields.io/badge/Playground-Live_in_Browser-orange.svg)](https://anayupadhyay-all.github.io/FoxVC/)
[![Language Spec](https://img.shields.io/badge/Language%20Spec-v2.0.0-purple.svg)](FOXVC_SPEC.md)
[![FoxVM Engine](https://img.shields.io/badge/FoxVM%20Engine-v0.7.1%20Titan-blue.svg)](FOXVC_CHANGELOG.md)
[![Platform](https://img.shields.io/badge/Platform-Linux%20%7C%20macOS%20%7C%20Windows%20%7C%20Android%20Termux-green.svg)](#-quick-start)
[![Tests Passing](https://img.shields.io/badge/Tests-145%2F145%20Passing-brightgreen.svg)](tests/)

<br/>

### [▶ Try FoxVC Live in Your Browser (No Install Needed)](https://anayupadhyay-all.github.io/FoxVC/)

*Runs 100% client-side via WebAssembly. Zero install, zero server round-trips.*

<br/>

</div>

---

## 🎬 At a Glance

```fox
# Recursive Fibonacci with constant O(1) stack space (TCO)
act fib(n, a, b)
    pick n == 0
        emit a
    emit fib(n - 1, b, a + b)

say "Fibonacci 50: " + fib(50, 0, 1)
```

<p align="center">
  <img src="demo.gif" alt="FoxVC programming language terminal execution and native compilation demo" width="820">
</p>

---

## ⚡ Quick Start

### 1. Build and Install (Linux, macOS, Android Termux, Windows)
```bash
git clone https://github.com/AnayUpadhyay-all/FoxVC.git
cd FoxVC
make
sudo make install
```

*Or on Windows (zero Python required, uses `gcc`/`clang`/`cl`):*
```bat
install.bat
```

*Or via one-line installer (Unix):*
```bash
curl -sSL https://raw.githubusercontent.com/AnayUpadhyay-all/FoxVC/main/install.sh | bash
```

### 2. Common Commands
```bash
foxvc run main.fox                 # Run any script directly (pure C native speed)
foxvc build main.fox -o app        # Compile to standalone ~16 KB native machine binary
foxvc emit-c main.fox              # View generated ISO C99 source code
foxvc -e 'say "Hello from FoxVC"'  # Execute one-line expression instantly
foxvc lint examples/               # Static syntax and keyword safety analyzer
foxvc test tests/                  # Run native automated test suite
foxvc --version                    # Display engine version
```

---

## 📖 The 25 Deterministic Keywords

FoxVC has **zero syntax bloat**. Exactly 25 permanent keywords define the entire language:

| Category | Keywords | Purpose |
| :--- | :--- | :--- |
| **Subroutines** | `act`, `emit` | Function definition (`act`) and value return / export (`emit`) |
| **Data Structures** | `pack`, `mold` | Key-value dictionary (`pack`) and structured schema (`mold`) |
| **Conditionals** | `pick`, `alt`, `otherwise` | Deterministic control-flow branching (`if`, `elif`, `else`) |
| **Loops** | `spin`, `cycle`, `pulse` | While loop (`spin`), counted cycle (`cycle`), game tick (`pulse`) |
| **Loop Control** | `halt`, `skip` | Break loop execution (`halt`) and continue next cycle (`skip`) |
| **I/O** | `say`, `ask` | Print to stdout (`say`) and prompt interactive input (`ask`) |
| **Safety & Traps** | `guard`, `trap` | Condition assertion (`guard`) and exception isolation (`trap`) |
| **Modules** | `fuse` | Isolated namespace module imports (`fuse "./math"`) |
| **State** | `lock`, `shift`, `blank` | Immutable constant (`lock`), mutable variable (`shift`), nil (`blank`) |
| **Logic & Booleans** | `aye`, `nay`, `also`, `either`, `deny` | `true`, `false`, `and`, `or`, and unary `not` |

---

## ✨ Key Features

* **📦 14 KB Standalone Binaries:** `foxvc build` embeds the tiny C VM (`foxvm.c`) and bytecode into a single-file native executable with zero host dependencies.
* **♾️ Constant $O(1)$ TCO:** Tail-recursive functions reuse stack frames in-place—infinite recursion depth without call stack overflow (tested to 1,000,000+ frames).
* **⚡ 8MB Tiered Chained Arena:** Single-cycle bump allocator backed by pre-warmed standby memory with 0 syscall latency and a strict 64MB runaway loop protection trap.
* **📱 Android & Mobile First:** Native ARM64 Termux execution and touch-friendly PWA Mobile Studio (`foxvc mobile`).
* **🌐 WebAssembly Engine:** Instant in-browser execution with zero installation via `wasm_bridge.c`.
* **🧩 12 Built-in Shelves:** Modular standard library covering `math`, `graphics` (Raylib), `file`, `crypto`, `net` (HTTP), `db` (SQLite), `system`, `text` (Unicode), and `ai` (LLMs).
* **🤖 AI-First Integration:** Includes [`llms.txt`](llms.txt) and [`llms-full.txt`](llms-full.txt) so ChatGPT, Claude, and Cursor understand FoxVC immediately.

---

## 🛠 Architecture Pipeline (100% Pure C)

```text
main.fox ──► Pure C Lexer ──► Recursive Descent Parser ──► FoxVM Bytecode
                (fox_lexer.c)           (fox_parser.c)                │
                                                                      │
       ┌───────────────────────────┬──────────────────────────────────┴┐
       ▼                           ▼                                   ▼
Native C VM                 Direct C Transpiler                 WebAssembly (WASM)
(foxvm.c • sub-5ms)         (fox_codegen.c ──► gcc -O3)        (wasm_bridge.c)
```

---

## 📚 Deep Dives & Documentation

* 📐 **[Language Specification](FOXVC_SPEC.md)** — Complete formal grammar and semantics.
* 📦 **[Standard Library Shelves](docs/HOW_TO_CREATE_A_SHELF.md)** — Guide to all 12 shelves and writing custom modules.
* 📝 **[Changelog](FOXVC_CHANGELOG.md)** — Version history and release notes.
* 🤝 **[Contributing Guide](CONTRIBUTING.md)** — How to set up and contribute.

---

## 👤 Developer & Founder

<div align="center">

### **Created by Anay Upadhyay**
*16-year-old student, systems enthusiast, and compiler builder*

[![GitHub: AnayUpadhyay-all](https://img.shields.io/badge/GitHub-AnayUpadhyay--all-181717?style=flat&logo=github)](https://github.com/AnayUpadhyay-all)
[![Project: FoxVC](https://img.shields.io/badge/Language-FoxVC%20v2.0-FF7A00?style=flat)](https://github.com/AnayUpadhyay-all/FoxVC)

</div>

> *"I built the **FoxVC programming language** because modern languages have grown weighed down by hundreds of megabytes of runtimes and endless syntax rules. I wanted something pure: exactly 25 keywords, an 8MB C runtime arena, sub-millisecond execution, and standalone binaries that compile down to 14 KB."*

---

## 📄 License

The FoxVC programming language is open-source software licensed under the **[MIT License](LICENSE)**.
