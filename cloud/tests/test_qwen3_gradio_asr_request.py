import json
import sys
import tempfile
import threading
import unittest
from http.server import BaseHTTPRequestHandler, ThreadingHTTPServer
from pathlib import Path

ROOT = Path(__file__).resolve().parents[1]
sys.path.insert(0, str(ROOT))

from clients.agent_client.resolver import ResourceEndpoint
from clients.asr_client.requests import qwen3_gradio_request


class Qwen3GradioAsrHttpHandler(BaseHTTPRequestHandler):
    received_upload = None
    received_payload = None
    upload_status = 200

    def do_POST(self):
        length = int(self.headers["Content-Length"])
        body = self.rfile.read(length)
        if self.path == "/gradio_api/upload":
            Qwen3GradioAsrHttpHandler.received_upload = body
            if Qwen3GradioAsrHttpHandler.upload_status != 200:
                self.send_response(Qwen3GradioAsrHttpHandler.upload_status)
                self.end_headers()
                self.wfile.write(b"upload failed")
                return
            self._write_json(["/tmp/gradio/audio.wav"])
            return

        Qwen3GradioAsrHttpHandler.received_payload = json.loads(body.decode("utf-8"))
        self._write_json({"data": ["hello from qwen demo", "English"], "duration": 1.25})

    def _write_json(self, value):
        body = json.dumps(value, ensure_ascii=False).encode("utf-8")
        self.send_response(200)
        self.send_header("Content-Type", "application/json")
        self.send_header("Content-Length", str(len(body)))
        self.end_headers()
        self.wfile.write(body)

    def log_message(self, format, *args):
        return


class Qwen3GradioAsrRequestTest(unittest.TestCase):
    def setUp(self):
        Qwen3GradioAsrHttpHandler.received_upload = None
        Qwen3GradioAsrHttpHandler.received_payload = None
        Qwen3GradioAsrHttpHandler.upload_status = 200
        self.server = ThreadingHTTPServer(("127.0.0.1", 0), Qwen3GradioAsrHttpHandler)
        self.thread = threading.Thread(target=self.server.serve_forever, daemon=True)
        self.thread.start()
        tmp = tempfile.NamedTemporaryFile("wb", delete=False, suffix=".wav")
        with tmp:
            tmp.write(b"RIFF\x24\x00\x00\x00WAVEfmt ")
        self.audio_path = Path(tmp.name)

    def tearDown(self):
        self.server.shutdown()
        self.thread.join(timeout=2)
        self.server.server_close()
        self.audio_path.unlink(missing_ok=True)

    def endpoint(self):
        host, port = self.server.server_address
        return ResourceEndpoint(
            "asr",
            "qwen3-asr-demo",
            f"http://{host}:{port}",
            5000,
            None,
            "http",
            "qwen3-asr-demo",
            {
                "api_format": "qwen3_gradio",
                "upload_path": "/gradio_api/upload",
                "run_path": "/gradio_api/run/asr_inference",
                "default_language": "auto",
            },
        )

    def test_uploads_local_audio_and_runs_gradio_inference(self):
        result = qwen3_gradio_request.Qwen3GradioRequest().run(self.endpoint(), {
            "audio_ref": str(self.audio_path),
            "timeout_ms": 5000,
        })

        self.assertEqual(result.status, "completed")
        self.assertEqual(result.text, "hello from qwen demo")
        self.assertEqual(result.language, "English")
        self.assertEqual(result.duration_ms, 1250)
        self.assertTrue(result.logs_ref.startswith("qwen3-gradio:asrtest"))
        self.assertIn(b'name="files"', Qwen3GradioAsrHttpHandler.received_upload)
        payload = Qwen3GradioAsrHttpHandler.received_payload
        self.assertEqual(payload["data"][0]["path"], "/tmp/gradio/audio.wav")
        self.assertEqual(payload["data"][0]["orig_name"], self.audio_path.name)
        self.assertEqual(payload["data"][0]["meta"], {"_type": "gradio.FileData"})
        self.assertEqual(payload["data"][2], "auto")
        self.assertEqual(payload["dataType"], ["file", "textbox", "dropdown", "checkbox"])

    def test_forwards_requested_language(self):
        qwen3_gradio_request.Qwen3GradioRequest().run(self.endpoint(), {
            "audio_ref": f"file://{self.audio_path}",
            "language": "zh",
            "timeout_ms": 5000,
        })

        self.assertEqual(Qwen3GradioAsrHttpHandler.received_payload["data"][2], "zh")

    def test_upload_failure_raises_clear_error(self):
        Qwen3GradioAsrHttpHandler.upload_status = 500

        with self.assertRaisesRegex(RuntimeError, "Qwen3 Gradio ASR upload failed"):
            qwen3_gradio_request.Qwen3GradioRequest().run(self.endpoint(), {
                "audio_ref": str(self.audio_path),
                "timeout_ms": 5000,
            })


if __name__ == "__main__":
    unittest.main()
