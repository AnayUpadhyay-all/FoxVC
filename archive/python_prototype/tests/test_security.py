"""
Security and Execution Isolation Test Suite for FoxVC
Verifies the containment of untrusted code, filesystem boundaries,
process execution blocking, environment isolation, and Web Studio protections.
"""

import unittest
import os
import tempfile
import json
import io
from engine.shelf import SecurityPolicy, get_standard_shelf, fox_exec_cmd
from engine.runner import run_foxvc
from engine.c_vm import FoxCVM, Op
from studio.web_studio import FoxVCWebHandler, SANDBOX_WORKSPACE


class DummyRequest:
    def __init__(self, body_bytes: bytes):
        self._io = io.BytesIO(body_bytes)

    def read(self, n):
        return self._io.read(n)


class DummyWebHandler(FoxVCWebHandler):
    """Subclass of FoxVCWebHandler for headless unit testing without network sockets."""
    def __init__(self, method: str, path: str, headers: dict, body: bytes = b""):
        self.command = method
        self.path = path
        self.headers = headers
        self.rfile = io.BytesIO(body)
        self.wfile = io.BytesIO()
        self._response_code = 0
        self._response_headers = {}

    def send_response(self, code, message=None):
        self._response_code = code

    def send_header(self, keyword, value):
        self._response_headers[keyword.lower()] = value

    def end_headers(self):
        pass

    def send_error(self, code, message=None, explain=None):
        self._response_code = code


