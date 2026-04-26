# Assets

该目录用于存放项目资源文件。

建议结构：

```text
assets/
  sprites/   # 1bit 角色 sprite
  icons/     # 1bit 图标
  audio/     # WAV 音效
  fonts/     # 字体资源
```

资源约束：

- 角色建议 64×64 或 96×96。
- 图标建议 16×16 或 24×24。
- 音效应尽量短，优先 mono WAV。
- 不建议使用整屏复杂图片作为 UI 主体。
