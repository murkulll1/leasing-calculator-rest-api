#!/usr/bin/env python3
"""Integration tests for the Leasing Calculator REST API (Python stdlib only)."""
import json
import os
import socket
import subprocess
import sys
import tempfile
import time
import unittest
import urllib.error
import urllib.request
import uuid
from pathlib import Path


class ApiIntegrationTests(unittest.TestCase):
    @classmethod
    def setUpClass(cls):
        binary = os.environ.get("LEASING_API_BINARY")
        if not binary:
            if len(sys.argv) < 2:
                raise RuntimeError("Usage: test_api.py /path/to/leasing_api")
            binary = sys.argv[1]
        cls.binary = str(Path(binary).resolve())
        cls.temp_dir = tempfile.TemporaryDirectory(prefix="leasing_api_tests_")
        cls.db_path = str(Path(cls.temp_dir.name) / "test.db")
        with socket.socket() as sock:
            sock.bind(("127.0.0.1", 0))
            cls.port = sock.getsockname()[1]
        cls.base = f"http://127.0.0.1:{cls.port}"
        env = os.environ.copy()
        env.update({
            "PORT": str(cls.port),
            "LEASE_DB_PATH": cls.db_path,
            "LEASE_ADMIN_USER": "admin_test",
            "LEASE_ADMIN_PASSWORD": "Admin_Test_123!",
        })
        cls.process = subprocess.Popen(
            [cls.binary], stdout=subprocess.PIPE, stderr=subprocess.PIPE,
            text=True, env=env
        )
        for _ in range(100):
            if cls.process.poll() is not None:
                stdout, stderr = cls.process.communicate()
                raise RuntimeError(f"API failed to start.\nSTDOUT:\n{stdout}\nSTDERR:\n{stderr}")
            try:
                status, _ = cls.call("GET", "/api/health")
                if status == 200:
                    break
            except Exception:
                time.sleep(0.1)
        else:
            cls.stop_server()
            raise RuntimeError("API did not become ready in time")

        cls.username = "tester_" + uuid.uuid4().hex[:8]
        status, body = cls.call("POST", "/api/register", {
            "username": cls.username, "password": "User_Test_123!"
        })
        if status != 201:
            raise RuntimeError(f"Test user registration failed: {status} {body}")
        status, body = cls.call("POST", "/api/login", {
            "username": cls.username, "password": "User_Test_123!"
        })
        if status != 200:
            raise RuntimeError(f"Test user login failed: {status} {body}")
        cls.user_token = body["token"]
        status, body = cls.call("POST", "/api/login", {
            "username": "admin_test", "password": "Admin_Test_123!"
        })
        if status != 200:
            raise RuntimeError(f"Admin login failed: {status} {body}")
        cls.admin_token = body["token"]

    @classmethod
    def tearDownClass(cls):
        cls.stop_server()
        cls.temp_dir.cleanup()

    @classmethod
    def stop_server(cls):
        process = getattr(cls, "process", None)
        if process and process.poll() is None:
            process.terminate()
            try:
                process.wait(timeout=5)
            except subprocess.TimeoutExpired:
                process.kill()
                process.wait(timeout=5)

    @classmethod
    def call(cls, method, path, data=None, token=None, raw=None):
        url = cls.base + path
        payload = raw if raw is not None else (json.dumps(data).encode("utf-8") if data is not None else None)
        headers = {}
        if payload is not None:
            headers["Content-Type"] = "application/json"
        if token:
            headers["Authorization"] = "Bearer " + token
        request = urllib.request.Request(url, data=payload, headers=headers, method=method)
        try:
            with urllib.request.urlopen(request, timeout=5) as response:
                body = response.read().decode("utf-8")
                return response.status, json.loads(body) if body else {}
        except urllib.error.HTTPError as error:
            body = error.read().decode("utf-8")
            return error.code, json.loads(body) if body else {}

    def test_01_health_is_public(self):
        status, body = self.call("GET", "/api/health")
        self.assertEqual(status, 200)
        self.assertTrue(body["ok"])

    def test_02_register_new_user(self):
        username = "new_" + uuid.uuid4().hex[:8]
        status, body = self.call("POST", "/api/register", {"username": username, "password": "Password_123!"})
        self.assertEqual(status, 201)
        self.assertEqual(body["user"]["role"], "user")

    def test_03_duplicate_registration_conflict(self):
        status, _ = self.call("POST", "/api/register", {"username": self.username, "password": "Password_123!"})
        self.assertEqual(status, 409)

    def test_04_client_cannot_assign_admin_role(self):
        status, _ = self.call("POST", "/api/register", {"username": "role_test", "password": "Password_123!", "role": "admin"})
        self.assertEqual(status, 400)

    def test_05_invalid_username_is_rejected(self):
        status, _ = self.call("POST", "/api/register", {"username": "ab!", "password": "Password_123!"})
        self.assertEqual(status, 400)

    def test_06_short_password_is_rejected(self):
        status, _ = self.call("POST", "/api/register", {"username": "short_pass", "password": "123"})
        self.assertEqual(status, 400)

    def test_07_wrong_password_is_unauthorized(self):
        status, _ = self.call("POST", "/api/login", {"username": self.username, "password": "wrong_password"})
        self.assertEqual(status, 401)

    def test_08_unknown_user_login_is_unauthorized(self):
        status, _ = self.call("POST", "/api/login", {"username": "missing_user", "password": "Password_123!"})
        self.assertEqual(status, 401)

    def test_09_direct_calculation_control_example(self):
        data = {"property_price": 3600000, "advance_percent": 20, "annual_rate": 12, "term_months": 36, "commission": 15000}
        status, body = self.call("POST", "/api/calculate/direct", data, self.user_token)
        self.assertEqual(status, 200)
        self.assertAlmostEqual(body["result"]["monthly_payment"], 95657.21, places=2)
        self.assertAlmostEqual(body["result"]["total_payments"], 4178659.64, places=2)

    def test_10_direct_requires_authorization(self):
        status, _ = self.call("POST", "/api/calculate/direct", {"property_price": 1})
        self.assertEqual(status, 401)

    def test_11_negative_property_price_is_rejected(self):
        data = {"property_price": -1, "advance_percent": 20, "annual_rate": 12, "term_months": 36, "commission": 0}
        status, _ = self.call("POST", "/api/calculate/direct", data, self.user_token)
        self.assertEqual(status, 400)

    def test_12_advance_above_limit_is_rejected(self):
        data = {"property_price": 100000, "advance_percent": 91, "annual_rate": 12, "term_months": 36, "commission": 0}
        status, _ = self.call("POST", "/api/calculate/direct", data, self.user_token)
        self.assertEqual(status, 400)

    def test_13_rate_above_limit_is_rejected(self):
        data = {"property_price": 100000, "advance_percent": 20, "annual_rate": 101, "term_months": 36, "commission": 0}
        status, _ = self.call("POST", "/api/calculate/direct", data, self.user_token)
        self.assertEqual(status, 400)

    def test_14_zero_term_is_rejected(self):
        data = {"property_price": 100000, "advance_percent": 20, "annual_rate": 12, "term_months": 0, "commission": 0}
        status, _ = self.call("POST", "/api/calculate/direct", data, self.user_token)
        self.assertEqual(status, 400)

    def test_15_fractional_term_is_rejected(self):
        data = {"property_price": 100000, "advance_percent": 20, "annual_rate": 12, "term_months": 12.5, "commission": 0}
        status, _ = self.call("POST", "/api/calculate/direct", data, self.user_token)
        self.assertEqual(status, 400)

    def test_16_negative_commission_is_rejected(self):
        data = {"property_price": 100000, "advance_percent": 20, "annual_rate": 12, "term_months": 12, "commission": -1}
        status, _ = self.call("POST", "/api/calculate/direct", data, self.user_token)
        self.assertEqual(status, 400)

    def test_17_missing_field_is_rejected(self):
        data = {"property_price": 100000, "advance_percent": 20, "annual_rate": 12, "term_months": 12}
        status, _ = self.call("POST", "/api/calculate/direct", data, self.user_token)
        self.assertEqual(status, 400)

    def test_18_malformed_json_is_rejected(self):
        status, _ = self.call("POST", "/api/calculate/direct", token=self.user_token, raw=b"{invalid json")
        self.assertEqual(status, 400)

    def test_19_inverse_calculation_control_example(self):
        data = {"max_monthly_payment": 95000, "advance_percent": 20, "annual_rate": 12, "term_months": 36, "commission": 15000}
        status, body = self.call("POST", "/api/calculate/inverse", data, self.user_token)
        self.assertEqual(status, 200)
        self.assertAlmostEqual(body["result"]["property_price"], 3575266.22, places=2)
        self.assertAlmostEqual(body["result"]["monthly_payment"], 95000.0, places=2)

    def test_20_zero_rate_direct_calculation(self):
        data = {"property_price": 1200000, "advance_percent": 25, "annual_rate": 0, "term_months": 24, "commission": 0}
        status, body = self.call("POST", "/api/calculate/direct", data, self.user_token)
        self.assertEqual(status, 200)
        self.assertAlmostEqual(body["result"]["monthly_payment"], 37500.0, places=2)

    def test_21_zero_rate_inverse_calculation(self):
        data = {"max_monthly_payment": 50000, "advance_percent": 30, "annual_rate": 0, "term_months": 24, "commission": 5000}
        status, body = self.call("POST", "/api/calculate/inverse", data, self.user_token)
        self.assertEqual(status, 200)
        self.assertAlmostEqual(body["result"]["property_price"], 1714285.7142857143, places=2)

    def test_22_history_contains_user_calculations(self):
        status, body = self.call("GET", "/api/history", token=self.user_token)
        self.assertEqual(status, 200)
        self.assertGreaterEqual(len(body["items"]), 4)

    def test_23_history_requires_authorization(self):
        status, _ = self.call("GET", "/api/history")
        self.assertEqual(status, 401)

    def test_24_user_cannot_access_admin_endpoint(self):
        status, _ = self.call("GET", "/api/admin/users", token=self.user_token)
        self.assertEqual(status, 403)

    def test_25_admin_can_list_users(self):
        status, body = self.call("GET", "/api/admin/users", token=self.admin_token)
        self.assertEqual(status, 200)
        self.assertTrue(any(item["username"] == self.username for item in body["items"]))

    def test_26_wrong_method_is_rejected(self):
        status, _ = self.call("POST", "/api/health")
        self.assertEqual(status, 405)

    def test_27_unknown_endpoint_returns_404(self):
        status, _ = self.call("GET", "/api/not-found", token=self.user_token)
        self.assertEqual(status, 404)

    def test_99_logout_revokes_token(self):
        status, _ = self.call("POST", "/api/logout", token=self.user_token)
        self.assertEqual(status, 200)
        status, _ = self.call("GET", "/api/history", token=self.user_token)
        self.assertEqual(status, 401)


    def test_29_term_one_month_boundary(self):
        data = {"property_price": 100000, "advance_percent": 0, "annual_rate": 12, "term_months": 1, "commission": 0}
        status, body = self.call("POST", "/api/calculate/direct", data, self.user_token)
        self.assertEqual(status, 200)
        self.assertAlmostEqual(body["result"]["monthly_payment"], 101000.0, places=2)

    def test_30_term_six_hundred_months_boundary(self):
        data = {"property_price": 100000, "advance_percent": 90, "annual_rate": 100, "term_months": 600, "commission": 0}
        status, body = self.call("POST", "/api/calculate/direct", data, self.user_token)
        self.assertEqual(status, 200)
        self.assertEqual(len(body["result"]["payment_schedule"]), 600)

    def test_31_money_upper_boundary(self):
        data = {"property_price": 1000000000000, "advance_percent": 90, "annual_rate": 0, "term_months": 600, "commission": 1000000000000}
        status, body = self.call("POST", "/api/calculate/direct", data, self.user_token)
        self.assertEqual(status, 200)
        self.assertTrue(body["result"]["total_payments"] > 0)

    def test_32_money_above_upper_boundary_is_rejected(self):
        data = {"property_price": 1000000000001, "advance_percent": 20, "annual_rate": 12, "term_months": 36, "commission": 0}
        status, _ = self.call("POST", "/api/calculate/direct", data, self.user_token)
        self.assertEqual(status, 400)

    def test_33_user_history_is_isolated(self):
        other_name = "other_" + uuid.uuid4().hex[:8]
        status, _ = self.call("POST", "/api/register", {"username": other_name, "password": "Other_Test_123!"})
        self.assertEqual(status, 201)
        status, login = self.call("POST", "/api/login", {"username": other_name, "password": "Other_Test_123!"})
        self.assertEqual(status, 200)
        status, history = self.call("GET", "/api/history", token=login["token"])
        self.assertEqual(status, 200)
        self.assertEqual(len(history["items"]), 0)


if __name__ == "__main__":
    if len(sys.argv) > 1 and not sys.argv[1].startswith("-"):
        os.environ["LEASING_API_BINARY"] = sys.argv.pop(1)
    unittest.main(verbosity=2)
