from __future__ import annotations

import argparse
import json
import time
from pathlib import Path


def _cookie_matches_host(cookie_domain: str, prefix: bool, target_host: str) -> bool:
    cd = cookie_domain.lstrip(".")
    th = target_host.lstrip(".")
    if cd == th:
        return True
    if prefix:
        return th.endswith("." + cd) or th == cd
    return False


def _is_expired(expires: str) -> bool:
    try:
        ts = int(expires)
    except ValueError:
        return False
    return 0 < ts < int(time.time())


def parse_cookies(cookie_file: Path, target_host: str) -> list[tuple[str, str, str]]:
    cookies: list[tuple[str, str, str]] = []
    expired = 0
    with open(cookie_file) as f:
        for line in f:
            line = line.strip()
            if not line or line.startswith("#"):
                continue
            parts = line.split("\t")
            if len(parts) < 6:
                continue
            domain = parts[0]
            prefix = parts[1].upper() == "TRUE"
            expires = parts[4]
            name = parts[5]
            value = parts[6] if len(parts) > 6 else ""
            if _is_expired(expires):
                expired += 1
                continue
            if _cookie_matches_host(domain, prefix, target_host):
                cookies.append((domain, name, value))
    return cookies


def discover_hosts(cookie_file: Path, domain_hint: str | None = None) -> list[str]:
    hosts: set[str] = set()
    with open(cookie_file) as f:
        for line in f:
            line = line.strip()
            if not line or line.startswith("#"):
                continue
            parts = line.split("\t")
            if len(parts) < 6:
                continue
            domain = parts[0].lstrip(".")
            if _is_expired(parts[4]):
                continue
            if domain_hint and domain_hint not in domain:
                continue
            hosts.add(domain)
    return sorted(hosts)


def build_env(cookies: list[tuple[str, str, str]], env_name: str) -> str:
    header = "; ".join(f"{n}={v}" for _, n, v in cookies)
    return f"{env_name}={header}\n"


def main(argv: list[str] | None = None) -> int:
    parser = argparse.ArgumentParser(
        description="Extract cookies from Netscape cookie file into a .env for TTS/MCP clients."
    )
    parser.add_argument("--cookie-file", type=Path, default=Path("cloud/configs/cookies.txt"),
                        help="Path to Netscape-format cookie file (default: cloud/configs/cookies.txt)")
    parser.add_argument("--target-host", action="append", dest="targets", default=[],
                        help="Target host to match (repeat for multiple, e.g. --target-host www.modelscope.cn --target-host qwen-qwen3-tts.ms.show)")
    parser.add_argument("--discover", metavar="HINT",
                        help="Auto-discover hosts containing HINT (e.g. 'modelscope'), print list and exit")
    parser.add_argument("--output-env", type=Path, default=Path("cloud/.runtime/modelscope_cookie.env"),
                        help="Output .env file path (default: cloud/.runtime/modelscope_cookie.env)")
    parser.add_argument("--env-name", default="MODELSCOPE_COOKIE",
                        help="Environment variable name (default: MODELSCOPE_COOKIE)")
    parser.add_argument("--probe", metavar="URL",
                        help="Quick probe: GET URL with cookies and report status code")
    args = parser.parse_args(argv)

    if args.discover:
        hosts = discover_hosts(args.cookie_file, args.discover)
        print(json.dumps(hosts, ensure_ascii=False, indent=2))
        return 0

    targets = args.targets if args.targets else ["www.modelscope.cn"]
    all_cookies: list[tuple[str, str, str]] = []
    for target in targets:
        cookies = parse_cookies(args.cookie_file, target)
        all_cookies.extend(cookies)

    # Deduplicate by (domain, name)
    seen: set[tuple[str, str]] = set()
    unique: list[tuple[str, str, str]] = []
    for d, n, v in all_cookies:
        if (d, n) not in seen:
            seen.add((d, n))
            unique.append((d, n, v))

    if not unique:
        print(f"No cookies found for {targets}")
        return 1

    print(f"Targets: {targets}")
    print(f"Found {len(unique)} cookies:")
    for domain, name, _ in sorted(set((d, n) for d, n, _ in unique)):
        print(f"  {domain}: {name}")

    args.output_env.parent.mkdir(parents=True, exist_ok=True)
    args.output_env.write_text(build_env(unique, args.env_name), encoding="utf-8")
    print(f"\nWrote to {args.output_env}")

    if args.probe:
        from urllib import request, error as urllib_error
        header = "; ".join(f"{n}={v}" for _, n, v in unique)
        req = request.Request(args.probe, headers={
            "User-Agent": "Mozilla/5.0",
            "Cookie": header,
        })
        try:
            with request.urlopen(req, timeout=15) as resp:
                print(f"Probe {args.probe}: {resp.status}")
        except urllib_error.HTTPError as e:
            print(f"Probe {args.probe}: {e.code}")
        except OSError as e:
            print(f"Probe {args.probe}: {e}")

    return 0


if __name__ == "__main__":
    raise SystemExit(main())
