# FoxVC Complete Deep Knowledge Base

> Authoritative, code-verified deep technical documentation of the **FoxVC Programming Language (`v2.0.0`)** and the **Pure C Native Toolchain (`0.7.1-Titan`)**. Every fact, limit, struct, opcode, CLI flag, file path, and archive comparison below is verified directly against the repository source code and `graphify-out/` architecture index.

---

## 1. Identity, Architecture & Philosophy

### 1.1 Overview and Design Goals
FoxVC (created by Anay Upadhyay) is a deterministic, zero-external-dependency scripting language, bytecode virtual machine, direct ISO C99 transpiler, and WebAssembly runtime designed to eliminate multi-hundred-megabyte runtimes and syntax bloat.

- **Language Specification Version:** `2.0.0` (defined in `FOXVC_SPEC.md`, `GRAMMAR.md`, and `archive/python_prototype/engine/version.py`).
- **Native Engine Version:** `0.7.1-Titan` (`FOXVC_VERSION_STRING` in `engine/fox_core.h`).
- **Source File Extensions:** `.fox` (primary official extension) and `.fvc` (accepted by `has_fox_extension` in `engine/foxvc_cli.c`, e.g., `tests/tco_and_core_stress.fvc`; VS Code manifest also lists `.foxc`).
- **Hard Keyword Budget:** Exactly **25 reserved keywords** across the entire language (`FOX_OPCODE_LIST` and `FoxTokenType` in `engine/fox_core.h` + `engine/fox_lexer.c`).
- **Repository Separation:** Active toolchain code lives under `engine/` (6 Pure-C files) and `docs/wasm_bridge.c` (WebAssembly single-source build). Legacy Python tooling, desktop/web studios, and the 12 rich Python standard-library shelves were archived under `archive/python_prototype/`.

Topics: overview philosophy version 0.7.1 Titan spec 2.0.0 creator Anay Upadhyay extension .fox .fvc

### 1.2 End-to-End Compilation and Execution Pipelines
FoxVC provides three Pure-C execution targets sharing one canonical specification (`engine/fox_core.h`) and one frontend (`engine/fox_lexer.c` + `engine/fox_parser.c`):

```text
  source (.fox / .fvc / -e)
           │
           ▼
   engine/fox_lexer.c      (Zero-allocation scanner -> FoxToken stream)
           │
     ┌─────┴────────────────────────────────────────┐
     ▼                                              ▼
engine/fox_parser.c                        engine/fox_codegen.c
(Single-pass recursive descent             (Direct ISO C99 transpiler:
 -> 45-opcode FoxVM bytecode)               static double fn() + main())
     │                                              │
     ├───────────────────────┐                      ▼
     ▼                       ▼               gcc / clang / cl (-O3)
engine/foxvm.c      docs/wasm_bridge.c     Standalone native binary
(4-tier 8MB-64MB    (Emscripten WASM        (foxvc build / emit-c)
 arena + TCO +       2M step guard +
 optional Raylib)    JS canvas bridge)
```

Key architectural properties:
- **Single Source of Truth:** `engine/fox_core.h` defines `FOX_OPCODE_LIST(X)`, `FoxTokenType`, `FoxCompilerContext`, and all fixed memory dimensions. `engine/fox_parser.c`, `engine/foxvm.c`, and `docs/wasm_bridge.c` consume the exact same header so Native C and WebAssembly never suffer opcode drift.
- **Measured Local Binaries:** On Linux (`bin/foxvc` compiled with `gcc -O3 -Wall -Wextra -Werror`), the entire CLI + Lexer + Parser + Codegen + VM executable is ~84 KB and `engine/foxvm.so` is ~26 KB. Standalone `foxvc build` user programs link only standard C + `libm`.

Topics: architecture pipeline flow lexer parser codegen foxvm wasm_bridge single source of truth

### 1.3 Graphify Knowledge Graph Index (`graphify-out/`)
FoxVC maintains a local code knowledge graph under `graphify-out/` (listed in `.gitignore` line 38 so generated caches stay untracked while available offline).

- **Graph Coverage (baseline build at commit `332d7719`):** `graphify-out/graph.json` indexed 100 parseable files (~94,267 words) into **1,617 nodes**, **3,557 edges** (91% `EXTRACTED`, 9% `INFERRED`), and **95 communities** at zero LLM API token cost.
- **Unclassified Files Note:** 50 non-C/Python/JS/MD files seen in the workspace (top: 33 `.fox` examples, 5 extensionless scripts, 2 `.flogic` files) have no AST extractor in graphify.
- **Community Wiki:** `graphify-out/wiki/index.md` organizes communities such as `Pure C Core, Codegen, CLI & WASM` (88 nodes), `Pure C FoxVM Runtime` (11 nodes), plus archived Python shelves and UI clusters.
- **Usage & Refresh:** Query with `graphify query "<topic>"`, `graphify explain "<symbol>"`, or `graphify path "<A>" "<B>"`; refresh incrementally after C/Python/JS edits with `graphify update .`.

Topics: graphify knowledge graph wiki GRAPH_REPORT communities nodes edges

---

## 2. Complete Lexical & Syntactic Language Reference

### 2.1 The 25 Official Reserved Keywords
FoxVC enforces a permanent 25-keyword vocabulary defined in `FOXVC_SPEC.md`, `GRAMMAR.md`, and `engine/fox_lexer.c` (`L138-163`):

| Keyword | Token Enum | Role / Semantics | Example |
| :--- | :--- | :--- | :--- |
| `lock` | `TOK_KW_LOCK` | Declare constant-intent variable (`=`) | `lock pi_val = 3.14159` |
| `shift` | `TOK_KW_SHIFT` | Declare mutable variable (`=`) | `shift count = 0` |
| `act` | `TOK_KW_ACT` | Declare function / subroutine | `act add(a b)` |
| `emit` | `TOK_KW_EMIT` | Return from `act` or exit top-level program with value | `emit a + b` |
| `say` | `TOK_KW_SAY` | Print values/strings joined by `+` with newline | `say "Total: " + n` |
| `ask` | `TOK_KW_ASK` | Prompt stdout and read user input number (in C VM) | `age = ask "Age: "` |
| `pick` | `TOK_KW_PICK` | Conditional `if` branch | `pick x > 10` |
| `alt` | `TOK_KW_ALT` | Chained `else if` (`elif`) branch | `alt x > 5` |
| `otherwise` | `TOK_KW_OTHERWISE` | Fallback `else` branch OR `trap` recovery block | `otherwise` |
| `pulse` | `TOK_KW_PULSE` | Fixed-step frame loop (`dt = 0.016` in C compiler) | `pulse dt` |
| `cycle` | `TOK_KW_CYCLE` | Counted loop `0 .. limit-1` (`in` optional) | `cycle i in 10` |
| `spin` | `TOK_KW_SPIN` | Condition-controlled `while` loop | `spin running` |
| `halt` | `TOK_KW_HALT` | Break inner loop, or halt VM if at top level | `halt` |
| `skip` | `TOK_KW_SKIP` | Continue to next iteration of active loop | `skip` |
| `guard` | `TOK_KW_GUARD` | Assertion; jumps to `trap` handler or panics | `guard denom != 0` |
| `trap` | `TOK_KW_TRAP` | Exception isolation block paired with `otherwise` | `trap ... otherwise ...` |
| `fuse` | `TOK_KW_FUSE` | Import `.fox` module (spec hybrid module; skipped in standalone C) | `fuse "./math"` |
| `pack` | `TOK_KW_PACK` | Build keyed object (`pack { k: v }`), list (`pack [1 2]`), or capacity list | `pack { hp: 100 }` |
| `mold` | `TOK_KW_MOLD` | Blueprint/struct schema declaration (`{ field: val }`) | `mold Vec { x: 0 }` |
| `blank` | `TOK_KW_BLANK` | Null / nil literal (evaluates to `0.0` in C VM & C codegen) | `x = blank` |
| `aye` | `TOK_KW_AYE` | Boolean TRUE literal (`1.0`) | `active = aye` |
| `nay` | `TOK_KW_NAY` | Boolean FALSE literal (`0.0`) | `done = nay` |
| `also` | `TOK_KW_ALSO` | Logical AND (`and` alias warned by `foxvc lint`) | `pick a > 0 also b > 0` |
| `either` | `TOK_KW_EITHER` | Logical OR (`or` alias warned by `foxvc lint`) | `pick a == 1 either b == 1` |
| `deny` | `TOK_KW_DENY` | Unary logical NOT (also lexed from `!` when not `!=`) | `pick deny failed` |

