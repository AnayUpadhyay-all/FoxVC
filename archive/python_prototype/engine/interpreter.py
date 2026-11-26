"""
FoxVC Interpreter Engine (v0.5.2x)
Complete 25-keyword runtime with Native Lists, Indexing, and Real Pulse Loops.
"""

from typing import Any, Dict, List, Optional
import os
import time
from .shelf import get_standard_shelf
from .modules import ModuleManager, ModuleError


class RuntimeError(Exception):
    def __init__(self, message: str, line: int = 0, column: int = 0, file: Optional[str] = None):
        super().__init__(f"Runtime Error [{file or 'unknown'}] [Line {line}, Col {column}]: {message}")
        self.message = message
        self.line = line
        self.column = column
        self.file = file


class EmitSignal(Exception):
    def __init__(self, value: Any):
        self.value = value


class HaltSignal(Exception):
    pass


class SkipSignal(Exception):
    pass


from .runtime import FoxPack


def get_foxvc_type(val: Any) -> str:
    if val is None:
        return "blank"
    if isinstance(val, bool):
        return "bool"
    if isinstance(val, (int, float)):
        return "num"
    if isinstance(val, str):
        return "text"
    if isinstance(val, list):
        return "list"
    if isinstance(val, FoxPack):
        return "pack"
    return type(val).__name__


def is_foxvc_number(val: Any) -> bool:
    return isinstance(val, (int, float)) and not isinstance(val, bool)



class FoxClosure:
    def __init__(self, act_def, closure_env, interp=None):
        self.act_def = act_def
        self.closure_env = closure_env
        self.interp = interp
        self.name = getattr(act_def, "name", "")
        self.params = getattr(act_def, "params", [])
        self.body = getattr(act_def, "body", [])
        self.line = getattr(act_def, "line", 0)
        self.column = getattr(act_def, "column", 0)

    def __call__(self, *args):
        if self.interp is not None:
            return self.interp._invoke_act(self, list(args), self.line, self.column)
        raise RuntimeError(f"Cannot invoke closure '{self.name}' outside active interpreter")

    def __repr__(self):
        return f"<act {self.name}({', '.join(self.params)})>"


class Environment:
    def __init__(self, parent=None, initial=None):
        self.bindings: Dict[str, Any] = dict(initial) if initial else {}
        self.parent: Optional['Environment'] = parent

    def get(self, key: str, default: Any = None) -> Any:
        if key in self.bindings:
            return self.bindings[key]
        if self.parent is not None:
            return self.parent.get(key, default)
        return default

    def define(self, key: str, value: Any):
        self.bindings[key] = value

    def __contains__(self, key: str) -> bool:
        if key in self.bindings:
            return True
        if self.parent is not None:
            return key in self.parent
        return False

    def __getitem__(self, key: str) -> Any:
        if key in self.bindings:
            return self.bindings[key]
        if self.parent is not None:
            return self.parent[key]
        raise KeyError(key)

    def __setitem__(self, key: str, value: Any):
        curr = self
        while curr is not None:
            if key in curr.bindings:
                curr.bindings[key] = value
                return
            curr = curr.parent
        self.bindings[key] = value

    def update(self, other):
        for k, v in other.items():
            self.bindings[k] = v

    def clear(self):
        self.bindings.clear()

    def keys(self):
        merged = {}
        if self.parent is not None:
            for k in self.parent.keys():
                merged[k] = True
        for k in self.bindings.keys():
            merged[k] = True
        return merged.keys()

    def items(self):
        merged = {}
        if self.parent is not None:
            merged.update(dict(self.parent.items()))
        merged.update(self.bindings)
        return merged.items()

    def values(self):
        return [v for _, v in self.items()]

    def __iter__(self):
        return iter(self.keys())

    def __len__(self):
        return len(self.keys())


