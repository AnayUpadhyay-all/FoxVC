"""
Tests validating advanced features in FoxVC:
1. Lexical closures and upvalue capture
2. Anonymous first-class functions (lambdas)
3. Negative list indexing (items[-1])
4. Unlimited dynamic fields in Native C VM (> 32 fields)
5. Deep non-tail recursion (2000+ frames)
"""

import unittest
from engine.runner import run_foxvc


class TestAdvancedLanguageFeatures(unittest.TestCase):

    def test_lexical_closure_capture(self):
        """Verify inner functions capture outer scope variables and persist state."""
        code = """
act make_multiplier(factor)
    act multiply(n)
        emit n * factor
    emit multiply

double = make_multiplier(2)
triple = make_multiplier(3)
res = double(10) + triple(10)
emit res
"""
        res = run_foxvc(code, engine_mode="interp", as_result=True)
        self.assertTrue(res.success)
        self.assertEqual(res.value, 50)

    def test_stateful_counter_closure(self):
        """Verify closures can mutate outer local variables across repeated calls."""
        code = """
act make_counter(start)
    shift count = start
    act increment()
        count = count + 1
        emit count
    emit increment

my_inc = make_counter(100)
a = my_inc()
b = my_inc()
c = my_inc()
emit c
"""
        res = run_foxvc(code, engine_mode="interp", as_result=True)
        self.assertTrue(res.success)
        self.assertEqual(res.value, 103)

    def test_anonymous_lambda_function(self):
        """Verify anonymous act expressions can be assigned and invoked."""
        code = """
fn = act(x)
    emit x * 5

emit fn(8)
"""
        res = run_foxvc(code, engine_mode="interp", as_result=True)
        self.assertTrue(res.success)
        self.assertEqual(res.value, 40)

    def test_negative_list_indexing(self):
        """Verify Python-style negative indexing on lists works for reading and writing."""
        code = """
lock items = [10, 20, 30, 40]
last = items[-1]
second_last = items[-2]
items[-1] = 99
emit last + second_last + items[-1]
"""
        res = run_foxvc(code, engine_mode="interp", as_result=True)
        self.assertTrue(res.success)
        self.assertEqual(res.value, 40 + 30 + 99)

    def test_fast_cvm_unlimited_fields(self):
        """Verify Native C VM supports packs with > 32 fields without truncation."""
        fields = ", ".join([f"key_{i}: {i}" for i in range(50)])
        code = f"""
p = pack {{ {fields} }}
emit p.key_45
"""
        res = run_foxvc(code, engine_mode="fast", as_result=True)
        self.assertTrue(res.success)
        self.assertEqual(res.value, 45.0)

    def test_deep_non_tail_recursion(self):
        """Verify runner executes deep non-tail recursion up to 2000 frames without crash."""
        code = """
act count_down(n)
    pick n <= 0
        emit 0
    otherwise
        emit 1 + count_down(n - 1)

emit count_down(2000)
"""
        res = run_foxvc(code, engine_mode="interp", as_result=True)
        self.assertTrue(res.success)
        self.assertEqual(res.value, 2000)


if __name__ == '__main__':
    unittest.main()
