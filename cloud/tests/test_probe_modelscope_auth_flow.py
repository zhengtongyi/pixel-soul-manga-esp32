import json
import sys
import tempfile
import threading
import unittest
from http.server import BaseHTTPRequestHandler, ThreadingHTTPServer
from pathlib import Path
from unittest.mock import Mock, patch

ROOT = Path(__file__).resolve().parents[1]
sys.path.insert(0, str(ROOT))

from tools.modelscope.probe_modelscope_auth_flow import COOKIE_JSON_PREFIX, analyze_har, capture_browser_cookies, probe_flow, write_cookie_env


class ModelScopeProbeHandler(BaseHTTPRequestHandler):
    def do_GET(self):
        if self.path == "/api/v1/users/login/info":
            self.send_response(200)
            self.send_header("Content-Type", "application/json")
            self.send_header("Set-Cookie", "csrf_token=secret-csrf; Path=/; HttpOnly")
            self.end_headers()
            self.wfile.write(json.dumps({"Code": 200, "Success": True, "Data": {"login": False}}).encode())
            return
        if self.path == "/api/v1/muse/predict/unauth/defaultTemplateV2":
            self.send_response(200)
            self.send_header("Content-Type", "application/json")
            self.end_headers()
            self.wfile.write(json.dumps({"Code": 200, "Success": True}).encode())
            return
        if self.path == "/api/v1/users/messages/summary":
            self.send_response(401)
            self.send_header("Content-Type", "application/json")
            self.end_headers()
            self.wfile.write(json.dumps({"Code": 401, "Success": False, "Message": "login required"}).encode())
            return
        self.send_response(404)
        self.end_headers()

    def log_message(self, format, *args):
        return


class ModelScopeAuthFlowProbeTest(unittest.TestCase):
    def setUp(self):
        self.server = ThreadingHTTPServer(("127.0.0.1", 0), ModelScopeProbeHandler)
        self.thread = threading.Thread(target=self.server.serve_forever, daemon=True)
        self.thread.start()

    def tearDown(self):
        self.server.shutdown()
        self.thread.join(timeout=2)
        self.server.server_close()

    def test_probe_flow_reports_cookie_names_without_values(self):
        host, port = self.server.server_address

        result = probe_flow(f"http://{host}:{port}", [
            "/api/v1/users/login/info",
            "/api/v1/muse/predict/unauth/defaultTemplateV2",
            "/api/v1/users/messages/summary",
        ], timeout=5)

        encoded = json.dumps(result, ensure_ascii=False)
        self.assertIn("csrf_token", encoded)
        self.assertNotIn("secret-csrf", encoded)
        self.assertTrue(result["assessment"]["has_csrf_initialization"])
        self.assertEqual(result["assessment"]["user_endpoint_status"], 401)

    def test_analyze_har_reports_endpoint_and_cookie_names_only(self):
        har = {
            "log": {
                "entries": [
                    {
                        "request": {"method": "GET", "url": "https://www.modelscope.cn/api/v1/users/login/info"},
                        "response": {"headers": [{"name": "Set-Cookie", "value": "csrf_token=secret-value; Path=/"}]},
                    }
                ]
            }
        }
        with tempfile.NamedTemporaryFile("w", delete=False, encoding="utf-8") as tmp:
            json.dump(har, tmp)
            path = Path(tmp.name)
        try:
            result = analyze_har(path, "https://www.modelscope.cn")
        finally:
            path.unlink(missing_ok=True)

        encoded = json.dumps(result, ensure_ascii=False)
        self.assertEqual(result["set_cookie_names"], ["csrf_token"])
        self.assertEqual(result["api_endpoints"], [{"method": "GET", "path": "/api/v1/users/login/info"}])
        self.assertNotIn("secret-value", encoded)

    def test_capture_browser_cookies_filters_domain(self):
        stdout = COOKIE_JSON_PREFIX + json.dumps([
            {"name": "m_session_id", "value": "session-secret", "domain": ".modelscope.cn", "path": "/"},
            {"name": "cna", "value": "static-secret", "domain": ".alicdn.com", "path": "/"},
        ])

        with patch("tools.modelscope.probe_modelscope_auth_flow.subprocess.run", return_value=Mock(stdout=stdout)):
            cookies = capture_browser_cookies("https://www.modelscope.cn/", "www.modelscope.cn")

        self.assertEqual(cookies, [{"name": "m_session_id", "value": "session-secret", "domain": ".modelscope.cn", "path": "/"}])

    def test_write_cookie_env_writes_local_env_file(self):
        with tempfile.TemporaryDirectory() as tmp:
            path = Path(tmp) / "modelscope_cookie.env"
            write_cookie_env(path, "MODELSCOPE_COOKIE", [{"name": "m_session_id", "value": "session-secret"}])

            self.assertEqual(path.read_text(encoding="utf-8"), "MODELSCOPE_COOKIE=m_session_id=session-secret\n")


if __name__ == "__main__":
    unittest.main()
