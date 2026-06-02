# Pixel Soul Manga

本上下文记录 Pixel Soul Manga 的产品协议语言。它只定义业务概念词汇，不记录具体实现、消息字段或代码结构。

## Language

**AI Session**:
一次 Client 与 Server 之间持续语音交互的业务会话。一个 AI Session 由 `session_start` 开启，绑定到一个当前 WebSocket connection，直到任一方关闭 session 或连接断开。
_Avoid_: chat page, cloud session

**Turn**:
一次由 Server 识别出的有效人声输入开始、并由 Server 输出文本和音频直至完成或被新 turn 取代的交互轮次。同一 AI Session 内后续业务以最新 turn 为准。
_Avoid_: request, utterance, job

**Turn New**:
Server 识别到新的有效人声输入后宣布新 Turn 的强边界。`Turn New` 隐式取代尚未完成的旧 Turn，后续文本和音频都归属于新的 Turn。
_Avoid_: input final, turn start, implicit cancel

**Output Text**:
Server 下发的可显示文本。它不定义 binary audio frame 的边界或同步关系；文本显示和音频播放的时间协调由 Server 输出策略决定。
_Avoid_: output frame notice, audio metadata, audio boundary

**Wake Start**:
Client 在 AI Session active 后、本地唤醒发生时通知 Server 可进行冷启动或预热的业务信号。Wake Start 不开启 AI Session，不开启 Turn，也不定义 binary audio frame 的边界。
_Avoid_: hello, session start, input stream start

**Voice Activity**:
Client 本地判断“当前有用户语音值得上传”的业务信号。Voice Activity 只决定设备何时发布音频，不决定 Turn 边界，也不替代 Server 的 ASR final 或 endpointing。
_Avoid_: local final, turn endpoint, cloud VAD

**Local Output Interrupt**:
Client 本地停止当前播放中输出的用户动作。它只清理本地下行播放和当前 output context，不等同于 Server 侧 Turn 正常完成，也不等同于 wire protocol 的 Turn 终止请求。
_Avoid_: stop intent, turn done, output_interrupt

## Example dialogue

Dev: Server 在上一轮还没结束时识别到新的有效人声怎么办？
Domain expert: 发送 Turn New。Turn New 是强边界，旧 Turn 被新 Turn 取代，后续业务看新的 Turn。

Dev: Client 本地唤醒后需要通知 Server 做冷启动吗？
Domain expert: 发送 Wake Start。Wake Start 只表达本地唤醒已发生，不创建 AI Session，不创建 Turn，也不替代后续 binary audio。

Dev: 文本消息是否必须作为后续音频 binary frame 的 metadata？
Domain expert: 不需要。Client 接收文本用于显示，接收音频用于播放，二者的同步性由 Server 输出策略自行控制。

Dev: KEY 单击停止正在播放的回复叫什么？
Domain expert: 叫 Local Output Interrupt。它是 Client 本地 UX 控制，不是 Turn Done，也不是 Stop Intent。
