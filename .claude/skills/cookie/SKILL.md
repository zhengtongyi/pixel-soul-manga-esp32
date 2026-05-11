---
name: cookie
description: "Cookie 登录态提取 Skill"
---

# Cookie 登录态提取 Skill

## 触发条件

当 TTS/ASR/MCP 服务返回 `401`、`403 "Please login first"` 或 `{"Success": false, "Code": "10011402001"}` 时，说明该 Space 需要登录态 cookie。

## 流程

### 1. 用户导出 cookie 文件

在浏览器中导出 Netscape 格式 cookie：

- **Chrome/Edge**：安装 "EditThisCookie" 或 "cookies.txt" 扩展 → 导出为 Netscape 格式
- **Firefox**：内置支持，开发者工具 → Storage → Cookies → 右键导出
- 将文件保存为 `cloud/configs/cookies.txt`

### 2. 发现目标主机

```bash
python cloud/tools/parse_cookies.py --discover modelscope
```

输出所有含 `modelscope` 域名的 cookie 主机列表。

### 3. 提取并写入 .env

```bash
# 单主机（无登录服务）
python cloud/tools/parse_cookies.py \
  --target-host openbmb-voxcpm2-demo.ms.show

# 多主机（需登录服务，同时提取主站 + Space cookie）
python cloud/tools/parse_cookies.py \
  --target-host www.modelscope.cn \
  --target-host qwen-qwen3-tts.ms.show \
  --output-env cloud/.runtime/qwen3_cookie.env

# 附带快速探测
python cloud/tools/parse_cookies.py \
  --target-host qwen-qwen3-tts.ms.show \
  --probe https://qwen-qwen3-tts.ms.show/gradio_api/mcp/
```

### 4. 加载并使用

```bash
export $(cat cloud/.runtime/qwen3_cookie.env)
```

然后正常使用 `TtsClient`，适配器会自动从环境变量读取 Cookie 头。

## 安全规则

- **绝不打印 cookie 值**：脚本只输出域名和 cookie 名称，值仅写入 `.env` 文件
- **输出到 gitignored 目录**：`.env` 文件写入 `cloud/.runtime/`，已在 `.gitignore` 中排除
- **不读取浏览器数据库**：不从 Chrome/Firefox profile 直接读取，只解析用户手动导出的文件
- **不读密码管理器**：不触碰系统凭据存储

## 关键文件

| 文件 | 用途 |
|------|------|
| `cloud/tools/parse_cookies.py` | Netscape cookie 解析、过滤、写入 .env |
| `cloud/configs/cookies.txt` | 用户导出的 cookie 文件（不提交 git） |
| `cloud/.runtime/*.env` | 生成的 cookie 环境变量（不提交 git） |

## 环境变量命名约定

| env 变量名 | 使用者 |
|-----------|--------|
| `MODELSCOPE_COOKIE` | 所有 `cookie_env: "MODELSCOPE_COOKIE"` 的资源（Qwen3-TTS 等） |

## 示例：Qwen3-TTS 完整登录流程

```bash
# 1. 用户将浏览器 cookie 导出到 cloud/configs/cookies.txt
# 2. 提取
python cloud/tools/parse_cookies.py \
  --target-host www.modelscope.cn \
  --target-host qwen-qwen3-tts.ms.show \
  --output-env cloud/.runtime/qwen3_cookie.env
# 输出: Found 20 cookies: (名称列表，无值)

# 3. 加载
export $(cat cloud/.runtime/qwen3_cookie.env)

# 4. 使用
python -c "
from clients.tts_client import TtsClient
from clients.agent_client import ResourceResolver
c = TtsClient(ResourceResolver('cloud/configs/resources.json'),
              resource_id='qwen3-tts-voice-design',
              metadata={'voice_description': 'A cheerful young female voice'})
r = c.synthesize('你好')
print(r.audio_url)
"
```
