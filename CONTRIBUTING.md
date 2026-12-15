# Contributing to FoxVC

Welcome, and thank you for considering a contribution to FoxVC! FoxVC is a compact, zero-external-dependency scripting language with a native C bytecode VM. Contributions should preserve its small footprint, deterministic behavior, and stable 25-keyword language.

## Development setup

Requirements:

- Python 3.10 or newer.
- GCC or Clang with a C99-compatible toolchain.
- Git.

Clone the repository:

```bash
git clone https://github.com/AnayUpadhyay-all/FoxVC.git
cd FoxVC
```

FoxVC has no third-party Python runtime dependencies for its core test/build path. Compile the native VM shared library from the repository root:

```bash
gcc -Wall -Wextra -Werror -O3 -shared -fPIC engine/foxvm.c -o engine/foxvm.so -lm
```

The VM links against the standard C library and math library only. On systems using Clang, replace `gcc` with `clang`.

## Build and test

Build the Pure C toolchain and run a source file or build a standalone native executable:

```bash
make
./bin/foxvc run examples/hello.fox
./bin/foxvc build examples/math.fox -o math_app
./math_app
```

Run the Pure C verification suite, FoxVC source test suites, TCO/trap stress fixture, and example linter:

```bash
make test
./bin/foxvc test tests/native_test_suite.fox
./bin/foxvc run tests/tco_and_core_stress.fvc
./bin/foxvc lint examples/
```

The `foxvc test` command discovers `.fox`/`.fvc` test files and auto-invokes `test_*()` subroutines natively in C. The native C VM now supports both tail-call optimization (`OP_CALL` -> `OP_RETURN`) and recoverable error traps (`OP_SETUP_TRAP` / `OP_POP_TRAP`), so `tests/tco_and_core_stress.fvc` executes end-to-end in Pure C with zero Python dependency.

## Language syntax and compatibility

Use the v2.0.0 syntax in `FOXVC_SPEC.md` and `GRAMMAR.md`:

- Single-line comments start with `#`.
- Declare functions with `act name(parameters)`; return with `emit value`.
- Branch with `pick condition`, optional `alt condition`, and optional `otherwise`.
- Use `trap` followed by an `otherwise` recovery block for recoverable runtime errors.
- Use `guard condition` for an assertion and `say expression` for output.

`recover` is not a v2.0.0 keyword. Do not introduce it as an alias: the recovery clause is `otherwise`.

## Architecture and contribution priorities

Please keep these project constraints in mind:

- Keep C code warning-free under `-Wall -Wextra -Werror`.
- Preserve the zero-external-dependency core; do not add third-party runtime libraries without an agreed design discussion.
- Keep the native VM small, portable, and suitable for constrained devices.
- Preserve the exact 25-keyword language grammar. New language keywords require a separate design/RFC discussion.
- Keep native C VM and interpreter behavior aligned where the native VM claims feature support; document unsupported opcodes rather than silently falling back.

High-impact areas for contributions:

- VM edge-case, bytecode, memory-safety, and TCO regression tests.
- Reproducible Lua/Python benchmark comparisons with methodology and machine details.
- Clear, source-located lexer, parser, compiler, and runtime diagnostics.
- Small standard-library shelf helpers that do not duplicate existing APIs.
- Cross-platform build and CI reliability.

## Pull request checklist

Before opening a PR:

- [ ] Keep the change focused and explain the user-visible or engineering benefit.
- [ ] Add regression tests for changed behavior and edge cases.
- [ ] Run `make test` and `./bin/foxvc lint examples/`.
- [ ] Compile the C toolchain with `-Wall -Wextra -Werror` (`make clean && make all shared`).
- [ ] Update the relevant specification, changelog, or documentation.
- [ ] Confirm no new language keyword or external dependency was added unintentionally.
- [ ] Include actual test results and any known limitations in the PR description.

Thank you for helping keep FoxVC lean, reliable, and welcoming to contributors.
