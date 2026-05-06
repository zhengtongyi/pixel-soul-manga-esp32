#!/usr/bin/env python3
import argparse
import json
import os
import socket
import time
import urllib.error
import urllib.parse
import urllib.request
from datetime import date, datetime, timedelta
from pathlib import Path


CACHE_DIR = Path.home() / ".cache" / "hermes-weather"
GEOCODE_CACHE_FILE = CACHE_DIR / "geocode_cache.json"
FORECAST_CACHE_FILE = CACHE_DIR / "forecast_cache.json"

GEOCODE_CACHE_TTL_SECONDS = 30 * 24 * 60 * 60   # 30 天
FORECAST_CACHE_TTL_SECONDS = 15 * 60            # 15 分钟
STALE_FORECAST_CACHE_TTL_SECONDS = 6 * 60 * 60  # Open-Meteo 失败时，允许 6 小时旧缓存兜底

DEFAULT_TIMEOUT_SECONDS = int(os.getenv("WEATHER_HTTP_TIMEOUT_SECONDS", "3"))
HTTP_RETRY_COUNT = int(os.getenv("WEATHER_HTTP_RETRY_COUNT", "1"))
HTTP_RETRY_BACKOFF_SECONDS = float(os.getenv("WEATHER_HTTP_RETRY_BACKOFF_SECONDS", "0.5"))

# provider:
#   open_meteo: 只请求真实 Open-Meteo
#   mock:       只返回本地 mock，不访问网络
#   auto:       优先 Open-Meteo，失败后返回 mock fallback
DEFAULT_PROVIDER = os.getenv("WEATHER_PROVIDER", "open_meteo")
DEFAULT_MOCK_SCENARIO = os.getenv("WEATHER_MOCK_SCENARIO", "normal")


LOCATION_ALIASES = {
    # Taiwan
    "台北": {"name": "Taipei", "country_code": "TW"},
    "臺北": {"name": "Taipei", "country_code": "TW"},
    "台北市": {"name": "Taipei", "country_code": "TW"},
    "臺北市": {"name": "Taipei", "country_code": "TW"},
    "新北": {"name": "New Taipei", "country_code": "TW"},
    "新北市": {"name": "New Taipei", "country_code": "TW"},
    "桃園": {"name": "Taoyuan", "country_code": "TW"},
    "桃园": {"name": "Taoyuan", "country_code": "TW"},
    "台中": {"name": "Taichung", "country_code": "TW"},
    "臺中": {"name": "Taichung", "country_code": "TW"},
    "台南": {"name": "Tainan", "country_code": "TW"},
    "臺南": {"name": "Tainan", "country_code": "TW"},
    "高雄": {"name": "Kaohsiung", "country_code": "TW"},
    "基隆": {"name": "Keelung", "country_code": "TW"},
    "新竹": {"name": "Hsinchu", "country_code": "TW"},
    "嘉義": {"name": "Chiayi", "country_code": "TW"},
    "嘉义": {"name": "Chiayi", "country_code": "TW"},
    "屏東": {"name": "Pingtung", "country_code": "TW"},
    "屏东": {"name": "Pingtung", "country_code": "TW"},
    "宜蘭": {"name": "Yilan", "country_code": "TW"},
    "宜兰": {"name": "Yilan", "country_code": "TW"},
    "花蓮": {"name": "Hualien", "country_code": "TW"},
    "花莲": {"name": "Hualien", "country_code": "TW"},
    "台東": {"name": "Taitung", "country_code": "TW"},
    "臺東": {"name": "Taitung", "country_code": "TW"},
    "台东": {"name": "Taitung", "country_code": "TW"},

    # Mainland China common cities
    "北京": {"name": "Beijing", "country_code": "CN"},
    "上海": {"name": "Shanghai", "country_code": "CN"},
    "广州": {"name": "Guangzhou", "country_code": "CN"},
    "廣州": {"name": "Guangzhou", "country_code": "CN"},
    "深圳": {"name": "Shenzhen", "country_code": "CN"},
    "杭州": {"name": "Hangzhou", "country_code": "CN"},
    "南京": {"name": "Nanjing", "country_code": "CN"},
    "成都": {"name": "Chengdu", "country_code": "CN"},
    "重庆": {"name": "Chongqing", "country_code": "CN"},
    "重慶": {"name": "Chongqing", "country_code": "CN"},
    "武汉": {"name": "Wuhan", "country_code": "CN"},
    "武漢": {"name": "Wuhan", "country_code": "CN"},
    "西安": {"name": "Xi'an", "country_code": "CN"},
    "苏州": {"name": "Suzhou", "country_code": "CN"},
    "蘇州": {"name": "Suzhou", "country_code": "CN"},
    "天津": {"name": "Tianjin", "country_code": "CN"},
    "青岛": {"name": "Qingdao", "country_code": "CN"},
    "青島": {"name": "Qingdao", "country_code": "CN"},
    "厦门": {"name": "Xiamen", "country_code": "CN"},
    "廈門": {"name": "Xiamen", "country_code": "CN"},

    # Other common places
    "东京": {"name": "Tokyo", "country_code": "JP"},
    "東京": {"name": "Tokyo", "country_code": "JP"},
    "大阪": {"name": "Osaka", "country_code": "JP"},
    "京都": {"name": "Kyoto", "country_code": "JP"},
    "首尔": {"name": "Seoul", "country_code": "KR"},
    "首爾": {"name": "Seoul", "country_code": "KR"},
    "新加坡": {"name": "Singapore", "country_code": "SG"},
    "香港": {"name": "Hong Kong", "country_code": "HK"},
    "澳门": {"name": "Macao", "country_code": "MO"},
    "澳門": {"name": "Macao", "country_code": "MO"},
}


