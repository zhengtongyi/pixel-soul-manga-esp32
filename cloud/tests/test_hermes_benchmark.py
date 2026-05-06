import json
import sys
import tempfile
import unittest
from pathlib import Path

ROOT = Path(__file__).resolve().parents[1]
sys.path.insert(0, str(ROOT))

from clients.agent_client.benchmark import (
    case_weather_env,
    capture_gateway_trace,
    extract_json_object,
    filter_cases,
    hermes_resource_ids,
    metric_summary,
    percentile,
    render_summary_markdown,
    score_response,
    summarize_records,
    select_suites,
    ttft_variability,
)
from clients.agent_client import ResourceResolver


class HermesBenchmarkTest(unittest.TestCase):
    def test_percentile_uses_linear_interpolation(self):
        self.assertEqual(percentile([], 95), None)
        self.assertEqual(percentile([10], 95), 10)
        self.assertEqual(percentile([100, 200, 300, 400], 50), 250)
        self.assertEqual(percentile([100, 200, 300, 400], 95), 385)

    def test_ttft_variability_metrics(self):
        metrics = ttft_variability([1000, 1000, 2000, 4000])

        self.assertAlmostEqual(metrics["p95_p50_ratio"], 3.7 / 1.5, places=3)
        self.assertAlmostEqual(metrics["tail_spread"], (3700 - 1500) / 1500, places=3)
        self.assertEqual(metrics["slo_violation_rate"], 0.25)

    def test_scores_exact_json_and_weather_cases(self):
        exact = {"scoring": "exact", "expected_exact": "ok"}
        self.assertEqual(score_response(exact, "ok")["success_score"], 3)
        self.assertEqual(score_response(exact, "ok.")["success_score"], 0)

        json_case = {"scoring": "json", "required_json_keys": ["action", "value"]}
        self.assertEqual(score_response(json_case, '{"action":"set","value":"happy"}')["success_score"], 3)
        self.assertEqual(score_response(json_case, "action=set")["success_score"], 0)

        weather_case = {
            "scoring": "weather",
            "required_prefix": "weather-ok:",
            "weather_baseline": {
                "daily": [
                    {},
                    {"summary": "overcast", "temperature_max_c": 28.2, "temperature_min_c": 16.3},
                ]
            },
            "weather_day_index": 1,
        }
        scored = score_response(weather_case, "weather-ok: Shanghai will be overcast, around 16 to 28 C.")
        self.assertEqual(scored["success_score"], 3)
        self.assertTrue(scored["tool_result_used"])

    def test_extract_json_object_accepts_wrapped_json(self):
        self.assertEqual(extract_json_object('{"action":"set"}'), {"action": "set"})
        self.assertEqual(extract_json_object('Here: {"action":"set"}'), {"action": "set"})
        self.assertIsNone(extract_json_object("not json"))

    def test_summarizes_records_by_resource(self):
        records = [
            {
                "resource_id": "hermes-a",
                "profile": "a",
                "model": "m",
                "suite": "base",
                "phase": "warm",
                "category": "weather_mock",
                "success_score": 3,
                "instruction_followed": True,
                "tool_expected": True,
                "tool_result_used": True,
                "status": "completed",
                "error_type": "",
                "timeout": False,
                "e2e_ms": 1000,
                "ttft_ms": 200,
                "ttfb_ms": 100,
            },
            {
                "resource_id": "hermes-a",
                "profile": "a",
                "model": "m",
                "suite": "base",
                "phase": "cold",
                "category": "device_json",
                "success_score": 1,
                "instruction_followed": False,
                "tool_expected": False,
                "tool_result_used": False,
                "status": "completed",
                "error_type": "",
                "timeout": False,
                "e2e_ms": 3000,
                "ttft_ms": 600,
                "ttfb_ms": 500,
            },
        ]

        summary = summarize_records(records)
        profile = summary["profiles"]["hermes-a"]

        self.assertEqual(profile["success_rate"], 0.5)
        self.assertEqual(profile["tool_success_rate"], 1.0)
        self.assertEqual(profile["cold_penalty_ratio"], 3.0)
        self.assertIn("base", summary["suites"])
        self.assertIn("device_json", summary["categories"])
        self.assertIn("hermes-a", render_summary_markdown(summary))

    def test_suite_selection_and_filtering(self):
        cases = [
            {"case_id": "a", "suite": "base"},
            {"case_id": "b", "suite": "weather_mock"},
            {"case_id": "c", "suite": "multi_turn"},
        ]

        self.assertEqual(select_suites("all"), ["base", "weather_mock", "multi_turn", "weather_real"])
        self.assertEqual([case["case_id"] for case in filter_cases(cases, ["weather_mock"])], ["b"])

    def test_case_weather_env_uses_case_scenario(self):
        env = case_weather_env(
            {"weather_provider": "mock", "weather_mock_scenario": "rain"},
            "weather_mock",
            "open_meteo",
            "normal",
        )

        self.assertEqual(env, {"WEATHER_PROVIDER": "mock", "WEATHER_MOCK_SCENARIO": "rain"})

    def test_multi_turn_case_weather_env_uses_first_weather_turn(self):
        env = case_weather_env(
            {
                "turns": [
                    {"prompt": "hello"},
                    {"weather_provider": "mock", "weather_mock_scenario": "rain"},
                ]
            },
            "multi_turn",
            "open_meteo",
            "normal",
        )

        self.assertEqual(env, {"WEATHER_PROVIDER": "mock", "WEATHER_MOCK_SCENARIO": "rain"})

    def test_selects_default_hermes_resources_in_order(self):
        with tempfile.NamedTemporaryFile("w", delete=False, encoding="utf-8") as tmp:
            json.dump({
                "resources": {
                    "agent": {
                        "default": "hermes-gemini-cliproxy",
                        "items": {
                            "hermes-gemini-cliproxy": {"url": "http://127.0.0.1:1", "timeout_ms": 1},
                            "other": {"url": "http://127.0.0.1:2", "timeout_ms": 1},
                            "hermes-qwen-bailian": {"url": "http://127.0.0.1:3", "timeout_ms": 1},
                        },
                    }
                }
            }, tmp)
            path = Path(tmp.name)

        selected = hermes_resource_ids(ResourceResolver(path))

        self.assertEqual(selected, ["hermes-qwen-bailian", "hermes-gemini-cliproxy"])

    def test_metric_summary_shape(self):
        summary = metric_summary([1, 2, 3])
        self.assertEqual(set(summary), {"p50", "p90", "p95", "p99", "max"})
        self.assertEqual(summary["max"], 3)

    def test_capture_gateway_trace_writes_log_ref_and_flags(self):
        with tempfile.TemporaryDirectory() as tmp:
            root = Path(tmp)
            gateway_log = root / "gateway.out"
            gateway_log.write_text("old\nlocal-weather weather.py mock-weather\n", encoding="utf-8")
            log_dir = root / "report" / "logs"
            log_dir.mkdir(parents=True)

            trace = capture_gateway_trace(
                gateway_log,
                start_offset=4,
                log_dir=log_dir,
                record_name="case",
                prompt="prompt",
                response_text="<function=skill_view> WEATHER_PROVIDER",
            )

            self.assertEqual(trace["gateway_log_ref"], "logs/case.log")
            self.assertGreater(trace["gateway_log_bytes"], 0)
            self.assertGreater(trace["test_log_bytes"], trace["gateway_log_bytes"])
            self.assertTrue(trace["tool_trace"]["mentions_local_weather"])
            self.assertTrue(trace["tool_trace"]["mentions_weather_py"])
            self.assertTrue(trace["tool_trace"]["mentions_mock_weather"])
            self.assertTrue(trace["tool_trace"]["mentions_weather_provider"])
            self.assertTrue(trace["tool_trace"]["contains_skill_markup"])
            self.assertTrue((log_dir / "case.log").exists())


if __name__ == "__main__":
    unittest.main()