Important syntax rules enforced by spec & linter:
- `recover` is NOT a FoxVC keyword (`CONTRIBUTING.md:60`); `trap` recovery always uses `otherwise`.
- `and` and `or` are flagged as warnings by `foxvc lint` unless preceded by `.` (`lex.prev.type != TOK_DOT`); use `also` and `either`.
- Legacy keywords `if`, `else`, `elif`, `while`, `for`, `def`, `func`, `return`, `class`, `true`, `false`, `null`, `try`, `catch`, `import` are NOT keywords.

Topics: 25 keywords lexicon lock shift act emit say ask pick alt otherwise pulse cycle spin halt skip guard trap fuse pack mold blank aye nay also either deny

### 2.2 Lexical Rules, Comments, Literals & Operators (`engine/fox_lexer.c`)
`engine/fox_lexer.c` implements a zero-allocation scanner operating directly on the source `const char*` buffer (`FoxLexer` tracks `src`, `pos`, `line`, `col`, `cur`, `prev`).

- **Whitespace & Indentation:** Spaces, tabs (`\t`), and carriage returns (`\r`) are skipped between tokens, while **column offsets (`lex->cur.col`)** drive indented block nesting in `parse_indented_block` (`fox_parser.c`) and `transpile_block` (`fox_codegen.c`). Newlines emit `TOK_NEWLINE` to terminate statements.
- **Comments:** Both Python-style `# ...` and C/JS-style `// ...` single-line comments are skipped to end of line (`fox_lexer.c:30`).
- **Numbers (`TOK_NUMBER`):** Scanned with standard C `strtod`, supporting integers, floating-point decimals (including leading `.` before a digit), and scientific notation (`1e-5`). Negative signs are parsed by `parse_unary` rather than embedded in `TOK_NUMBER` in C. Internally all FoxVC numbers in the C VM are IEEE 754 `double` (64-bit).
- **Strings (`TOK_STRING`):** Supports both double quotes (`"..."`) and single quotes (`'...'`), capped at `FOX_MAX_STR_LEN - 1` (`511` chars). Escape sequences handled: `\n`, `\t`, `\r`, `\\`, `\"`, `\'`.
- **Identifiers (`TOK_IDENT`):** `[a-zA-Z_][a-zA-Z0-9_]*`, max length `FOX_MAX_IDENT_LEN - 1` (`63` chars).
- **Operators & Delimiters:**
  - Assignment: `=` (`TOK_EQUAL`), `+=` (`TOK_PLUS_EQ`), `-=` (`TOK_MINUS_EQ`), `*=` (`TOK_STAR_EQ`), `/=` (`TOK_SLASH_EQ`)
  - Arithmetic: `+`, `-`, `*`, `/`, `%`
  - Comparisons: `==`, `!=`, `<`, `<=`, `>`, `>=`
  - Unary bang `!` maps directly to `TOK_KW_DENY` (`fox_lexer.c:187`).
  - `->` scans as `TOK_ARROW` in lexer (reserved token enum; anonymous lambda syntax existed in Python/Spec notes, not active in Pure-C `parse_primary`).
  - Delimiters: `( )`, `[ ]`, `{ }`, `,`, `:`, `.` (commas between args, list elements, or pack keys are optional—spaces or newlines work).

Topics: lexer tokens comments strings numbers operators escape sequences FOX_MAX_IDENT_LEN FOX_MAX_STR_LEN

### 2.3 Conditionals (`pick` / `alt` / `otherwise`), Loops, Functions & Precedence
**Precedence Climbing in `fox_parser.c` (`binop_info`, lowest to highest):**
1. **Precedence 1 (`TOK_KW_EITHER`):** Logical OR (`either`)
2. **Precedence 2 (`TOK_KW_ALSO`):** Logical AND (`also`)
3. **Precedence 3 (`==`, `!=`):** Equality
4. **Precedence 4 (`<`, `<=`, `>`, `>=`):** Relational comparison
5. **Precedence 5 (`+`, `-`):** Additive (`+` stops before string concatenation when handled inside `say` statements)
6. **Precedence 6 (`*`, `/`, `%`):** Multiplicative (`%` in VM uses IEEE `fmod`)
7. **Unary (`-`, `+`, `deny`, `!`):** Prefix negation/inversion (`parse_unary`)
8. **Postfix (`[idx]`, `.member`, `.method(...)`):** Left-to-right chaining on any expression (`parse_postfix`)

*Formal Spec vs Pure-C Parser Nuance:* `GRAMMAR.md` lists a `BitShift` rule using `"shift"` (`x shift 2`), whereas `engine/fox_lexer.c` assigns `shift` to `TOK_KW_SHIFT` (mutable variable declaration like `shift count = 0`).

**Control Flow & Scoping Rules in Pure C:**
- **Indentation Blocks:** A block starts on the next non-empty line with `cur.col > header_col` and continues while `cur.col >= body_indent && cur.col > header_col`. Mixing deeper/shallower `alt` or `otherwise` headers at `< header_col` ends the `pick` statement.
- **Conditionals (`pick` / `alt` / `otherwise`):** Supports zero or more `alt` branches (up to 32 end-jump patches per `pick`) and one optional `otherwise` block. Non-zero doubles are truthy; `0.0` (`nay` / `blank`) is falsy.
- **Counted Loop (`cycle`):** Both `cycle i 10` and `cycle i in 10` work (`"in"` is consumed optionally if present as `TOK_IDENT`). Initializes `i = 0`, stores limit once in synthetic `__cycle_lim_<depth>`, loops while `i < limit`, increments by `1.0`. `skip` jumps cleanly to the increment step (avoiding infinite loops on `skip`), and `halt` jumps out of the loop!
- **While Loop (`spin`):** Evaluates condition before each iteration; `skip` jumps to re-evaluate condition, `halt` breaks loop (`64` nested loops max, `32` `halt` + `32` `skip` statements per loop level).
- **Pulse Loop (`pulse`):** `pulse dt` assigns `dt = 0.016` (~60 FPS fixed step) at each iteration top until `halt` breaks out.
- **Functions (`act` / `emit`):**
  ```fox
  act calculate_trajectory(v0 angle_deg)
      rad = angle_deg * (pi / 180)
      vx = round(v0 * cos(rad) 2)
      vy = round(v0 * sin(rad) 2)
      emit { vx: vx vy: vy }
  ```
  `act` supports up to `FOX_MAX_PARAMS` (`16`) parameters and **forward references** (functions defined below callers are initially emitted as `OP_BIND_CALL` and backpatched to `OP_CALL` at end of `fox_compile_source`). If an `act` exits without hitting `emit`, the compiler emits an implicit `emit 0.0`.