WEATHER_CODE_MAP = {
    0: "clear sky",
    1: "mainly clear",
    2: "partly cloudy",
    3: "overcast",
    45: "fog",
    48: "depositing rime fog",
    51: "light drizzle",
    53: "moderate drizzle",
    55: "dense drizzle",
    56: "light freezing drizzle",
    57: "dense freezing drizzle",
    61: "slight rain",
    63: "moderate rain",
    65: "heavy rain",
    66: "light freezing rain",
    67: "heavy freezing rain",
    71: "slight snow fall",
    73: "moderate snow fall",
    75: "heavy snow fall",
    77: "snow grains",
    80: "slight rain showers",
    81: "moderate rain showers",
    82: "violent rain showers",
    85: "slight snow showers",
    86: "heavy snow showers",
    95: "thunderstorm",
    96: "thunderstorm with slight hail",
    99: "thunderstorm with heavy hail",
}


WEATHER_CODE_MAP_ZH = {
    0: "晴朗",
    1: "大致晴朗",
    2: "局部多云",
    3: "阴天",
    45: "有雾",
    48: "雾凇",
    51: "小毛毛雨",
    53: "中等毛毛雨",
    55: "强毛毛雨",
    56: "轻微冻毛毛雨",
    57: "强冻毛毛雨",
    61: "小雨",
    63: "中雨",
    65: "大雨",
    66: "轻微冻雨",
    67: "强冻雨",
    71: "小雪",
    73: "中雪",
    75: "大雪",
    77: "雪粒",
    80: "小阵雨",
    81: "中等阵雨",
    82: "强阵雨",
    85: "小阵雪",
    86: "大阵雪",
    95: "雷雨",
    96: "雷雨伴小冰雹",
    99: "雷雨伴大冰雹",
}


def load_cache(path: Path) -> dict:
    try:
        if not path.exists():
            return {}
        with path.open("r", encoding="utf-8") as f:
            data = json.load(f)
        return data if isinstance(data, dict) else {}
    except Exception:
        return {}


def save_cache(path: Path, data: dict) -> None:
    CACHE_DIR.mkdir(parents=True, exist_ok=True)
    tmp_path = path.with_suffix(path.suffix + ".tmp")
    with tmp_path.open("w", encoding="utf-8") as f:
        json.dump(data, f, ensure_ascii=False, separators=(",", ":"))
    tmp_path.replace(path)


def get_cached(cache: dict, key: str, ttl_seconds: int):
    item = cache.get(key)
    if not isinstance(item, dict):
        return None

    saved_at = item.get("saved_at", 0)
    if not isinstance(saved_at, (int, float)):
        return None

    if time.time() - saved_at > ttl_seconds:
        return None

    data = item.get("data")
    return data if isinstance(data, dict) else None


