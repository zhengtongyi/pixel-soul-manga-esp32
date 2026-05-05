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
from clients.asr_client.requests import gradio_asr_request


class GradioAsrHttpHandler(BaseHTTPRequestHandler):
    received_upload = None
    received_payload = None
    upload_status = 200
    response_data = ["hello from gradio asr"]

    def do_POST(self):
        length = int(self.headers["Content-Length"])
        body = self.rfile.read(length)
        if self.path == "/gradio_api/upload":
            GradioAsrHttpHandler.received_upload = body
            if GradioAsrHttpHandler.upload_status != 200:
                self.send_response(GradioAsrHttpHandler.upload_status)
                self.end_headers()
                self.wfile.write(b"upload failed")
                return
            self._write_json(["/tmp/gradio/audio.wav"])
            return

        GradioAsrHttpHandler.received_payload = json.loads(body.decode("utf-8"))
        self._write_json({"data": GradioAsrHttpHandler.response_data, "duration": 0.75})

    def _write_json(self, value):
        body = json.dumps(value, ensure_ascii=False).encode("utf-8")
        self.send_response(200)
        self.send_header("Content-Type", "application/json")
        self.send_header("Content-Length", str(len(body)))
        self.end_headers()
        self.wfile.write(body)

    def log_message(self, format, *args):
        return


class GradioAsrRequestTest(unittest.TestCase):
    def setUp(self):
        GradioAsrHttpHandler.received_upload = None
        GradioAsrHttpHandler.received_payload = None
        GradioAsrHttpHandler.upload_status = 200
        GradioAsrHttpHandler.response_data = ["hello from gradio asr"]
        self.server = ThreadingHTTPServer(("127.0.0.1", 0), GradioAsrHttpHandler)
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

    def endpoint(self, options):
        host, port = self.server.server_address
        return ResourceEndpoint(
            "asr",
            "gradio-asr-demo",
            f"http://{host}:{port}",
            5000,
            None,
            "http",
            options.pop("model", None),
            options,
        )

    def test_calls_funaudio_gradio_shape(self):
        GradioAsrHttpHandler.response_data = ["fun audio text", '[{"text":"fun audio text"}]']
        endpoint = self.endpoint({
            "api_format": "gradio_asr",
            "upload_path": "/gradio_api/upload",
            "run_path": "/gradio_api/run/asr_inference",
            "data_spec": [
                {"kind": "file"},
                {"kind": "metadata", "key": "hotword", "default": ""},
            ],
            "data_type": ["file", "textbox"],
            "timestamp_index": 1,
        })

        result = gradio_asr_request.GradioAsrRequest().run(endpoint, {
            "audio_ref": str(self.audio_path),
            "timeout_ms": 5000,
            "metadata": {"hotword": "像素灵魂"},
        })

        self.assertEqual(result.status, "completed")
        self.assertEqual(result.text, "fun audio text")
        self.assertEqual(result.duration_ms, 750)
        self.assertEqual(result.segments, [{"text": "fun audio text"}])
        self.assertTrue(result.logs_ref.startswith("gradio-asr:asr"))
        self.assertIn(b'name="files"', GradioAsrHttpHandler.received_upload)
        payload = GradioAsrHttpHandler.received_payload
        self.assertEqual(payload["data"][0]["path"], "/tmp/gradio/audio.wav")
        self.assertEqual(payload["data"][1], "像素灵魂")
        self.assertEqual(payload["dataType"], ["file", "textbox"])

    def test_calls_model_dispatch_shape(self):
        endpoint = self.endpoint({
            "model": "Fun-ASR-Nano",
            "api_format": "gradio_asr",
            "run_path": "/gradio_api/run/dispatch_asr_transcription",
            "data_spec": [
                {"kind": "file"},
                {"kind": "model", "default": "Fun-ASR-Nano"},
            ],
            "data_type": ["file", "dropdown"],
        })

        result = gradio_asr_request.GradioAsrRequest().run(endpoint, {
            "audio_ref": f"file://{self.audio_path}",
            "timeout_ms": 5000,
        })

        self.assertEqual(result.text, "hello from gradio asr")
        self.assertEqual(GradioAsrHttpHandler.received_payload["data"][1], "Fun-ASR-Nano")
        self.assertEqual(GradioAsrHttpHandler.received_payload["dataType"], ["file", "dropdown"])

    def test_upload_failure_raises_clear_error(self):
        GradioAsrHttpHandler.upload_status = 500

        with self.assertRaisesRegex(RuntimeError, "Gradio ASR upload failed"):
            gradio_asr_request.GradioAsrRequest().run(self.endpoint({"api_format": "gradio_asr"}), {
                "audio_ref": str(self.audio_path),
                "timeout_ms": 5000,
            })


if __name__ == "__main__":
    unittest.main()