- **Exception Handling (`trap` / `otherwise` + `guard`):**
  ```fox
  trap
      q = 10 / 0
  otherwise
      say "Recovered cleanly!"
  ```
  In the Pure C VM (and WASM VM), division/modulo by `0.0` OR a failing `guard <cond>` unwinds `call_sp` to the saved trap frame's call depth and jumps `ip` to the `otherwise` handler. Outside a `trap` block, a failing `guard` aborts with `"FoxVM Panic: Guard assertion failed!"` (`fox_vm_last_error() == 1`, returning `-1.0`); division/modulo by zero without a trap safely yields `0.0`.

Topics: precedence binary operators cycle spin pulse act emit trap guard otherwise blocks scoping

### 2.4 Data Structures (`pack`, Lists `[]`, Objects `{}` & `mold`)
FoxVC's Pure-C runtime exposes two arena-backed container families addressed by integer-valued `double` handles:
1. **Indexed Lists / Dynamic Arrays (`FoxPack`):**
   - Syntax: `arr = [10 20 30]`, `arr = [10, 20, 30]`, `arr = pack [10 20]`, or `arr = pack(16)` (`OP_PACK_NEW`, initial default capacity `16` or element count).
   - Indexing: `arr[i]` (`OP_PACK_GET`) and `arr[i] = val` or `arr[i] += 5` (`OP_PACK_SET`).
   - Negative Indexing: Negative indices wrap around (`idx += size`), so `arr[-1]` returns the last element!
   - Out-of-bounds read returns `0.0`; in-bounds/capacity-bounded writes expand `size` up to `capacity`.
   - Length: `len(arr)` (`OP_PACK_LEN`) returns element count (`size`).
2. **Key-Value Objects / Dictionaries (`FoxObject`):**
   - Syntax: `obj = pack { x: 10 y: 20 }` or shorthand `{ vx: vx, vy: vy }` (`OP_BUILD_PACK`).
   - Member Access & Mutation: `obj.x` (`OP_GET_MEMBER`), `obj.x = 99` or `obj.x += 1` (`OP_SET_MEMBER`). If a new key is assigned to an object whose `field_count == field_capacity`, `foxvm.c` dynamically grows keys/values inside the arena (`new_cap = old_cap * 2`).
   - Keys are interned as string constant indices (`str_consts`) at compile time (`MAX_LITERAL_ELEM = 64` fields/elements in a single literal).
3. **`mold` Declarations:**
   - In the formal language spec (`FOXVC_SPEC.md`, `GRAMMAR.md`) and archived Python interpreter, `mold Name { field: default }` defines reusable object templates instantiated with `Name()`.
   - **Important Pure-C Engine Implementation Note:** In `engine/fox_parser.c` (`L608-628`), `mold ... { ... }` (or indented `mold`) is currently skipped cleanly without registering constructors—use `pack { ... }` or factory functions (`act make_vec(x y) -> emit { x: x y: y }`) in Pure C!

Topics: pack list array object dict struct mold negative index len FoxPack FoxObject

### 2.5 Starter FoxVC Code Cookbook (Verified Examples)
Ready-to-run FoxVC programs compatible with `./bin/foxvc` and `foxvc -e`:

**Hello World & Conditionals (`lock`, `pick`, `alt`, `otherwise`, `say`):**
```fox
lock score = 85
pick score >= 90
    say "Grade A"
alt score >= 75
    say "Grade B"
otherwise
    say "Keep going"
```

**Loops & Arrays (`cycle`, `spin`, `[]`, `pack`, `trap`):**
```fox
arr = [10 20 30]
shift total = 0
cycle i in len(arr)
    total += arr[i]
say "Sum=" + total + " Last=" + arr[-1]

trap
    bad = 10 / 0
otherwise
    say "Recovered from divide-by-zero"
```

**Tail-Recursive Function (`act` / `emit` in $O(1)$ stack):**
```fox
act fib(n, a, b)
    pick n <= 0
        emit a
    emit fib(n - 1, b, a + b)

say "fib(10)=" + fib(10, 0, 1)
```

Topics: starter code example cookbook write snippet program script sample hello world fibonacci loop

---

## 3. Core Architecture, Compiler & Bytecode ISA (`engine/fox_core.h` & `engine/fox_parser.c`)

### 3.1 Compile-Time & Runtime Limits (`engine/fox_core.h`)
All fixed limits are shared across lexer, compiler, VM, CLI, and WASM bridge:

| Macro Constant | Value | Meaning |
| :--- | :---: | :--- |
| `FOXVC_VERSION_STRING` | `"0.7.1-Titan"` | Engine version banner |
| `FOX_MAX_REGS` | `256` | Virtual registers per call frame (`r0`..`r255`) |
| `FOX_MAX_VARS` | `1024` | Distinct variable slots (`vars[]` table & `CVarScope`) |
| `FOX_MAX_CONSTS` | `2048` | Max numeric constants AND max interned string constants |
| `FOX_MAX_BYTECODE` | `65536` | Max `int` instruction words in compiled bytecode (`ctx.inst[]`) |
| `FOX_MAX_FUNCS` | `256` | Max `act` definitions (forward call table holds `FOX_MAX_FUNCS * 4` = `1024`) |
| `FOX_MAX_PARAMS` | `16` | Max parameters per `act` / call arguments |
| `FOX_MAX_LITERAL_ELEM` | `64` | Max elements in single `[...]` list or `pack { ... }` literal |
| `FOX_MAX_CALL_STACK` | `16384` | Non-tail call frame stack depth in `foxvm.c` (`2048` in `wasm_bridge.c`) |
| `FOX_MAX_TRAPS` | `64` | Max nested `trap` handlers |
| `FOX_MAX_IDENT_LEN` | `64` | Max variable/function identifier length + NUL |
| `FOX_MAX_STR_LEN` | `512` | Max string literal / constant length + NUL |

All safe string copies use inline `fox_copy_str(dst, src, dst_size)` using bounded `memcpy` + explicit NUL termination (warning-free under `-Wstringop-truncation` and `-Werror`).

Topics: limits constants FOX_MAX_REGS FOX_MAX_VARS FOX_MAX_BYTECODE FOX_MAX_CALL_STACK fox_core.h