def get_stale_cached(cache: dict, key: str, max_age_seconds: int):
    item = cache.get(key)
    if not isinstance(item, dict):
        return None

    saved_at = item.get("saved_at", 0)
    if not isinstance(saved_at, (int, float)):
        return None

    age_seconds = time.time() - saved_at
    if age_seconds > max_age_seconds:
        return None

    data = item.get("data")
    if not isinstance(data, dict):
        return None

    data["_cache"] = {
        "hit": True,
        "stale": True,
        "type": "forecast",
        "age_seconds": int(age_seconds),
        "ttl_seconds": max_age_seconds,
    }
    return data


def set_cached(cache: dict, key: str, data: dict) -> None:
    cache[key] = {
        "saved_at": time.time(),
        "data": data,
    }


def http_get_json(
    url: str,
    timeout: int = DEFAULT_TIMEOUT_SECONDS,
    retries: int = HTTP_RETRY_COUNT,
) -> dict:
    last_error: Exception | None = None

    for attempt in range(retries + 1):
        req = urllib.request.Request(
            url,
            headers={
                "User-Agent": "hermes-local-weather/1.1"
            },
        )

        try:
            with urllib.request.urlopen(req, timeout=timeout) as resp:
                charset = resp.headers.get_content_charset() or "utf-8"
                return json.loads(resp.read().decode(charset))

        except urllib.error.HTTPError as exc:
            body = exc.read().decode("utf-8", errors="replace")
            last_error = RuntimeError(
                f"HTTP {exc.code} {exc.reason}; body={body[:300]}"
            )

        except urllib.error.URLError as exc:
            last_error = RuntimeError(f"URL error: {exc.reason}")

        except socket.timeout:
            last_error = RuntimeError(f"Request timeout after {timeout}s")

        except TimeoutError:
            last_error = RuntimeError(f"Request timeout after {timeout}s")

        except json.JSONDecodeError as exc:
            last_error = RuntimeError(f"Invalid JSON response: {exc}")

        if attempt < retries:
            time.sleep(HTTP_RETRY_BACKOFF_SECONDS)

    raise last_error or RuntimeError("HTTP request failed")


def normalize_location(location: str, country_code: str | None = None) -> dict:
    raw = location.strip()
    alias = LOCATION_ALIASES.get(raw)

    if alias:
        return {
            "query": raw,
            "search_name": alias["name"],
            "country_code": alias.get("country_code") or country_code,
            "alias_hit": True,
        }

    return {
        "query": raw,
        "search_name": raw,
        "country_code": country_code,
        "alias_hit": False,
    }


def resolve_location(location: str, country_code: str | None = None, use_cache: bool = True) -> dict:
    normalized = normalize_location(location, country_code)
    search_name = normalized["search_name"]
    final_country_code = normalized["country_code"]

    cache_key = json.dumps(
        {
            "name": search_name.lower(),
            "country_code": final_country_code or "",
        },
        ensure_ascii=False,
        sort_keys=True,
    )

    cache = load_cache(GEOCODE_CACHE_FILE)
    if use_cache:
        cached = get_cached(cache, cache_key, GEOCODE_CACHE_TTL_SECONDS)
        if cached:
            cached["_cache"] = {
                "hit": True,
                "type": "geocode",
                "ttl_seconds": GEOCODE_CACHE_TTL_SECONDS,
            }
            return cached

    params = {
        "name": search_name,
        "count": 1,
        "language": "zh",
        "format": "json",
    }

    if final_country_code:
        params["countryCode"] = final_country_code

    url = "https://geocoding-api.open-meteo.com/v1/search?" + urllib.parse.urlencode(params)
    data = http_get_json(url)

    results = data.get("results") or []
    if not results:
        raise ValueError(f"Location not found: {location}")

    item = results[0]
    place = {
        "query": normalized["query"],
        "search_name": search_name,
        "alias_hit": normalized["alias_hit"],
        "name": item.get("name"),
        "country": item.get("country"),
        "country_code": item.get("country_code") or final_country_code,
        "admin1": item.get("admin1"),
        "latitude": item.get("latitude"),
        "longitude": item.get("longitude"),
        "timezone": item.get("timezone") or "auto",
        "_cache": {
            "hit": False,
            "type": "geocode",
            "ttl_seconds": GEOCODE_CACHE_TTL_SECONDS,
        },
    }

    set_cached(cache, cache_key, place)
    save_cache(GEOCODE_CACHE_FILE, cache)

    return place


