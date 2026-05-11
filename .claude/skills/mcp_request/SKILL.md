---
name: mcp_request
description: "MCP TTS Integration Pattern"
---

# MCP TTS Integration Pattern

## Principle

ModelScope Gradio Spaces that expose MCP tools can be called via direct HTTP JSON-RPC 2.0 — no MCP client library, no login, no Gradio internal API reverse-engineering required.

The endpoint is always: `<space_url>/gradio_api/mcp/`

## Protocol flow

```
POST /gradio_api/mcp/
  → initialize (JSON-RPC handshake, once per endpoint)
POST /gradio_api/mcp/
  → tools/call {name, arguments}
  → SSE stream with pings, then final result containing audio URL
GET <audio_url>
  → WAV/MP3 file
```

## Project integration

### 1. Add resource config

In `cloud/configs/resources.json` under `resources.tts.items`:

```json
"<resource-id>": {
  "url": "https://<space-host>.ms.show/",
  "timeout_ms": 240000,
  "backend": "modelscope",
  "protocol": "http",
  "api_format": "mcp_streamable_http",
  "model": "<ModelName>",
  "mcp_tool_name": "<tool_name>",
  "default_format": "wav",
  "upload_files": false,
  "cookie_env": "MODELSCOPE_COOKIE",
  "data_spec": [
    {"kind": "text", "key": "<text_param_name>"},
    {"kind": "metadata", "key": "<param_name>", "default": "<default>"},
    {"kind": "file", "key": "<file_param_name>"},
    {"kind": "bool", "key": "<bool_param_name>", "default": false},
    {"kind": "number", "key": "<number_param_name>", "default": 0}
  ]
}
```

Key options:

| Option | Purpose |
|--------|---------|
| `api_format` | Always `"mcp_streamable_http"` |
| `mcp_tool_name` | MCP tool name from page.txt or `/gradio_api/info` |
| `data_spec` | Maps payload fields to named MCP arguments via `key` |
| `cookie_env` | Optional: env var for Cookie header (needed if Space requires login) |
| `upload_files` | `false` = pass URLs directly; `true` = re-upload local files via `/gradio_api/upload` |

### 2. data_spec kinds

| kind | Resolves to |
|------|-------------|
| `text` | `payload["text"]` |
| `voice` | `payload["voice"]` or `default_voice` option |
| `format` | `payload["format"]` or `default_format` option |
| `model` | `payload["model"]` or `endpoint.model` |
| `metadata` | `payload["metadata"][<key>]` or `default` |
| `bool` | `bool(payload["metadata"][<key>])` or `default` |
| `number` | `float(payload["metadata"][<key>])` or `default` |
| `option` | `endpoint.options[<key>]` or `default` |
| `file` | metadata file path → upload or pass URL directly |

### 3. Use via TtsClient

```python
from clients.agent_client import ResourceResolver
from clients.tts_client import TtsClient

client = TtsClient(
    ResourceResolver("cloud/configs/resources.json"),
    resource_id="<resource-id>",
)
result = client.synthesize("你好")
# result.audio_url → download with urllib
```

## Authentication

If a Space requires login (returns 403 "Please login first"), set `cookie_env`:

1. Open the Space in a browser and log in manually.
2. Run the probe script to capture cookies from the current browser session:
   ```bash
   python cloud/tools/probe_modelscope_auth_flow.py \
     --capture-browser-cookies \
     --cookie-url https://www.modelscope.cn/ \
     --cookie-domain www.modelscope.cn \
     --output-env cloud/.runtime/modelscope_cookie.env
   ```
3. Load the env and run:
   ```bash
   source cloud/.runtime/modelscope_cookie.env
   python -c "from clients.tts_client import TtsClient; ..."
   ```

Cookie values are stored only in `cloud/.runtime/` (gitignored) and never printed.

## MCP tool discovery

From Space URL, query the Gradio info endpoint:

```bash
curl -s https://<space>.ms.show/gradio_api/info | python3 -c "
import json,sys
info=json.load(sys.stdin)
for name,ep in info.get('named_endpoints',{}).items():
    print(f'{name}: {[p[\"parameter_name\"] for p in ep[\"parameters\"]]}')
"
```

Or read `cloud/configs/page.txt` for spaces that document MCP tools.

## Current MCP resources

| Resource ID | Space | Tool | Auth |
|-------------|-------|------|------|
| `modelscope-voxcpm2-demo` | openbmb-voxcpm2-demo | `generate_tts_audio` | None |

## Adapter source

`cloud/clients/tts_client/requests/mcp_streamable_http_request.py`

- `McpStreamableHttpRequest.api_format` = `"mcp_streamable_http"`
- Registered in `cloud/clients/tts_client/requests/factory.py`
- Validation in `cloud/clients/tts_client/config.py` (`_validate_mcp_data_spec`)