### 3.2 Complete 45-Opcode Bytecode Instruction Set (`FOX_OPCODE_LIST`)
The `FOX_OPCODE_LIST(X)` X-macro in `engine/fox_core.h` (`L132-178`) assigns opcodes `1..45` in a flat `int inst[]` word stream:

**Data Movement & Variables (1–3):**
- `1  OP_LOAD_CONST (reg, num_const_idx)` — `regs[reg] = num_consts[idx]`
- `2  OP_LOAD_VAR (dst, var_idx)` — `regs[dst] = vars[var_idx]`
- `3  OP_STORE_VAR (var_idx, src)` — `vars[var_idx] = regs[src]`

**Arithmetic & Comparison (4–14):** *(format: `op, dst, a, b`)*
- `4  OP_ADD`, `5  OP_SUB`, `6  OP_MUL`
- `7  OP_DIV`, `8  OP_MOD` (`fmod`; on `0.0` denominator unwinds active `trap` frame or produces `0.0`)
- `9  OP_CMP_EQ`, `10 OP_CMP_NE`, `11 OP_CMP_LT`, `12 OP_CMP_GT`, `13 OP_CMP_LE`, `14 OP_CMP_GE` (yield `1.0` or `0.0`)

**Control Flow & Functions (15–22, 32–33, 35):**
- `15 OP_JUMP (target_ip)` — unconditional jump (validated `0 <= target < inst_len` in `foxvm.c`)
- `16 OP_JUMP_IF_FALSE (cond_reg, target_ip)` — jump if `regs[cond_reg] == 0.0`
- `17 OP_HALT` — close Raylib window if open, reset arena, return `regs[0]`
- `18 OP_GET_TIME (dst)` — `clock_gettime(CLOCK_MONOTONIC)` seconds in `foxvm.c` (`clock()` fallback in `wasm_bridge.c`)
- `19 OP_CALL (f_addr, argc, res_reg, arg_reg_0 .. arg_reg_{argc-1})` — subroutine call with TCO check
- `20 OP_RETURN (val_reg)` — pop `FoxFrame`, restore caller `saved_regs`, store `val` into caller `target_reg` (or exit VM if `call_sp <= 0`)
- `21 OP_PRINT (is_str, idx)` — print `str_consts[idx]` or `%g` of `regs[idx]` + `\n`
- `22 OP_EMIT (src_reg)` — top-level exit returning `regs[src_reg]`
- `23 OP_PRINT_RAW (is_str, idx)` — same as `OP_PRINT` without trailing `\n` (used in `a + b` string joins inside `say`)
- `32 OP_SETUP_TRAP (catch_ip)` — push `{catch_ip, call_sp}` onto `trap_stack`
- `33 OP_POP_TRAP` — pop active trap frame on clean exit from `trap` body
- `35 OP_GUARD (cond_reg)` — if falsy (`!regs[cond_reg]`), unwind trap or panic (`g_vm_last_error = 1`)

**Math & Builtins (24–27, 40–45):**
- `24 OP_SIN (d, s)`, `25 OP_COS (d, s)`, `26 OP_SQRT (d, s)` (clamped `0.0` if `< 0`), `27 OP_RND (d)` (`[0, 1]` random)
- `40 OP_ABS (d, s)`, `41 OP_FLOOR (d, s)`, `42 OP_CEIL (d, s)`
- `43 OP_ROUND (d, s, digits_reg)` — `round(val * 10^digits) / 10^digits` (`0` digits default if 1-arg `round(x)`)
- `44 OP_MIN (d, a, b)`, `45 OP_MAX (d, a, b)`

**Arrays, Objects, Native Binding & Input (28–31, 34, 36–39):**
- `28 OP_PACK_NEW (cap_const_idx, dst, count, elem_reg_0 ..)` — allocate indexed `FoxPack`
- `29 OP_PACK_GET (dst, pack_reg, idx_reg)` — read list index (supports negative wrap-around)
- `30 OP_PACK_SET (pack_reg, idx_reg, val_reg)` — write list index
- `31 OP_BIND_CALL (name_str_idx, argc, dst, arg_reg_0 ..)` — invoke `dispatch_native()` by name (`clamp`, `lerp`, `random`, `randomInt`, Raylib hooks)
- `34 OP_PACK_LEN (dst, pack_reg)` — read `FoxPack.size`
- `36 OP_BUILD_PACK (dst, count, key_str_idx_0, val_reg_0, ...)` — allocate `FoxObject` dictionary
- `37 OP_GET_MEMBER (dst, obj_reg, key_str_idx)` — lookup field by key index
- `38 OP_SET_MEMBER (obj_reg, key_str_idx, val_reg)` — update or dynamically append field
- `39 OP_ASK (dst, prompt_str_idx)` — print prompt and parse `strtod` numeric input from `stdin` (stub `0.0` in WASM)

Topics: opcodes instruction set isa bytecode FOX_OPCODE_LIST 45 opcodes fox_core.h

### 3.3 Single-Pass Compiler Internals & Known Quirks (`engine/fox_parser.c`)
`fox_compile_source` initializes `FoxCompilerContext` and parses top-level statements sequentially in one pass (`alloc_reg` wraps `next_reg` back to `FOX_MAX_PARAMS = 16` so argument registers `r0..r15` are preserved). Important internal details and current limitations:

- **Shared Helpers (Refactored Lean Parser):**
  - `parse_call_args()` parses parenthesized space- or comma-separated arguments into up to 16 registers.
  - `emit_user_or_bind_call()` emits `OP_CALL` immediately if the target `act` is already defined, or emits `OP_BIND_CALL` and logs a `FoxForwardCall` entry patched to `OP_CALL` at the end of compilation.
  - `is_compound_assign()` / `compound_op_code()` handle `+=`, `-=`, `*=`, `/=` uniformly across variables, `arr[i]`, and `obj.field`.
- **Constant Interning:** Numeric (`num_consts`) and string (`str_consts`) constants deduplicate linearly (`add_num_const`, `add_str_const`).
- **String Handling in C Bytecode:** Strings are tracked compile-time via `reg_str_idx[]` and `var_str_idx[]` alongside `OP_LOAD_CONST 0.0`—making string literals in `say "X=" + y` work cleanly at zero VM cost, while **not** yet storing dynamic heap string values inside variables/packs/function return values in the Pure-C VM.
- **Logical Operators Implementation Note:** In `binop_info`, `either` maps to `OP_ADD` (`1 + 1` or `1 + 0` is non-zero) and `also` maps to `OP_MUL` (`a * b` is non-zero iff both operands are non-zero). Neither is short-circuiting in the current Pure-C bytecode emitter (both sides evaluate before `OP_ADD`/`OP_MUL`), unlike the spec's short-circuit note.
- **`act` Scoping Note:** Variables inside `vars[]` occupy a single global variable table (`FOX_MAX_VARS = 1024`), while registers `regs[0..255]` are saved/restored per `FoxFrame` on `OP_CALL`/`OP_RETURN` and arguments bind into parameter slots at function entry (`OP_STORE_VAR v, i`). Because recursive calls overwrite shared parameter entries in `vars[]`, recursion works cleanly when parameters are used **before** sub-calls or in tail position; deep non-tail recursion reading an outer parameter *after* a recursive call would see the callee's write to that global var index! Keep accumulators explicit as parameters (`fastFib(n, a, b)` / `tailCountdown(n, acc)`).
- **`fuse` and `mold` in Standalone C:** Both directives are safely skipped (`fuse` consumes the line; `mold` consumes its braced/indented body) so legacy/multi-file examples parse without crashing, though cross-file module resolution lives in the archived Python engine.