class Interpreter:

    STANDARD_BUILTINS = {
        'len': lambda x: len(x),
        'abs': lambda x: abs(x),
        'round': lambda x, n=0: round(x, int(n)) if n else round(x),
        'min': lambda *args: min(args[0]) if len(args) == 1 and hasattr(args[0], '__iter__') else min(*args),
        'max': lambda *args: max(args[0]) if len(args) == 1 and hasattr(args[0], '__iter__') else max(*args),
        'type': lambda x: type(x).__name__,
    }
    def __init__(self, policy: Optional[Any] = None, sandboxed: bool = False, allowed_dir: Optional[str] = None, input_source: Optional[Any] = None, filename: Optional[str] = "main.fox", module_manager: Optional[Any] = None, timeout: Optional[float] = None):
        self.security_policy = policy
        self.sandboxed = sandboxed
        self.allowed_dir = allowed_dir
        self.input_source = input_source
        self.timeout = float(timeout) if timeout is not None else None
        self.start_time = time.time()
        self.step_counter = 0
        self.shelf = get_standard_shelf(policy=policy, sandboxed=sandboxed, allowed_dir=allowed_dir)
        self.global_env = Environment(initial=self.shelf)
        self.current_env = self.global_env
        self.global_env.update({
            'max': lambda *args: max(args[0]) if len(args) == 1 and hasattr(args[0], '__iter__') else max(*args),
            'min': lambda *args: min(args[0]) if len(args) == 1 and hasattr(args[0], '__iter__') else min(*args),
            'type': lambda x: type(x).__name__,
        })
        self.locked_variables: set = set()
        self.functions: Dict[str, Any] = {}
        self.molds: Dict[str, Any] = {}
        self.active_file: Optional[str] = filename or "main.fox"
        self.module_manager = module_manager or ModuleManager()
        self.output_buffer: List[str] = []


    @property
    def variables(self):
        return self.current_env

    @variables.setter
    def variables(self, val):
        if isinstance(val, Environment):
            self.current_env = val
        elif isinstance(val, dict):
            self.global_env = Environment(initial=val)
            self.current_env = self.global_env

    def reset(self):
        self.shelf = get_standard_shelf(policy=self.security_policy, sandboxed=self.sandboxed, allowed_dir=self.allowed_dir)
        self.global_env = Environment(initial=self.shelf)
        self.global_env.update({'max': lambda *args: max(args[0]) if len(args) == 1 and hasattr(args[0], '__iter__') else max(*args), 'min': lambda *args: min(args[0]) if len(args) == 1 and hasattr(args[0], '__iter__') else min(*args), 'type': lambda x: type(x).__name__})
        self.current_env = self.global_env
        self.locked_variables.clear()
        self.functions.clear()
        self.molds.clear()
        self.output_buffer.clear()

    def execute(self, program_ast: Any):
        if not program_ast:
            return None
        self.active_file = getattr(program_ast, "file", self.active_file)
        statements = getattr(program_ast, "statements", [])
        for statement in statements:
            self._execute_statement(statement)

    def _execute_statement(self, stmt: Any):
        if stmt is None:
            return None

        self.step_counter += 1
        if self.timeout is not None and (self.step_counter & 63) == 0:
            if (time.time() - self.start_time) > self.timeout:
                raise RuntimeError(f"Execution timed out after {self.timeout}s", getattr(stmt, "line", 1), getattr(stmt, "column", 1), self.active_file)

        node_name = type(stmt).__name__

        if node_name == "ActDef":
            closure = FoxClosure(stmt, self.current_env, self)
            self.functions[stmt.name] = closure
            self.current_env.define(stmt.name, closure)
            return closure

        if node_name == "MoldDef":
            self.molds[stmt.name] = stmt
            return None

        if node_name == "EmitStmt":
            val = self._evaluate(stmt.value) if getattr(stmt, "value", None) else None
            raise EmitSignal(val)

        if node_name == "HaltStmt":
            raise HaltSignal()

        if node_name == "SkipStmt":
            raise SkipSignal()

        if node_name == "LockStatement":
            val = self._evaluate(stmt.expression)
            self.variables[stmt.name] = val
            self.locked_variables.add(stmt.name)
            return val

        if node_name == "ShiftStatement":
            return self._execute_statement(stmt.target_stmt)

        if node_name == "GuardStatement":
            cond = self._evaluate(stmt.condition)
            if not bool(cond):
                raise RuntimeError("Guard condition failed", stmt.line, stmt.column, self.active_file)
            return None

        if node_name == "TrapStatement":
            try:
                for s in stmt.try_body:
                    self._execute_statement(s)
            except (EmitSignal, HaltSignal, SkipSignal):
                raise
            except Exception:
                if stmt.catch_body:
                    for s in stmt.catch_body:
                        self._execute_statement(s)
            return None

        if node_name == "FuseStatement":
            try:
                mod_pack = self.module_manager.load_module(
                    stmt.module_name,
                    importing_file=self.active_file,
                    sandboxed=self.sandboxed,
                    allowed_dir=self.allowed_dir,
                    security_policy=self.security_policy,
                    line=getattr(stmt, "line", 1),
                    column=getattr(stmt, "column", 1)
                )
            except Exception as me:
                raise RuntimeError(str(me), getattr(stmt, "line", 1), getattr(stmt, "column", 1), self.active_file)

            raw_name = str(stmt.module_name).replace("\\", "/")
            base_name = os.path.splitext(os.path.basename(raw_name))[0]
            self.variables[base_name] = mod_pack
            return None

        if node_name == "CycleStatement":
            count = self._evaluate(stmt.count_expr)
            iterable = range(int(count)) if isinstance(count, (int, float)) else count
            for item in iterable:
                self.variables[stmt.var_name] = item
                try:
                    for s in stmt.body:
                        self._execute_statement(s)
                except HaltSignal:
                    break
                except SkipSignal:
                    continue
            return None

        if node_name == "PickStatement":
            condition = self._evaluate(stmt.condition)
            if bool(condition):
                for s in stmt.body:
                    self._execute_statement(s)
                return None
            
            for alt_cond, alt_body in getattr(stmt, "alts", []):
                if bool(self._evaluate(alt_cond)):
                    for s in alt_body:
                        self._execute_statement(s)
                    return None

            if stmt.otherwise_body:
                for s in stmt.otherwise_body:
                    self._execute_statement(s)
            return None

        # Continuous Heartbeat Pulse
        if node_name == "PulseStatement":
            last_time = time.time()
            try:
                while True:
                    current_time = time.time()
                    dt = round(current_time - last_time, 4)
                    if dt == 0:
                        dt = 0.001
                    last_time = current_time
                    self.variables[stmt.delta_var] = dt
                    try:
                        for s in stmt.body:
                            self._execute_statement(s)
                    except HaltSignal:
                        break
                    except SkipSignal:
                        continue
                    delay = self.variables.get('__pulse_rate__', 0.016)
                    time.sleep(max(0.001, float(delay)))
            except KeyboardInterrupt:
                pass
            return None

        if node_name == "SpinStatement":
            while bool(self._evaluate(stmt.condition)):
                try:
                    for s in stmt.body:
                        self._execute_statement(s)
                except HaltSignal:
                    break
                except SkipSignal:
                    continue
            return None

        if node_name == "AssignmentStatement":
            val = self._evaluate(stmt.expression)
            target = stmt.target
            target_type = type(target).__name__

            if target_type == "Identifier":
                if target.name in self.locked_variables:
                    raise RuntimeError(f"Cannot mutate locked variable '{target.name}'", stmt.line, stmt.column, self.active_file)
                self.variables[target.name] = val
                return val

            if target_type == "MemberAccess":
                obj = self._evaluate(target.obj)
                if isinstance(obj, FoxPack):
                    obj[target.member] = val
                    return val
                raise RuntimeError(f"Cannot set property '{target.member}' on type '{get_foxvc_type(obj)}'", stmt.line, stmt.column, self.active_file)

            if target_type == "IndexAccess":
                container = self._evaluate(target.target)
                idx = self._evaluate(target.index)
                if isinstance(container, list):
                    idx_int = int(idx)
                    if idx_int < 0:
                        idx_int = len(container) + idx_int
                    if 0 <= idx_int < len(container):
                        container[idx_int] = val
                        return val
                    raise RuntimeError(f"Index out of bounds: {idx_int}", stmt.line, stmt.column, self.active_file)
                if isinstance(container, FoxPack):
                    container[str(idx)] = val
                    return val
                raise RuntimeError(f"Cannot assign by index to type '{get_foxvc_type(container)}'", stmt.line, stmt.column, self.active_file)

            raise RuntimeError("Invalid assignment target", stmt.line, stmt.column, self.active_file)

        if node_name == "SayStatement":
            val = self._evaluate(stmt.expression)
            out_str = str(val) if val is not None else "blank"
            self.output_buffer.append(out_str)
            print(out_str)
            return None

        return self._evaluate(stmt)

    def _invoke_act(self, fn, evaluated_args, line=0, col=0):
        if len(evaluated_args) != len(fn.params):
            raise RuntimeError(f"Act '{fn.name}' expects {len(fn.params)} arguments, got {len(evaluated_args)}", line, col, self.active_file)

        prev_env = self.current_env
        parent_env = getattr(fn, "closure_env", None) or self.global_env
        call_env = Environment(parent=parent_env)
        for param, val in zip(fn.params, evaluated_args):
            call_env.define(param, val)

        self.current_env = call_env
        return_val = None
        try:
            for s in fn.body:
                self._execute_statement(s)
        except EmitSignal as sig:
            return_val = sig.value
        finally:
            self.current_env = prev_env
        return return_val

    def _evaluate(self, node: Any) -> Any:
        if node is None:
            return None

        node_type = type(node).__name__

        if node_type == "ActDef":
            closure = FoxClosure(node, self.current_env, self)
            if node.name:
                self.functions[node.name] = closure
                self.current_env.define(node.name, closure)
            return closure

        if node_type == "NumberLiteral":
            return node.value
        if node_type == "StringLiteral":
            return str(node.value)
        if node_type == "BooleanLiteral":
            return bool(node.value)
        if node_type == "BlankLiteral":
            return None

        if node_type == "ListLiteral":
            return [self._evaluate(elem) for elem in node.elements]

        if node_type == "IndexAccess":
            target = self._evaluate(node.target)
            idx = self._evaluate(node.index)
            if isinstance(target, (list, str)):
                if isinstance(idx, (int, float)):
                    idx_int = int(idx)
                    if idx_int < 0:
                        idx_int = len(target) + idx_int
                    if 0 <= idx_int < len(target):
                        return target[idx_int]
                    raise RuntimeError(f"Index out of bounds: {idx_int} (length {len(target)})", node.line, node.column, self.active_file)
                raise RuntimeError(f"Index must be a number, got '{get_foxvc_type(idx)}'", node.line, node.column, self.active_file)
            if isinstance(target, FoxPack):
                return target._data.get(str(idx))
            raise RuntimeError(f"Cannot index into type '{get_foxvc_type(target)}'", node.line, node.column, self.active_file)

        if node_type == "AskExpression":
            prompt = str(self._evaluate(node.prompt)) if getattr(node, "prompt", None) else ""
            if self.input_source is not None:
                try:
                    res = str(self.input_source(prompt))
                except Exception:
                    res = ""
            else:
                try:
                    res = input(prompt)
                except (EOFError, KeyboardInterrupt):
                    res = ""
            try:
                return float(res) if "." in res else int(res)
            except ValueError:
                return res

        if node_type == "PackLiteral":
            pack_dict = {}
            for k, expr in node.entries.items():
                pack_dict[k] = self._evaluate(expr)
            return FoxPack(pack_dict)

        if node_type == "MemberAccess":
            target = self._evaluate(node.obj)
            if isinstance(target, FoxPack):
                if node.member in target._data:
                    return target[node.member]
                raise RuntimeError(f"Pack has no property '{node.member}'", node.line, node.column, self.active_file)
            raise RuntimeError(f"Cannot access property on type '{get_foxvc_type(target)}'", node.line, node.column, self.active_file)

        if node_type == "Identifier":
            name = node.name
            if name in self.variables:
                val = self.variables[name]
                if isinstance(val, FoxClosure):
                    return val
                return val
            if name in self.functions:
                fn = self.functions[name]
                if isinstance(fn, FoxClosure):
                    return fn
                return lambda *args: self._invoke_act(fn, list(args), getattr(node, "line", 0), getattr(node, "column", 0))
            raise RuntimeError(f"Undefined variable '{name}'", getattr(node, "line", 0), getattr(node, "column", 0), self.active_file)

        if node_type == "CallExpression":
            evaluated_args = [self._evaluate(a) for a in node.arguments]
            
            # If function is an ASTNode (such as MemberAccess or expression)
            if not isinstance(node.function, str):
                callee = self._evaluate(node.function)
                if isinstance(callee, FoxClosure):
                    return self._invoke_act(callee, evaluated_args, getattr(node, "line", 0), getattr(node, "column", 0))
                if callable(callee):
                    try:
                        return callee(*evaluated_args)
                    except Exception as e:
                        raise RuntimeError(f"Call failed: {e}", getattr(node, "line", 0), getattr(node, "column", 0), self.active_file)
                raise RuntimeError(f"Expression is not callable (got {get_foxvc_type(callee)})", getattr(node, "line", 0), getattr(node, "column", 0), self.active_file)

            fn_name = node.function

            if fn_name in self.variables:
                val = self.variables[fn_name]
                if isinstance(val, FoxClosure):
                    return self._invoke_act(val, evaluated_args, getattr(node, "line", 0), getattr(node, "column", 0))
                if callable(val):
                    try:
                        return val(*evaluated_args)
                    except Exception as e:
                        raise RuntimeError(f"Shelf call '{fn_name}' failed: {e}", getattr(node, "line", 0), getattr(node, "column", 0), self.active_file)

            if fn_name in self.functions:
                fn = self.functions[fn_name]
                return self._invoke_act(fn, evaluated_args, getattr(node, "line", 0), getattr(node, "column", 0))

            if fn_name in self.molds:
                mold = self.molds[fn_name]
                inst_data = {}
                for k, expr in mold.fields.items():
                    inst_data[k] = self._evaluate(expr)
                return FoxPack(inst_data)

            if fn_name in self.variables and callable(self.variables[fn_name]):
                native_fn = self.variables[fn_name]
                try:
                    return native_fn(*evaluated_args)
                except Exception as e:
                    raise RuntimeError(f"Shelf call '{fn_name}' failed: {e}", getattr(node, "line", 0), getattr(node, "column", 0), self.active_file)

            if hasattr(self.current_env, "get"):
                env_fn = self.current_env.get(fn_name)
                if env_fn is not None and callable(env_fn):
                    return env_fn(*evaluated_args)

            raise RuntimeError(f"Undefined act or shelf function '{fn_name}'", getattr(node, "line", 0), getattr(node, "column", 0), self.active_file)

        if node_type == "BinaryOp":
            op = node.op
            if op == "also":
                left = self._evaluate(node.left)
                if not bool(left):
                    return False
                return bool(self._evaluate(node.right))
            if op == "either":
                left = self._evaluate(node.left)
                if bool(left):
                    return True
                return bool(self._evaluate(node.right))

            left = self._evaluate(node.left)
            right = self._evaluate(node.right)

            if op == "+":
                if isinstance(left, str) or isinstance(right, str):
                    def _fmt(val):
                        if isinstance(val, float) and val.is_integer():
                            return str(int(val))
                        return str(val) if val is not None else "blank"
                    return _fmt(left) + _fmt(right)
                if is_foxvc_number(left) and is_foxvc_number(right):
                    return left + right
                raise RuntimeError(f"Cannot add types '{get_foxvc_type(left)}' and '{get_foxvc_type(right)}'", node.line, node.column, self.active_file)

            if op == "-":
                return left - right
            if op == "*":
                return left * right
            if op == "/":
                if right == 0:
                    raise RuntimeError("Division by zero", node.line, node.column, self.active_file)
                return left / right
            if op == "%":
                return left % right

            if op == "==":
                return left == right
            if op == "!=":
                return left != right
            if op == "<":
                return left < right
            if op == "<=":
                return left <= right
            if op == ">":
                return left > right
            if op == ">=":
                return left >= right

            if op == "also":
                return bool(left and right)
            if op == "either":
                return bool(left or right)

        if node_type == "UnaryOp":
            operand = self._evaluate(node.operand)
            if node.op == "-":
                return -operand
            if node.op == "deny":
                return not bool(operand)

        raise RuntimeError(f"Cannot evaluate AST node '{node_type}'", getattr(node, "line", 0), getattr(node, "column", 0), self.active_file)