def fetch_weather(place: dict, days: int, use_cache: bool = True) -> dict:
    days = max(1, min(days, 7))

    lat = place["latitude"]
    lon = place["longitude"]
    timezone = place.get("timezone") or "auto"

    cache_key = json.dumps(
        {
            "lat": round(float(lat), 4),
            "lon": round(float(lon), 4),
            "timezone": timezone,
            "days": days,
        },
        ensure_ascii=False,
        sort_keys=True,
    )

    cache = load_cache(FORECAST_CACHE_FILE)
    if use_cache:
        cached = get_cached(cache, cache_key, FORECAST_CACHE_TTL_SECONDS)
        if cached:
            cached["_cache"] = {
                "hit": True,
                "stale": False,
                "type": "forecast",
                "ttl_seconds": FORECAST_CACHE_TTL_SECONDS,
            }
            return cached

    params = {
        "latitude": lat,
        "longitude": lon,
        "timezone": timezone,
        "forecast_days": days,
        "current": ",".join([
            "temperature_2m",
            "relative_humidity_2m",
            "precipitation",
            "rain",
            "weather_code",
            "wind_speed_10m",
        ]),
        "daily": ",".join([
            "weather_code",
            "temperature_2m_max",
            "temperature_2m_min",
            "precipitation_sum",
            "precipitation_probability_max",
        ]),
    }

    url = "https://api.open-meteo.com/v1/forecast?" + urllib.parse.urlencode(params)

    try:
        data = http_get_json(url)

        data["_cache"] = {
            "hit": False,
            "stale": False,
            "type": "forecast",
            "ttl_seconds": FORECAST_CACHE_TTL_SECONDS,
        }

        set_cached(cache, cache_key, data)
        save_cache(FORECAST_CACHE_FILE, cache)

        return data

    except Exception as exc:
        if use_cache:
            stale = get_stale_cached(
                cache,
                cache_key,
                STALE_FORECAST_CACHE_TTL_SECONDS,
            )
            if stale:
                stale["_fallback"] = {
                    "used": True,
                    "reason": "open_meteo_request_failed",
                    "error": str(exc),
                }
                return stale

        raise RuntimeError(f"Open-Meteo forecast failed and no cache fallback: {exc}") from exc


def safe_list_get(values, index):
    if not isinstance(values, list):
        return None
    if index < 0 or index >= len(values):
        return None
    return values[index]


def weather_summary(code, lang: str = "zh") -> str:
    if code is None:
        return "unknown" if not lang.startswith("zh") else "未知"

    try:
        code_int = int(code)
    except Exception:
        return f"weather code {code}"

    if lang.startswith("zh"):
        return WEATHER_CODE_MAP_ZH.get(code_int, f"天气代码 {code_int}")

    return WEATHER_CODE_MAP.get(code_int, f"weather code {code_int}")