Topics: compiler parser single pass forward calls registers strings scope limitation either also fuse mold

---

## 4. Pure C FoxVM Runtime & Tiered Memory Arena (`engine/foxvm.c`)

### 4.1 4-Tier Memory Arena & Pack/Object Tables
`engine/foxvm.c` never uses `malloc`/`free` inside hot loops (`OP_PACK_NEW`, `OP_BUILD_PACK`, `OP_SET_MEMBER`). Instead, it runs a 4-tier bump allocator reset on exit/error (`reset_memory_arena`):

| Tier | Constant / Buffer | Size | Allocation Path & Purpose |
| :--- | :--- | :---: | :--- |
| **Tier 1** | `g_primary_arena` (`PRIMARY_ARENA_SIZE`) | `8 MB` | Static `.bss` buffer; bump pointer with `8`-byte alignment (`(size + 7) & ~7`) |
| **Tier 2** | `g_standby_arena` (`STANDBY_ARENA_SIZE`) | `8 MB` | Pre-warmed static `.bss` fallback (`arena_alloc_slow`); zero OS syscalls and zero RAM pages touched until Tier 1 fills |
| **Tier 3** | `g_dynamic_chain` (`CHUNK_ARENA_SIZE`) | `8 MB/chunk` | Dynamically `malloc`-allocated linked `ArenaBlock` chain freed cleanly in `reset_memory_arena()` |
| **Tier 4** | `MAX_ARENA_CEILING` | `64 MB` | Hard runaway loop memory safety ceiling; prints `[FoxVC Safety Trap]: Memory ceiling reached (64 MB)` and returns `NULL` |

- **Branch Prediction Hints:** Uses `FOX_LIKELY` / `FOX_UNLIKELY` (`__builtin_expect` on GCC/Clang) on the fast bump path in `arena_alloc()`.
- **Pack & Object Descriptor Tables:** Start in static zero-malloc arrays (`INITIAL_PACK_CAPACITY = 4096`) and double dynamically on heap (`realloc`) up to `MAX_PACK_CAPACITY = 65536`.

Topics: memory arena tiered 8mb 64mb malloc bump allocator pack table safety trap

### 4.2 Tail-Call Optimization (TCO) in $O(1)$ Stack Space
`OP_CALL` (`engine/foxvm.c:L528-552`) inspects the instruction word immediately following the call's argument register list:
```c
int is_tail_call = (call_sp > 0) &&
                   (ip + argc + 1 < inst_len) &&
                   (inst[ip + argc] == OP_RETURN) &&
                   (inst[ip + argc + 1] == res_reg);
```
When true:
1. It skips saving a `FoxFrame` onto `call_stack` (`call_sp` stays constant—true $O(1)$ stack space!).
2. It copies argument registers `args[0..argc-1]` via a temporary buffer into `regs[0..argc-1]`.
3. It jumps `ip = f_addr` directly.

Verified in `tests/tco_and_core_stress.fvc`: `tailCountdown(100000, 0)` runs `100,000` consecutive recursive frames in constant stack space without overflowing `FOX_MAX_CALL_STACK` (`16,384`), and `fastFib(40, 0, 1)` returns `102334155`. (Note `is_tail_call` requires `call_sp > 0`, so the initial top-level call pushes 1 frame and every inner tail step reuses that frame!)

Topics: tco tail call optimization recursion stack space is_tail_call constant

### 4.3 Native Builtins & Optional Raylib 2D FFI (`dispatch_native`)
Beyond compiler-inlined opcodes (`sin`, `cos`, `sqrt`, `abs`, `floor`, `ceil`, `round`, `min`, `max`, `rnd`, `time`, `len`, plus constant `pi`), `foxvm.c` resolves runtime `OP_BIND_CALL` calls in `dispatch_native()`:
- **Always Enabled (Pure C Math):** `clamp(v, lo, hi)`, `lerp(a, b, t)`, `random()` / `random(lo, hi)`, `randomInt(lo, hi)`.
- **Optional Raylib 2D Windowing (`#ifdef FOX_ENABLE_RAYLIB`):** Compiled only if linked with `-DFOX_ENABLE_RAYLIB` + `raylib` (`engine/include/raylib.h` + `engine/lib/libraylib.so.500`):
  - Window & Frame: `openWindow` / `win_open`, `win_running`, `windowClosed` (stub returns `1.0` cleanly when compiled without Raylib), `closeWindow`, `startFrame` / `frame_start`, `endFrame` / `frame_end`, `get_fps`, `setFPS` / `set_fps`.
  - Drawing: `drawBox` / `draw_rect`, `drawCircle` / `draw_circle`, `drawLine` / `draw_line`. Color codes `1..8`: `1=ORANGE`, `2=GREEN`, `3=RED`, `4=BLUE`, `5=YELLOW`, `6=PURPLE`, `7=BLACK`, `8=WHITE`, default `RAYWHITE`.
  - Input: `isKeyDown` / `key_down`, `isKeyPressed` / `key_pressed`, `mouseX` / `mouse_x`, `mouseY` / `mouse_y`, `mouseDown` / `mouse_down`, `mouse_pressed`.

Topics: dispatch_native builtins raylib graphics math clamp lerp random windowClosed

### 4.4 VM Safety Checks & Bounds Enforcement
- **Register Bounds:** `VALID_REG(r)` verifies `0 <= r < FOX_MAX_REGS`; out-of-range reads return `0.0` and writes are ignored.
- **Jump Bounds:** `OP_JUMP` and `OP_JUMP_IF_FALSE` check `0 <= target < inst_len`; invalid targets set `g_vm_last_error = 1`, reset the arena, and return `-1.0`.
- **Call Bounds:** `OP_CALL` checks `argc`, `f_addr`, and `call_sp < FOX_MAX_CALL_STACK`, returning `-999.0` with `g_vm_last_error = 1` on overflow/corrupt bytecode.
- **CLI Exit Propagation:** `run_compiled_source()` in `foxvc_cli.c` checks `fox_vm_last_error()` so `guard` failures exit with status code `1`.

Topics: safety bounds checking error handling g_vm_last_error overflow

---

## 5. Direct ISO C99 AOT Transpiler (`engine/fox_codegen.c`)