class TestSecurityContainment(unittest.TestCase):
    def setUp(self):
        self.temp_dir = tempfile.mkdtemp(prefix="foxvc_sec_test_")
        self.policy = SecurityPolicy(sandboxed=True, allowed_dir=self.temp_dir)
        self.shelf = get_standard_shelf(policy=self.policy)

    def tearDown(self):
        import shutil
        if os.path.exists(self.temp_dir):
            shutil.rmtree(self.temp_dir)

    # 1. Process Execution Disablement
    def test_exec_cmd_disabled_in_sandbox(self):
        cmd_fn = self.shelf["execCmd"]
        res = cmd_fn("echo PWNED")
        self.assertEqual(res["ok"], 0)
        self.assertEqual(res["exit_code"], -1)
        self.assertIn("PermissionDenied", res["stderr"])

    def test_exec_cmd_script_execution_contained(self):
        code = """
res = execCmd("whoami")
emit res.ok
"""
        result = run_foxvc(code, engine_mode="interp", as_result=True, sandboxed=True, allowed_dir=self.temp_dir)
        self.assertTrue(result.success)
        self.assertEqual(result.value, 0)

    # 2. Host Environment Isolation
    def test_env_isolation_in_sandbox(self):
        # Host environment must not be exposed
        list_env_fn = self.shelf["listEnv"]
        env_pack = list_env_fn()
        # In sandboxed mode, listEnv returns isolated_env which starts empty
        self.assertNotIn("PATH", env_pack._data)
        self.assertNotIn("HOME", env_pack._data)

        # Setting env in sandbox must not mutate host os.environ
        set_env_fn = self.shelf["setEnv"]
        set_env_fn("SANDBOX_KEY", "isolated_val")
        self.assertNotIn("SANDBOX_KEY", os.environ)

        get_env_fn = self.shelf["getEnv"]
        self.assertEqual(get_env_fn("SANDBOX_KEY"), "isolated_val")

    # 3. Filesystem Path Traversal Containment
    def test_filesystem_path_traversal_blocked(self):
        write_fn = self.shelf["writeFile"]
        read_fn = self.shelf["readFile"]

        # Attempt to escape sandbox directory via ../
        outside_path = os.path.join(self.temp_dir, "..", "escaped_file.txt")
        res_write = write_fn(outside_path, "malicious_content")
        self.assertEqual(res_write, 0, "Writing outside sandbox must return 0")
        self.assertFalse(os.path.exists(outside_path))

        # Attempt to read sensitive host file
        content = read_fn("/etc/passwd")
        self.assertEqual(content, "", "Reading outside sandbox must return empty string")

    def test_allowed_dir_operations_succeed(self):
        write_fn = self.shelf["writeFile"]
        read_fn = self.shelf["readFile"]

        # Valid file within sandbox succeeds
        safe_path = os.path.join(self.temp_dir, "test.txt")
        res_write = write_fn(safe_path, "safe_data")
        self.assertEqual(res_write, 1)

        data = read_fn(safe_path)
        self.assertEqual(data, "safe_data")

    def test_recursive_remove_dir_outside_sandbox_blocked(self):
        remove_dir_fn = self.shelf["removeDir"]

        # Attempt to remove root sandbox dir or parent
        res = remove_dir_fn(self.temp_dir)
        self.assertEqual(res, 0, "Removing sandbox root must be rejected")
        self.assertTrue(os.path.exists(self.temp_dir))

    # 4. Database Confinement
    def test_database_sandbox_confinement(self):
        db_open_fn = self.shelf["dbOpen"]

        # In-memory database allowed in sandbox
        db_mem = db_open_fn(":memory:")
        self.assertEqual(db_mem["ok"], 1)

        # Database outside sandbox rejected
        db_out = db_open_fn("/tmp/unauthorized.db")
        self.assertEqual(db_out["ok"], 0)
        self.assertIn("PermissionDenied", db_out["error"])

    # 5. HTTP Server Disablement in Sandbox
    def test_http_server_disabled_in_sandbox(self):
        server_fn = self.shelf["httpServer"]
        res = server_fn(8080)
        self.assertEqual(res["ok"], 0)
        self.assertIn("PermissionDenied", res["error"])

    # 6. Web Studio Origin & CORS Protections
    def test_web_studio_untrusted_origin_rejected(self):
        handler = DummyWebHandler(
            method="POST",
            path="/api/run",
            headers={
                "Origin": "http://evil-attacker.com",
                "Content-Length": "18"
            },
            body=b'{"code": "emit 42"}'
        )
        handler.do_POST()
        self.assertEqual(handler._response_code, 403)
        self.assertIn("Untrusted Origin", handler.wfile.getvalue().decode())

    def test_web_studio_trusted_origin_accepted(self):
        body = b'{"code": "emit 42"}'
        handler = DummyWebHandler(
            method="POST",
            path="/api/run",
            headers={
                "Origin": "http://127.0.0.1:8080",
                "Content-Length": str(len(body))
            },
            body=body
        )
        handler.do_POST()
        self.assertEqual(handler._response_code, 200)
        resp_data = json.loads(handler.wfile.getvalue().decode())
        self.assertTrue(resp_data["success"])
        self.assertEqual(resp_data["value"], "42")

    def test_web_studio_arbitrary_file_read_blocked(self):
        # Attempt to read source files or credentials via GET
        handler = DummyWebHandler(
            method="GET",
            path="/engine/shelf.py",
            headers={}
        )
        handler.do_GET()
        self.assertEqual(handler._response_code, 404)

        handler2 = DummyWebHandler(
            method="GET",
            path="/.git/config",
            headers={}
        )
        handler2.do_GET()
        self.assertEqual(handler2._response_code, 404)

    # 7. Web Studio Missing Origin Protection
    def test_web_studio_missing_origin_rejected(self):
        handler = DummyWebHandler(
            method="POST",
            path="/api/run",
            headers={
                "Content-Length": "18"
            },
            body=b'{"code": "emit 42"}'
        )
        handler.do_POST()
        self.assertEqual(handler._response_code, 403)
        self.assertIn("Missing or Untrusted Origin", handler.wfile.getvalue().decode())

    # 8. Execution Timeout Enforcement
    def test_execution_timeout_enforced(self):
        # Infinite spin loop must abort when timeout is set
        code = """
spin aye
    x = 1
"""
        res = run_foxvc(code, engine_mode="interp", timeout=0.3, as_result=True)
        self.assertFalse(res.success)
        self.assertIn("timed out", str(res.error).lower())

    # 9. Outbound Network Loopback Isolation in Sandbox
    def test_outbound_loopback_blocked_in_sandbox(self):
        get_fn = self.shelf["httpGet"]
        res = get_fn("http://127.0.0.1:8080/secret")
        self.assertEqual(res["ok"], 0)
        self.assertIn("PermissionDenied", res["error"])

    # 10. Symlink Path Traversal Prevention
    def test_symlink_path_traversal_blocked(self):
        outside_file = os.path.join(tempfile.gettempdir(), "outside_target.txt")
        with open(outside_file, "w") as f:
            f.write("SECRET_HOST_DATA")
        try:
            link_path = os.path.join(self.temp_dir, "symlink_escape.txt")
            os.symlink(outside_file, link_path)

            read_fn = self.shelf["readFile"]
            content = read_fn(link_path)
            self.assertEqual(content, "", "Reading symlink escaping sandbox must return empty string")
        finally:
            if os.path.exists(outside_file):
                os.remove(outside_file)

    # 11. Upload File Sandbox Confinement
    def test_save_uploaded_file_path_traversal_blocked(self):
        save_fn = self.shelf.get("saveUploadedFile")
        self.assertIsNotNone(save_fn)
        outside_dest = os.path.join(tempfile.gettempdir(), "hacked_file.txt")
        if os.path.exists(outside_dest):
            os.remove(outside_dest)

        dummy_file = {"bytes": b"MALICIOUS_PAYLOAD"}
        res = save_fn(dummy_file, outside_dest)
        self.assertEqual(res, 0, "Saving uploaded file outside sandbox must be rejected")
        self.assertFalse(os.path.exists(outside_dest), "File must not be written outside sandbox")

        # Valid write inside sandbox succeeds
        inside_dest = os.path.join(self.temp_dir, "valid_upload.txt")
        res_valid = save_fn(dummy_file, inside_dest)
        self.assertEqual(res_valid, 1)
        self.assertTrue(os.path.exists(inside_dest))

    # 12. SQLite ATTACH Bypasses Blocked
    def test_database_attach_syntax_variants_blocked(self):
        db_open_fn = self.shelf["dbOpen"]
        db = db_open_fn(":memory:")
        self.assertEqual(db["ok"], 1)

        db_exec_fn = self.shelf["dbExecute"]
        # Standard ATTACH DATABASE
        res1 = db_exec_fn(db, "ATTACH DATABASE ':memory:' AS test1")
        self.assertEqual(res1["ok"], 0)
        self.assertIn("PermissionDenied", res1["error"])

        # Omitted DATABASE keyword: ATTACH '...' AS ...
        res2 = db_exec_fn(db, "ATTACH ':memory:' AS test2")
        self.assertEqual(res2["ok"], 0)
        self.assertIn("PermissionDenied", res2["error"])

    # 13. SQLite ATTACH in dbQuery Blocked
    def test_database_query_attach_blocked(self):
        db_open_fn = self.shelf["dbOpen"]
        db = db_open_fn(":memory:")
        db_query_fn = self.shelf["dbQuery"]
        res = db_query_fn(db, "ATTACH ':memory:' AS test3")
        self.assertEqual(res, [], "ATTACH inside dbQuery must return empty result without executing")

    # 14. Network Client file:// Scheme Blocked
    def test_http_get_file_scheme_blocked(self):
        get_fn = self.shelf["httpGet"]
        res = get_fn("file:///etc/passwd")
        self.assertEqual(res["ok"], 0)
        self.assertIn("PermissionDenied", res["error"])

    # 15. Native C VM Out-of-Bounds Register Safety
    def test_native_vm_out_of_bounds_register_contained(self):
        cvm = FoxCVM()
        # Flat Bytecode: Op 1 (LOAD_CONST), reg=9999 (invalid), const_idx=0, Op 22 (EMIT), src_reg=0
        # Previously caused immediate out-of-bounds write on the C stack
        bytecode = [1, 9999, 0, 22, 0]
        constants = [42.0]
        # Must execute or reject safely without crashing the process
        res = cvm.run_flat(bytecode, constants, [])
        self.assertIsInstance(res, (int, float))

    # 16. Native C VM Pack Allocation Overflow & Bounds Protection
    def test_native_vm_pack_allocation_overflow_defended(self):
        cvm = FoxCVM()
        # Extremely large capacity or negative capacity must be rejected cleanly
        pid_neg = cvm.lib.allocate_pack(-10)
        self.assertEqual(pid_neg, -1)
        pid_huge = cvm.lib.allocate_pack(2000000000)
        self.assertEqual(pid_huge, -1)

    # 17. Shell Command Injection Defended
    def test_exec_cmd_shell_injection_defended(self):
        from engine.shelves.system import fox_exec_cmd
        # Previously `echo safe; id` would execute both echo and id via shell=True
        # With shell=False, ';' is treated as a literal argument to echo
        res = fox_exec_cmd("echo 'hello; world'")
        self.assertEqual(res["ok"], 1)
        self.assertEqual(res["stdout"].strip(), "hello; world")

    # 18. Raw Socket Sandbox Isolation Defended
    def test_socket_shelf_sandbox_containment(self):
        from engine.shelves.socket import get_socket_shelf
        sandboxed_shelf = get_socket_shelf(policy=self.policy)
        tcp_res = sandboxed_shelf["tcpSend"]("127.0.0.1", 8080, "test")
        self.assertIn("PermissionDenied", tcp_res)
        udp_res = sandboxed_shelf["udpSend"]("127.0.0.1", 8080, "test")
        self.assertEqual(udp_res, 0)


if __name__ == '__main__':
    unittest.main()
