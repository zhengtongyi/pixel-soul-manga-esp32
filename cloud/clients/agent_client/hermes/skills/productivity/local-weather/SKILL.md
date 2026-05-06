---
name: local-weather
description: Query current weather and short-term forecast by calling a local Python script. Use this when the user asks about weather, rain, temperature, wind, humidity, forecast, or whether they need an umbrella.
version: 1.0.0
platforms: [linux, macos]
metadata:
  hermes:
    category: productivity
    tags: [weather, forecast, python, local-script, open-meteo]
    requires_toolsets: [terminal]
---

# Local Weather Skill

Use this skill when the user asks about:

- current weather
- today's weather
- tomorrow's weather
- rain forecast
- temperature
- wind
- humidity
- whether to bring an umbrella
- short-term forecast for a city

## Execution rule

Always call the local Python script instead of answering from memory.

Default command:

```bash
python3 "${HERMES_HOME:-$HOME/.hermes}/skills/productivity/local-weather/scripts/weather.py" --location "<LOCATION>" --days 2 --lang zh
```

Prefer this local skill over marketplace weather skills when both are available.

## Parameters

- `--location`: Required city or place name. Use the city mentioned by the user. If the user does not mention a city, use their configured/default city only if one is known in the conversation; otherwise ask a short follow-up.
- `--days`: Forecast days from 1 to 7. Use `2` for "today/tomorrow", `3` for short-term forecasts, and at most `7`.
- `--lang`: Use `zh` for Chinese answers and `en` for English answers.
- `--country-code`: Optional ISO-3166-1 alpha-2 country/region code, useful for ambiguous city names.

## Output contract

The script always prints a single JSON object and exits with status 0.

Successful response:

```json
{
  "ok": true,
  "source": "open-meteo",
  "location": {},
  "current": {},
  "daily": []
}
```

Failed response:

```json
{
  "ok": false,
  "source": "open-meteo",
  "error": {
    "type": "ExceptionClass",
    "message": "Error detail"
  }
}
```

## Response rule

After calling the script, answer from the JSON data only. Mention current weather, temperature range, precipitation probability, rain amount, wind, and umbrella advice when relevant. If `ok` is false, briefly say the weather lookup failed and include the error message.