def build_result_open_meteo(
    location: str,
    days: int,
    lang: str,
    country_code: str | None = None,
    use_cache: bool = True,
) -> dict:
    place = resolve_location(location, country_code=country_code, use_cache=use_cache)
    raw = fetch_weather(place, days, use_cache=use_cache)

    current = raw.get("current") or {}
    daily = raw.get("daily") or {}

    daily_items = []
    dates = daily.get("time") or []

    for i, item_date in enumerate(dates):
        code = safe_list_get(daily.get("weather_code"), i)
        daily_items.append({
            "date": item_date,
            "temperature_max_c": safe_list_get(daily.get("temperature_2m_max"), i),
            "temperature_min_c": safe_list_get(daily.get("temperature_2m_min"), i),
            "precipitation_probability_max_percent": safe_list_get(
                daily.get("precipitation_probability_max"), i
            ),
            "precipitation_sum_mm": safe_list_get(daily.get("precipitation_sum"), i),
            "weather_code": code,
            "summary": weather_summary(code, lang),
        })

    current_code = current.get("weather_code")

    result = {
        "ok": True,
        "source": "open-meteo",
        "generated_at": datetime.now().isoformat(timespec="seconds"),
        "location": {
            "query": location,
            "search_name": place.get("search_name"),
            "alias_hit": place.get("alias_hit"),
            "name": place.get("name"),
            "country": place.get("country"),
            "country_code": place.get("country_code"),
            "admin1": place.get("admin1"),
            "latitude": place.get("latitude"),
            "longitude": place.get("longitude"),
            "timezone": raw.get("timezone") or place.get("timezone"),
            "geocode_cache": place.get("_cache", {}),
        },
        "current": {
            "time": current.get("time"),
            "temperature_c": current.get("temperature_2m"),
            "relative_humidity_percent": current.get("relative_humidity_2m"),
            "precipitation_mm": current.get("precipitation"),
            "rain_mm": current.get("rain"),
            "wind_speed_kmh": current.get("wind_speed_10m"),
            "weather_code": current_code,
            "summary": weather_summary(current_code, lang),
        },
        "daily": daily_items,
        "forecast_cache": raw.get("_cache", {}),
        "meta": {
            "provider": "open_meteo",
            "mock": False,
        },
    }

    if raw.get("_fallback"):
        result["fallback"] = raw["_fallback"]

    return result


def guess_mock_timezone(location: str) -> str:
    normalized = normalize_location(location)
    country_code = normalized.get("country_code")
    if country_code == "TW":
        return "Asia/Taipei"
    if country_code == "CN":
        return "Asia/Shanghai"
    if country_code == "JP":
        return "Asia/Tokyo"
    if country_code == "KR":
        return "Asia/Seoul"
    if country_code == "SG":
        return "Asia/Singapore"
    return "Asia/Taipei"


def build_result_mock(
    location: str,
    days: int,
    lang: str,
    scenario: str = "normal",
    fallback_error: str | None = None,
) -> dict:
    days = max(1, min(days, 7))
    scenario = (scenario or "normal").strip().lower()

    if scenario == "slow":
        time.sleep(float(os.getenv("WEATHER_MOCK_SLOW_SECONDS", "2.0")))

    if scenario == "error":
        raise RuntimeError("mock weather provider forced error")

    if scenario == "invalid_city":
        return {
            "ok": False,
            "source": "mock-weather",
            "generated_at": datetime.now().isoformat(timespec="seconds"),
            "error": {
                "type": "ValueError",
                "message": f"Location not found: {location}",
            },
            "user_message": "没有找到这个城市的天气信息，请换一个城市名称再试。",
            "meta": {
                "provider": "mock",
                "mock": True,
                "scenario": scenario,
            },
        }

    normalized = normalize_location(location)
    display_name = normalized.get("query") or location
    search_name = normalized.get("search_name") or location
    country_code = normalized.get("country_code")
    timezone = guess_mock_timezone(location)

    if scenario == "rain":
        current_code = 61
        temp = 24.0
        humidity = 86
        rain = 2.4
        precip_prob = 80
        wind = 18.0
    elif scenario == "hot":
        current_code = 1
        temp = 34.0
        humidity = 58
        rain = 0
        precip_prob = 10
        wind = 10.0
    elif scenario == "cold":
        current_code = 3
        temp = 12.0
        humidity = 65
        rain = 0.3
        precip_prob = 35
        wind = 16.0
    else:
        current_code = 2
        temp = 27.5
        humidity = 72
        rain = 0
        precip_prob = 30
        wind = 12.3

    today = date.today()
    daily_items = []
    for i in range(days):
        item_date = today + timedelta(days=i)
        daily_items.append({
            "date": item_date.isoformat(),
            "temperature_max_c": round(temp + 2 + i * 0.3, 1),
            "temperature_min_c": round(temp - 4 + i * 0.2, 1),
            "precipitation_probability_max_percent": precip_prob,
            "precipitation_sum_mm": rain,
            "weather_code": current_code,
            "summary": weather_summary(current_code, lang),
        })

    result = {
        "ok": True,
        "source": "mock-weather",
        "generated_at": datetime.now().isoformat(timespec="seconds"),
        "location": {
            "query": location,
            "search_name": search_name,
            "alias_hit": normalized.get("alias_hit"),
            "name": display_name,
            "country": None,
            "country_code": country_code,
            "admin1": None,
            "latitude": None,
            "longitude": None,
            "timezone": timezone,
            "geocode_cache": {
                "hit": False,
                "type": "mock",
                "ttl_seconds": 0,
            },
        },
        "current": {
            "time": datetime.now().isoformat(timespec="minutes"),
            "temperature_c": temp,
            "relative_humidity_percent": humidity,
            "precipitation_mm": rain,
            "rain_mm": rain,
            "wind_speed_kmh": wind,
            "weather_code": current_code,
            "summary": weather_summary(current_code, lang),
        },
        "daily": daily_items,
        "forecast_cache": {
            "hit": False,
            "stale": False,
            "type": "mock",
            "ttl_seconds": 0,
        },
        "meta": {
            "provider": "mock",
            "mock": True,
            "scenario": scenario,
        },
    }

    if fallback_error:
        result["fallback"] = {
            "used": True,
            "reason": "open_meteo_failed_auto_mock_fallback",
            "error": fallback_error,
        }
        result["user_message"] = "实时天气暂时查不到，当前返回的是测试用模拟天气。"

    return result


