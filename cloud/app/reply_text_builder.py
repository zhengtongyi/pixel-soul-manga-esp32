from __future__ import annotations

try:
    from common.reply_text_builder import *  # noqa: F401,F403
except ModuleNotFoundError:
    from cloud.common.reply_text_builder import *  # noqa: F401,F403
