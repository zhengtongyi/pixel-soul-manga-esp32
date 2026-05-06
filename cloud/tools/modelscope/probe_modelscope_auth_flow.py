from __future__ import annotations

import argparse
import http.cookiejar
import json
import os
import subprocess
import sys
from pathlib import Path
from typing import Any
from urllib import error, request
from urllib.parse import urljoin, urlparse


DEFAULT_ENDPOINTS = [
    "/api/v1/users/login/info",
    "/api/v1/muse/predict/unauth/defaultTemplateV2",
    "/api/v1/users/messages/summary",
]
DEFAULT_HEADERS = {
    "User-Agent": "Mozilla/5.0",
    "Accept": "application/json, text/plain, */*",
    "Accept-Language": "zh-CN,zh;q=0.9,en;q=0.8",
    "x-modelscope-accept-language": "zh_CN",
}
COOKIE_JSON_PREFIX = "COOKIE_JSON:"


class NoRedirect(request.HTTPRedirectHandler):
    def redirect_request(self, req, fp, code, msg, headers, newurl):
        return None


def probe_flow(base_url: str, endpoints: list[str], timeout: float) -> dict[str, Any]:
    jar = http.cookiejar.CookieJar()
    opener = request.build_opener(request.HTTPCookieProcessor(jar), NoRedirect)
    results = []
    base_url = base_url.rstrip("/") + "/"

    for endpoint in endpoints:
        url = urljoin(base_url, endpoint.lstrip("/"))
        headers = dict(DEFAULT_HEADERS)
        headers["Referer"] = base_url
        req = request.Request(url, headers=headers, method="GET")
        try:
            with opener.open(req, timeout=timeout) as resp:
                results.append(_response_summary(endpoint, resp, resp.read()))
        except error.HTTPError as exc:
            results.append(_response_summary(endpoint, exc, exc.read()))
        except error.URLError as exc:
            results.append({"endpoint": endpoint, "url": url, "error": str(exc.reason)})

    return {
        "base_url": base_url.rstrip("/"),
        "probes": results,
        "cookie_jar": _cookie_jar_summary(jar),
        "assessment": _assess(results, jar),
    }


def analyze_har(har_path: Path, base_url: str) -> dict[str, Any]:
    base_host = urlparse(base_url).hostname or ""
    data = json.loads(har_path.read_text(encoding="utf-8"))
    entries = data.get("log", {}).get("entries", [])
    hosts: set[str] = set()
    endpoints: list[dict[str, str]] = []
    set_cookie_names: set[str] = set()

    for entry in entries:
        req = entry.get("request", {}) if isinstance(entry, dict) else {}
        resp = entry.get("response", {}) if isinstance(entry, dict) else {}
        url = req.get("url") if isinstance(req, dict) else None
        if not isinstance(url, str):
            continue
        parsed = urlparse(url)
        if parsed.hostname:
            hosts.add(parsed.hostname)
        if parsed.hostname == base_host and parsed.path.startswith("/api/"):
            item = {"method": str(req.get("method", "GET")), "path": parsed.path}
            if item not in endpoints:
                endpoints.append(item)
        for header in resp.get("headers", []) if isinstance(resp, dict) else []:
            if isinstance(header, dict) and str(header.get("name", "")).lower() == "set-cookie":
                name = _cookie_name(str(header.get("value", "")))
                if name:
                    set_cookie_names.add(name)

    return {
        "har_path": str(har_path),
        "hosts": sorted(hosts),
        "api_endpoints": endpoints,
        "set_cookie_names": sorted(set_cookie_names),
    }


def capture_browser_cookies(cookie_url: str, domain: str) -> list[dict[str, str]]:
    code = f'''
import json
cookies = cdp("Network.getCookies", {{"urls": [{cookie_url!r}]}}).get("cookies", [])
filtered = []
for cookie in cookies:
    domain_value = cookie.get("domain", "")
    cookie_domain = domain_value.lstrip(".")
    target_domain = {domain!r}.lstrip(".")
    if cookie_domain == target_domain or target_domain.endswith("." + cookie_domain) or cookie_domain.endswith("." + target_domain):
        filtered.append({{"name": cookie.get("name", ""), "value": cookie.get("value", ""), "domain": domain_value, "path": cookie.get("path", "/")}})
print({COOKIE_JSON_PREFIX!r} + json.dumps(filtered, ensure_ascii=False))
'''
    completed = _run_browser_harness(code)
    for line in reversed(completed.stdout.splitlines()):
        if line.startswith(COOKIE_JSON_PREFIX):
            cookies = json.loads(line.removeprefix(COOKIE_JSON_PREFIX))
            return [
                cookie for cookie in cookies
                if isinstance(cookie, dict)
                and cookie.get("name")
                and cookie.get("value")
                and _cookie_matches_domain(str(cookie.get("domain", "")), domain)
            ]
    raise RuntimeError("browser-harness did not return cookie JSON")


def _run_browser_harness(code: str) -> subprocess.CompletedProcess[str]:
    commands = [["browser-harness", "-c", code]]
    fallback_src = Path("D:/Tools/Browser-harness/src")
    if fallback_src.exists():
        env = dict(os.environ)
        env["PYTHONPATH"] = str(fallback_src) + os.pathsep + env.get("PYTHONPATH", "")
        try:
            return subprocess.run([sys.executable, "-m", "browser_harness.run", "-c", code], check=True, capture_output=True, text=True, env=env)
        except subprocess.CalledProcessError:
            raise
        except OSError:
            pass
    return subprocess.run(commands[0], check=True, capture_output=True, text=True)