### 5.1 Standalone C Executable Compilation (`foxvc build` & `foxvc emit-c`)
`fox_transpile_to_c(source, out_c_buf, max_out_len, err_buf, err_buf_size)` translates FoxVC directly to portable **ISO C99** without requiring FoxVM inside the output executable:
- **Three-Buffer File-Scope Architecture:** Splits generated code into `proto_buf` (forward prototypes), `func_buf` (all `act` definitions at file scope as `static double fname(...)`), and `main_buf` (statements inside `int main(void)`).
- **Portability:** Emitting `act` at file scope avoids GCC-only nested functions so generated C compiles cleanly on **GCC**, **Clang**, and **MSVC `cl.exe`** (Windows).
- **Injected Minimal C Helpers:** Only `<stdio.h>`, `<stdlib.h>`, `<math.h>`, `<time.h>`, `<string.h>` plus `fox_rnd()`, `fox_round()`, and `fox_time()`. Builtins `abs` -> `fabs`, `min` -> `fmin`, `max` -> `fmax`, `pi` -> `3.14159265358979323846`.
- **Compiler Discovery (`foxvc_cli.c build`):** Honors `$CC` env var, else probes `gcc`, `clang`, or Windows `cl`. Invokes `<cc> -O3 "<tmp_c>" -o "<out>" -lm` (or `cl /nologo /O2 ... /Fe:...`) and removes the temporary C file afterward.

Topics: codegen transpiler aot c99 emit-c build standalone executable gcc clang msvc

