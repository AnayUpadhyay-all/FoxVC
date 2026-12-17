#!/bin/bash
# ============================================================================
# FoxVC Native Pure C Verification Test Suite
# Tests CLI options, syntax compilation, expression evaluation, TCO, trap, and AOT
# ============================================================================
set -e

ROOT_DIR="$(cd "$(dirname "$0")/.." && pwd)"
FOXVC="${FOXVC:-$ROOT_DIR/bin/foxvc}"

if [ ! -x "$FOXVC" ]; then
    echo "⚙️ Building FoxVC native binary first..."
    make -C "$ROOT_DIR"
fi

echo "============================================================"
echo "          🦊 FoxVC Pure C Native Test Suite"
echo "============================================================"

# 1. Version and CLI flags
echo -n "• Testing --version ... "
$FOXVC --version | grep -q "FoxVC Native C Engine"
echo "PASSED"

echo -n "• Testing --help ... "
$FOXVC --help | grep -q "Usage:"
echo "PASSED"

# 2. Inline Expression Execution (-e)
echo -n "• Testing inline arithmetic (-e) ... "
RES=$($FOXVC -e "lock a = 100
lock b = 42
say a + b")
if [ "$RES" != "142" ]; then
    echo "FAILED (Got: $RES, Expected: 142)"
    exit 1
fi
echo "PASSED (Result: 142)"

# 3. Native File Execution (run)
echo -n "• Testing hello.fox ... "
$FOXVC run "$ROOT_DIR/examples/hello.fox" | grep -q "Welcome to the official .fox ecosystem!"
echo "PASSED"

echo -n "• Testing calculator.fox (pi, round, pack, .member) ... "
CALC_OUT=$($FOXVC run "$ROOT_DIR/examples/calculator.fox")
echo "$CALC_OUT" | grep -q "Launch Velocity X: 35.36"
echo "$CALC_OUT" | grep -q "Trajectory status: High Arc Nominal"
echo "PASSED"

echo -n "• Testing variables.fox ... "
$FOXVC run "$ROOT_DIR/examples/variables.fox" | grep -q "Fox"
echo "PASSED"

echo -n "• Testing comparisons.fox ... "
COMP_OUT=$($FOXVC run "$ROOT_DIR/examples/comparisons.fox" | tr '\n' ' ')
echo "$COMP_OUT" | grep -q "1 1"
echo "PASSED"

echo -n "• Testing math.fox ... "
$FOXVC run "$ROOT_DIR/examples/math.fox" > /dev/null
echo "PASSED"

# 4. Pack literals, negative indexing, cycle loops, and trap recovery
echo -n "• Testing pack/member, negative indexing, cycle, and trap ... "
ADV_OUT=$($FOXVC -e 'arr = [10, 20, 30]
guard arr[-1] == 30
guard len(arr) == 3
shift sum = 0
cycle i in 5
    sum += i
guard sum == 10
shift hit_after_zero = 0
shift recovered = 0
trap
    x = 10 / 0
    hit_after_zero = 1
otherwise
    recovered = 1
guard hit_after_zero == 0
guard recovered == 1
say "ADV_OK"')
if [ "$ADV_OUT" != "ADV_OK" ]; then
    echo "FAILED (Got: $ADV_OUT)"
    exit 1
fi
echo "PASSED"

# 5. Built-in native test & lint commands
echo -n "• Testing foxvc test tests/native_test_suite.fox ... "
$FOXVC test "$ROOT_DIR/tests/native_test_suite.fox" | grep -q "1/1 passed"
echo "PASSED"

echo -n "• Testing foxvc run tests/tco_and_core_stress.fvc ... "
$FOXVC run "$ROOT_DIR/tests/tco_and_core_stress.fvc" | grep -q "ALL TCO AND CORE STRESS CHECKS PASSED"
echo "PASSED"

echo -n "• Testing foxvc lint examples/ ... "
$FOXVC lint "$ROOT_DIR/examples" > /dev/null
echo "PASSED"

# 6. Standalone AOT Compilation (build) with top-level act functions (ISO C99)
echo -n "• Testing standalone machine binary build (hello + TCO fib) ... "
$FOXVC build "$ROOT_DIR/examples/hello.fox" -o /tmp/fox_test_bin > /dev/null
/tmp/fox_test_bin | grep -q "Welcome to the official .fox ecosystem!"
rm -f /tmp/fox_test_bin

cat << 'EOF' > /tmp/fox_fib_aot.fox
act fib(n, a, b)
    pick n == 0
        emit a
    emit fib(n - 1, b, a + b)

say "Fib: " + fib(10, 0, 1)
EOF
$FOXVC build /tmp/fox_fib_aot.fox -o /tmp/fox_fib_bin > /dev/null
/tmp/fox_fib_bin | grep -q "Fib: 55"
rm -f /tmp/fox_fib_aot.fox /tmp/fox_fib_bin
echo "PASSED"

# 7. WASM single-source-of-truth host build test
echo -n "• Testing WASM bridge (docs/wasm_bridge.c) ... "
gcc -O3 -Wall -Wextra -Werror "$ROOT_DIR/docs/wasm_bridge.c" -o /tmp/fox_wasm_test -lm
/tmp/fox_wasm_test | grep -q "Fib(10) = 55"
rm -f /tmp/fox_wasm_test
echo "PASSED"

echo "============================================================"
echo "🎉 ALL NATIVE C TESTS PASSED (Zero Python Dependency!)"
echo "============================================================"