def build_result(
    location: str,
    days: int,
    lang: str,
    country_code: str | None = None,
    use_cache: bool = True,
    provider: str = DEFAULT_PROVIDER,
    mock_scenario: str = DEFAULT_MOCK_SCENARIO,
) -> dict:
    provider = (provider or "open_meteo").strip().lower().replace("-", "_")

    if provider == "mock":
        return build_result_mock(location, days, lang, scenario=mock_scenario)

    if provider == "open_meteo":
        return build_result_open_meteo(
            location=location,
            days=days,
            lang=lang,
            country_code=country_code,
            use_cache=use_cache,
        )

    if provider == "auto":
        try:
            return build_result_open_meteo(
                location=location,
                days=days,
                lang=lang,
                country_code=country_code,
                use_cache=use_cache,
            )
        except Exception as exc:
            return build_result_mock(
                location=location,
                days=days,
                lang=lang,
                scenario=mock_scenario,
                fallback_error=str(exc),
            )

    raise ValueError(f"Unsupported WEATHER_PROVIDER: {provider}")


def output_json(data: dict) -> None:
    print(json.dumps(data, ensure_ascii=False, separators=(",", ":")))


def main() -> int:
    parser = argparse.ArgumentParser(
        description="Query weather forecast using Open-Meteo and return JSON only."
    )
    parser.add_argument("--location", required=True, help="City or place name")
    parser.add_argument("--days", type=int, default=2, help="Forecast days, 1-7")
    parser.add_argument("--lang", default="zh", help="Language hint, e.g. zh or en")
    parser.add_argument(
        "--country-code",
        default=None,
        help="Optional ISO-3166-1 alpha-2 country/region code, e.g. TW, CN, JP",
    )
    parser.add_argument(
        "--no-cache",
        action="store_true",
        help="Disable local cache for this request",
    )
    args = parser.parse_args()

    try:
        result = build_result(
            location=args.location,
            days=args.days,
            lang=args.lang,
            country_code=args.country_code,
            use_cache=not args.no_cache,
        )
        output_json(result)
        return 0

    except Exception as exc:
        provider = (DEFAULT_PROVIDER or "open_meteo").strip().lower().replace("-", "_")
        output_json({
            "ok": False,
            "source": "open-meteo" if provider == "open_meteo" else provider,
            "generated_at": datetime.now().isoformat(timespec="seconds"),
            "error": {
                "type": exc.__class__.__name__,
                "message": str(exc),
            },
            "user_message": (
                "暂时查不到实时天气，可能是天气服务或网络不稳定。"
                "你可以稍后再试一次。"
            ),
            "meta": {
                "provider": provider,
                "mock": provider == "mock",
            },
        })
        return 0


if __name__ == "__main__":
    raise SystemExit(main())