def _cookie_matches_domain(cookie_domain: str, target_domain: str) -> bool:
    cookie_domain = cookie_domain.lstrip(".")
    target_domain = target_domain.lstrip(".")
    return cookie_domain == target_domain or target_domain.endswith("." + cookie_domain) or cookie_domain.endswith("." + target_domain)


def write_cookie_env(path: Path, env_name: str, cookies: list[dict[str, str]]) -> None:
    header = "; ".join(f"{cookie['name']}={cookie['value']}" for cookie in cookies)
    path.parent.mkdir(parents=True, exist_ok=True)
    path.write_text(f"{env_name}={header}\n", encoding="utf-8")


def _response_summary(endpoint: str, resp: Any, body: bytes) -> dict[str, Any]:
    headers = resp.headers
    content_type = headers.get("Content-Type", "")
    summary: dict[str, Any] = {
        "endpoint": endpoint,
        "url": resp.geturl(),
        "status": resp.status,
        "content_type": content_type,
        "redirect_location": headers.get("Location"),
        "set_cookie_names": _set_cookie_names(headers),
    }
    if "json" in content_type.lower():
        try:
            parsed = json.loads(body.decode("utf-8"))
            if isinstance(parsed, dict):
                summary["json_keys"] = sorted(str(key) for key in parsed.keys())
                summary["success"] = parsed.get("Success")
                summary["code"] = parsed.get("Code")
                summary["message"] = parsed.get("Message")
        except (UnicodeDecodeError, json.JSONDecodeError):
            summary["json_error"] = "invalid json"
    return summary


def _set_cookie_names(headers: Any) -> list[str]:
    values = headers.get_all("Set-Cookie") if hasattr(headers, "get_all") else None
    names = []
    for value in values or []:
        name = _cookie_name(value)
        if name and name not in names:
            names.append(name)
    return names


def _cookie_name(value: str) -> str | None:
    first = value.split(";", 1)[0]
    if "=" not in first:
        return None
    name = first.split("=", 1)[0].strip()
    return name or None


def _cookie_jar_summary(jar: http.cookiejar.CookieJar) -> list[dict[str, str]]:
    return [{"name": cookie.name, "domain": cookie.domain, "path": cookie.path} for cookie in jar]


def _assess(results: list[dict[str, Any]], jar: http.cookiejar.CookieJar) -> dict[str, Any]:
    cookie_names = {cookie.name for cookie in jar}
    login_probe = next((item for item in results if item.get("endpoint") == "/api/v1/users/login/info"), {})
    user_probe = next((item for item in results if item.get("endpoint") == "/api/v1/users/messages/summary"), {})
    return {
        "anonymous_cookie_names": sorted(cookie_names),
        "has_csrf_initialization": bool(cookie_names & {"csrf_token", "csrf_session"}),
        "has_session_cookie": "m_session_id" in cookie_names,
        "login_info_status": login_probe.get("status"),
        "user_endpoint_status": user_probe.get("status"),
    }


def main(argv: list[str] | None = None) -> int:
    parser = argparse.ArgumentParser(description="Probe ModelScope auth initialization without printing cookie values.")
    parser.add_argument("--base-url", default="https://www.modelscope.cn")
    parser.add_argument("--har", type=Path)
    parser.add_argument("--endpoint", action="append", dest="endpoints")
    parser.add_argument("--output", type=Path, default=Path("cloud/.runtime/modelscope_auth_probe.json"))
    parser.add_argument("--timeout", type=float, default=20)
    parser.add_argument("--capture-browser-cookies", action="store_true")
    parser.add_argument("--cookie-url", default="https://www.modelscope.cn/")
    parser.add_argument("--cookie-domain", default="www.modelscope.cn")
    parser.add_argument("--output-env", type=Path, default=Path("cloud/.runtime/modelscope_cookie.env"))
    parser.add_argument("--env-name", default="MODELSCOPE_COOKIE")
    args = parser.parse_args(argv)

    output: dict[str, Any] = {
        "probe": probe_flow(args.base_url, args.endpoints or DEFAULT_ENDPOINTS, args.timeout),
    }
    if args.har:
        output["har"] = analyze_har(args.har, args.base_url)
    if args.capture_browser_cookies:
        cookies = capture_browser_cookies(args.cookie_url, args.cookie_domain)
        write_cookie_env(args.output_env, args.env_name, cookies)
        output["browser_cookie_capture"] = {
            "cookie_url": args.cookie_url,
            "cookie_domain": args.cookie_domain,
            "output_env": str(args.output_env),
            "cookie_names": sorted(cookie["name"] for cookie in cookies),
        }

    args.output.parent.mkdir(parents=True, exist_ok=True)
    args.output.write_text(json.dumps(output, ensure_ascii=False, indent=2) + "\n", encoding="utf-8")
    print(json.dumps(output, ensure_ascii=False, indent=2))
    return 0


if __name__ == "__main__":
    raise SystemExit(main())