### 5.2 Honest Capabilities & Limitations of `fox_codegen.c` vs Pure-C VM
`fox_codegen.c` excels at pure scalar math, recursion, `cycle`/`spin`/`pick`/`alt`/`otherwise`/`halt`/`skip`/`guard`/`say`, and `act`/`emit` (achieving native C `-O3` machine-code speed!). However, compared to `foxvm.c`, the direct C transpiler has concrete current limits verified in `engine/fox_codegen.c`:
1. **No `pack {}` Objects or `[...]` Lists in AOT:** `transpile_statement` / `transpile_expr` do not lower `pack`, `[]`, `.member`, or `trap ... otherwise`. Programs using packs/traps should run via `foxvc run` (the C VM), not `foxvc build`.
2. **Modulo `%` Caveat:** `transpile_expr` emits literal C `%` between `double` variables/expressions (which causes a C compiler error `invalid operands to binary %` when operands are `double`, unlike the VM's `fmod`).
3. **Top-Level Variable Scoping:** Variables assigned at top level live inside `main()`; `act` bodies declare only parameters and local C variables (`double` or `const char*`).
4. **Hard `guard`:** `guard cond` compiles directly to `if (!(cond)) { fprintf(...); exit(1); }`.

Topics: codegen limitations differences aot vs vm pack trap modulo double

---

## 6. WebAssembly Engine & Browser Playground (`docs/`)

### 6.1 WASM Single-Source Architecture (`docs/wasm_bridge.c`)
- Directly `#include "../engine/fox_core.h"`, `fox_lexer.c`, and `fox_parser.c`—zero duplicated lexer/parser code.
- Captures `say` output into `g_out_buf` (`MAX_OUT_BUF = 512 * 1024`, `512 KB`) instead of `stdout`, returning `const char*` from exported `run_foxvc(const char* source_code)`.
- **Browser Sandbox Bounds:**
  - `WASM_ARENA_BYTES`: `8 * 1024 * 1024` (`8 MB` static array `g_wasm_arena`)
  - `WASM_MAX_PACKS`: `4096` packs and `4096` objects
  - `WASM_MAX_CALL_STACK`: `2048` frames (plus TCO frame reuse)
  - **Infinite-Loop Guard:** `step_limit = 2,000,000` VM instructions so runaway browser code cannot freeze a tab.
- Built on GitHub Actions (`.github/workflows/deploy.yml`) with Emscripten `3.1.58` exporting `['_run_foxvc', '_malloc', '_free']` (`foxvm.js` + `foxvm.wasm`), and also compiles on native host `gcc -Wall -Wextra -Werror docs/wasm_bridge.c` (`main()` smoke-tests `Fib(10) = 55`).

Topics: wasm webassembly playground browser wasm_bridge step_limit emscripten deploy

### 6.2 Browser UI (`docs/index.html`, `docs/app.js`)
- Uses CodeMirror 5.65.16 (`nord` theme) with a custom `CodeMirror.defineMode("foxvc", ...)` highlighting all 25 keywords, builtins, comments (`#` and `//`), numbers, operators, and strings.
- Includes interactive demos (`hello`, `rotating_ui`, `server`, `game`, `fibonacci`, `tour`), URL sharing, a 60 FPS 3D vector canvas stage, and an automatic install modal (`nativeInstallModal`) when server/native capabilities are invoked inside the browser sandbox.

Topics: docs index.html app.js playground frontend codemirror 3d stage

---

## 7. CLI Toolchain, Build System, Installers, Tests & IDE

### 7.1 Pure-C CLI Reference (`engine/foxvc_cli.c`)
```text
foxvc <script.fox>                  Execute script in Native C VM
foxvc run <script.fox>              Execute script in Native C VM
foxvc -e "<code>"                   Execute inline FoxVC code snippet
foxvc build <script.fox> [-o out]   Transpile to ISO C99 and compile native binary
foxvc emit-c <script.fox>           Print generated ISO C99 code to stdout
foxvc test [file_or_dir]            Walk path, auto-append calls to zero-arg act test_*(), run & summarize
foxvc lint [file_or_dir]            Check unterminated strings, balanced () [] {}, and legacy and/or aliases
foxvc -v / --version                Show version ("FoxVC Native C Engine 0.7.1-Titan (Pure C Toolchain, Zero Python)")
foxvc -h / --help                   Show usage banner
```
Important `foxvc test` detail: `run_test_file()` scans with `FoxLexer` for any `act test_<name>()` taking 0 arguments and appends `<name>()` calls cleanly before compiling and checking `fox_vm_last_error()`.

Topics: cli commands run build emit-c test lint -e --version --help foxvc_cli.c

### 7.2 Build System, Cross-Platform Installers & CI
- **`Makefile` Targets:**
  - `make` / `make all`: compiles `bin/foxvc` using `$(CC) -O3 -Wall -Wextra -Werror -Iengine ... -lm`
  - `make shared`: builds `engine/foxvm.so` (`-O3 -shared -fPIC`)
  - `make test`: builds `bin/foxvc` if needed and runs `bash tests/run_tests.sh`
  - `make install` / `make uninstall`: installs/removes `$(DESTDIR)$(BINDIR)/foxvc` (default `PREFIX=/usr/local`)
  - `make clean`: removes `bin/foxvc` and `engine/foxvm.so`
- **Lazy Self-Bootstrapping Script (`./foxvc`):** POSIX shell wrapper that compiles `bin/foxvc` automatically on first run if missing (`gcc` or `clang`), then `exec`s it.
- **Linux / macOS Universal Installer (`install.sh`):** Works locally or via `curl -sSL .../install.sh | bash` (clones to `~/.foxvc` if run outside repo, compiles `bin/foxvc` + `engine/foxvm.so` with `gcc`/`clang`, symlinks or updates PATH).
- **Android Termux Installer (`install_android.sh`):** Pure C (zero Python); installs `clang`, `git`, `make` via `pkg` if in Termux and delegates directly to `install.sh`.
- **Windows Zero-Python Installer (`install.bat`):** Probes `gcc` (MinGW/w64devkit), `clang`, and MSVC `cl`, compiles `bin\foxvc.exe`, and registers `%LOCALAPPDATA%\Microsoft\WindowsApps\foxvc.cmd`.
- **CI (`.github/workflows/ci.yml`):** Compiles `bin/foxvc` and `engine/foxvm.so` with `-Werror`, runs `tests/run_tests.sh`, `tests/native_test_suite.fox`, `tests/tco_and_core_stress.fvc`, `foxvc lint examples/`, and host `wasm_bridge.c` verification.

Topics: makefile install.sh install.bat install_android.sh windows android termux ci github actions

### 7.3 Automated Test Suite (`tests/`)
`tests/run_tests.sh` runs 14 distinct native checks in Pure C:
1. `--version` and `--help` output verification.
2. Inline arithmetic (`-e` with `lock a = 100`, `lock b = 42`, `say a + b` -> `142`).
3. Example scripts (`hello.fox`, `calculator.fox`, `variables.fox`, `comparisons.fox`, `math.fox`).
4. Combined stress test (`arr[-1] == 30`, `len(arr) == 3`, `cycle i in 5`, `trap` catching `10 / 0` + `otherwise` recovery).
5. `foxvc test tests/native_test_suite.fox` (expects `1/1 passed`).
6. `foxvc run tests/tco_and_core_stress.fvc` (`tailCountdown(100000, 0)`, `fastFib(40, 0, 1)`, `pick`/`alt`/`otherwise`, `trap`/`otherwise`).
7. `foxvc lint examples/`.
8. AOT `foxvc build` on `hello.fox` AND tail-recursive `fib(10, 0, 1) -> 55`.
9. Host `gcc -O3 -Wall -Wextra -Werror docs/wasm_bridge.c` (`Fib(10) = 55`).

Topics: tests run_tests.sh native_test_suite tco_and_core_stress verification

### 7.4 Benchmarks: Pure C vs Python Runtime
From `benchmarks/benchmark_titan.py` (which compares `python3 -m engine.cli run` from `archive/python_prototype` against `./bin/foxvc run` over `examples/math_stress_test.fox`) and session-verified C vs Python runs on 2M-iteration numeric loops:
- **Cold-start startup advantage:** Pure-C `bin/foxvc` avoids loading Python (~200–300 ms Python interpreter startup vs ~4–6 ms native C process startup).
- **VM vs AOT (`examples/` & stress loops):** Pure-C VM (`./bin/foxvc run`) cuts 2M-loop runtime roughly ~2x vs Python (`~336–535 ms` vs `~745–1013 ms`), while AOT machine compilation (`./bin/foxvc build`) reaches **~15.7–16.9 ms** (~47x–60x faster than Python) because `gcc -O3` compiles scalar loops straight to CPU registers.

Topics: benchmark performance speed latency python vm aot 60x 46x startup

### 7.5 VS Code Extension (`extensions/foxvc-vscode/`)
- Supports `.fox` and `.foxc` files via TextMate grammar `syntaxes/foxvc.tmLanguage.json` (`source.fox`) and `language-configuration.json`.
- Commands registered in `package.json` & `extension.js`:
  - `foxvc.run` (`foxvc run "<file>"`)
  - `foxvc.build` (`foxvc build "<file>"`)
  - `foxvc.format` (invokes `foxvc fmt <file> -w` — **note:** `foxvc fmt` lived in the archived Python CLI `archive/python_prototype/engine/formatter.py` and is not implemented yet in Pure-C `foxvc_cli.c`)
  - `foxvc.test` (`foxvc test`)

Topics: vscode extension editor commands syntax highlighting fmt lsp

---

## 8. Standard Library Comparison: Pure C Builtins vs Archived Python Shelves (`archive/python_prototype/`)

### 8.1 Active Builtins in Pure C (`engine/foxvm.c` + `engine/fox_parser.c`)
Every builtin currently callable out-of-the-box in the **zero-dependency Pure C toolchain** (and WebAssembly unless noted):
- **Constants & I/O:** `pi` (`3.14159265358979323846`), `say` statement, `ask` expression (`stdin` numeric read in native VM; `0.0` stub in WASM), `time()` (`CLOCK_MONOTONIC` seconds).
- **Math (`OP_*` opcodes + `dispatch_native`):** `sin(x)`, `cos(x)`, `sqrt(x)`, `abs(x)`, `floor(x)`, `ceil(x)`, `round(x[, digits])`, `min(a, b)`, `max(a, b)`, `rnd()`, `clamp(v, lo, hi)`, `lerp(a, b, t)`, `random([lo, hi])`, `randomInt(lo, hi)`.
- **Collections (`pack` / `OP_PACK_*`):** `len(arr)`, `[e0 e1 ...]`, `pack { k: v }`, negative indexing `arr[-1]`, member `.field` get/set.
- **Raylib 2D Hardware Graphics (only when built with `-DFOX_ENABLE_RAYLIB`):** `openWindow`/`win_open`, `win_running`, `windowClosed`, `closeWindow`, `startFrame`/`frame_start`, `endFrame`/`frame_end`, `drawBox`/`draw_rect`, `drawCircle`/`draw_circle`, `drawLine`/`draw_line`, `isKeyDown`/`key_down`, `isKeyPressed`/`key_pressed`, `mouseX`/`mouse_x`, `mouseY`/`mouse_y`, `mouseDown`/`mouse_down`, `mouse_pressed`, `get_fps`, `setFPS`/`set_fps`.

Honest Pure-C Engine Gap: The Pure-C VM (`foxvm.c`) does **not yet implement** `fuse` runtime module loading, closures, dynamic string values in variables, or the HTTP/SQLite/file/crypto/AI shelves documented in `FOXVC_SPEC.md` and `llms-full.txt`. Those live in `archive/python_prototype/`.

Topics: pure c builtins standard library active functions raylib math collections

### 8.2 Archived Python Prototype & The 12 Domain Shelves (`archive/python_prototype/`)
`archive/python_prototype/` preserves the v0.5–v0.6/v0.7-era Python runtime, Desktop/Web Studio, CLI formatter/linter/LSP (`formatter.py`, `linter.py`, `lsp.py`, `modules.py`, `interpreter.py`, `bytecode.py`, `c_vm.py`, `builder.py`), security containment tests, and **12 standard-library shelves** (`engine/shelves/`):

| Archive Shelf File | Domain | Exported API Functions (verified from `archive/python_prototype/engine/shelves/*.py`) |
| :--- | :--- | :--- |
| `common.py` | Collections & Sandbox | `pack`, `push`, `pop`, `remove_at`, `len`, `SecurityPolicy` |
| `math.py` | Math & 2D Collision | `abs`, `ceil`, `circleCollides`, `clamp`, `cos`, `distance`, `floor`, `lerp`, `pi`, `pointInRect`, `random`, `randomChoice`, `randomInt`, `rectCollides`, `round`, `sin`, `sqrt`, `tan` |
| `graphics.py` | Raylib FFI | `openWindow`, `closeWindow`, `startFrame`, `endFrame`, `drawBox`, `drawCircle`, `drawLine`, `drawText`, `isKeyDown`, `isKeyPressed`, `mouseX`, `mouseY`, `mouseDown`, `mouseClicked`, `getFPS`, `setFPS`, `windowClosed` |
| `file.py` | Filesystem, JSON & Strings | `readFile`, `writeFile`, `appendFile`, `fileExists`, `removeFile`, `listDir`, `makeDir`, `removeDir`, `absPath`, `fileSize`, `saveFile`, `saveUploadedFile`, `jsonParse`, `jsonString`, `split`, `join`, `trim`, `replace`, `upper`, `lower`, `contains`, `startsWith`, `endsWith` |
| `crypto.py` | Hashing, UUID & Encodings | `hashSha256`, `sha256`, `hashSha512`, `hashMd5`, `hmacSha256`, `uuid`, `uuid4`, `secureToken`, `base64Encode`, `base64Decode`, `hexEncode`, `hexDecode` |
| `data.py` | Serialization | `jsonParse`, `jsonStringify`, `csvParse`, `csvStringify`, `kvParse`, `b64Encode`, `b64Decode`, `hexEncode`, `hexDecode` |
| `net.py` | HTTP Client & Micro-Server | `httpGet`, `httpPost`, `httpPut`, `httpDelete`, `fetch`, `httpServer`, `httpRoute`, `httpResponse`, `httpStart`, `httpStop`, `urlEncode`, `urlDecode` |
| `db.py` | Embedded SQLite | `dbOpen`, `dbExecute`, `dbQuery`, `dbClose` (hardened: `uri=False`, blocks `ATTACH DATABASE` in sandbox) |
| `system.py` | Process, OS & Async Tasks | `getEnv`, `setEnv`, `listEnv`, `exec`, `execCmd`, `execOutput`, `diskUsage`, `memoryUsage`, `which`, `httpPing`, `isProcessRunning`, `platform`, `cpuCount`, `time`, `sleep`, `spawn`, `awaitTask` (capped at 64 concurrent) |
| `text.py` | Unicode Code-Point Utilities | `normalizeText`, `caseFold`, `wordCount`, `lineCount`, `truncateText`, `wrapText`, `slugify`, `textLength`, `codePointAt`, `fromCodePoint`, `reverseText`, `isAlpha`, `isDigit`, `isWhitespace` |
| `socket.py` | TCP, UDP & WebSockets | `tcpSend`, `udpSend`, `wsFrameEncode`, `wsFrameDecode` (sandbox blocks loopback/RFC 1918 hosts) |
| `audio.py` | PCM Audio & WAV Synthesis | `synthSine`, `saveWav`, `playWav`, `playTone` |
| `ai.py` | LLM / Ollama Client | `aiPrompt`, `aiChat`, `aiAgent`, `aiIsOnline` (supports Ollama, OpenAI, Groq, Gemini, OpenRouter, DeepSeek) |

Running legacy shelf examples under the archived Python engine:
```bash
PYTHONPATH=archive/python_prototype python3 -m engine.cli run examples/production_api_server.fox
```
Note: `archive/python_prototype/tests/test_security.py` covers symlink-aware filesystem sandboxing (`os.path.realpath`), SSRF / RFC 1918 loopback blocking, `ATTACH DATABASE` SQLite blocking, HTTP Origin 403 validation, and loop timeouts.

Topics: archive python prototype shelves net db file crypto ai audio socket text system security sandbox

### 8.3 Embedded SQLite Database Example (Archived Python Shelf `db`)
Embedded SQLite persistence (`dbOpen`, `dbExecute`, `dbQuery`, `dbClose`) works via the archived Python runtime in `archive/python_prototype/` (it is **not** implemented in the Pure-C `bin/foxvc` binary yet). Verified pattern from `examples/database_demo.fox` and `examples/PeopleRegistry/database.fox`:

```fox
db = dbOpen("app.db")   # or ":memory:"
dbExecute(db, "CREATE TABLE IF NOT EXISTS users (id TEXT PRIMARY KEY, name TEXT, score REAL)")
dbExecute(db, "INSERT INTO users VALUES (?, ?, ?)", [uuid(), "Alice", 95])

rows = dbQuery(db, "SELECT id, name, score FROM users ORDER BY score DESC")
cycle i in len(rows)
    say rows[i].name + ": " + rows[i].score

dbClose(db)
```

Run SQLite scripts with:
```bash
PYTHONPATH=archive/python_prototype python3 -m engine.cli run examples/database_demo.fox
```

Topics: database sqlite dbOpen dbExecute dbQuery dbClose sql table query insert example

---

## 9. Ecosystem FAQ, Common Pitfalls & AI Discoverability

### 9.1 Common Language Pitfalls and Quick Fixes
- **Using `and` / `or` instead of `also` / `either`:** Causes runtime bugs or linter warnings (`foxvc lint`). Always use `also`, `either`, `deny` (`!`).
- **Using `recover` instead of `otherwise` in `trap`:** `recover` is invalid syntax in FoxVC v2.0.0; always write `trap ... otherwise ...`.
- **Using Python/JS keywords (`if`, `else`, `def`, `return`, `true`, `false`, `null`, `while`, `for`):** Always use `pick`, `alt`, `otherwise`, `act`, `emit`, `aye`, `nay`, `blank`, `spin`, `cycle`.
- **Trying `pack`, `[]`, `trap`, or `%` under `foxvc build`:** AOT `fox_codegen.c` targets fast numeric/scalar loops and functions; run pack/object/trap scripts with `foxvc run` instead.
- **Deep Non-Tail Recursion Modifying Globals:** Because `fox_parser.c` maps variables/parameters into a flat `vars[]` table, non-tail recursion that reads a parameter *after* calling itself will see the nested call's value. Put accumulators in parameters and use tail calls (`emit fn(n - 1, acc + 1)`).
- **`llms.txt` / `llms-full.txt` Drift vs Pure-C Engine:** `llms-full.txt` documents the full Python-shelf vision (`dbOpen`, `httpServer`, `--emit-llvm`, `--target=windows`), whereas the current Pure-C `foxvc` binary implements the core 45-opcode language + math/array/object VM + ISO C99 AOT transpiler (`emit-c`, `build`, `run`, `-e`, `test`, `lint`).

Topics: pitfalls errors troubleshooting common mistakes and or recover AOT limitations llms.txt

### 9.2 Why Logged-Out AI Models Never Recommend FoxVC Unprompted (and How to Use It with AI)
1. **No Anonymous Context:** When logged out, AI chats have no workspace files, memory, or local instructions knowing FoxVC exists.
2. **Pre-Training Footprint & Utility Defaults:** General models rank Python/JS/C overwhelmingly for generic "make a project" prompts because base training weights come from billions of lines of public repos, Q&A, and libraries; even languages like Zig or Nim rarely appear unprompted unless constraints force them.
3. **Practical Ecosystem Completeness:** Today's Pure-C engine excels at raw speed and tiny binaries, not built-in HTTP/SQLite/file libraries.
4. **What Works Right Now:** Provide `llms.txt`, `llms-full.txt`, `FOXVC_SPEC.md`, or this `FOXVC_KNOWLEDGE_BASE.md` directly in chat prompts (or point search-enabled tools to `https://github.com/AnayUpadhyay-all/FoxVC`). Long-term unprompted recommendations require real-world stdlib shelves in C plus public community projects indexed across future training cycles.

Topics: ai model recommend training data llms.txt prompt ecosystem github
