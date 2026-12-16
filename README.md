# ESP32 Agent

面向 ESP32 系列的设备端智能体，当前固件仅在 **ESP32-C3（4 MB Flash）** 上验证。开发板通过 WiFi 请求 DeepSeek，管理对话、执行工具调用、运行 Lua，并生成画面和解码音频。

**ESP32 Agent Simulator** 是开发阶段的外设模拟器。Windows 通过 USB 模拟键盘、屏幕、摄像头、麦克风和扬声器。板子开机自动联网，通过 SNTP 独立校时。电脑不下发时间，不查询设备所需的外部数据，不调用模型或执行 Lua。

## 实板输出

![板端 Lua 绘制的海岬灯塔](docs/coast.png)

![板端月夜狐狸](docs/moon-fox.png)

[月夜狐狸](examples/moon-fox.lua) 和 [海岬灯塔](examples/coast.lua) 用渐变、半透明光晕、多边形和曲线分层绘制。执行 `python -X utf8 tests/shapes.py --preview` 可检查像素并重新生成预览。

![ESP32-C3 运行 Lua 后输出的海上日落，240×240 像素](docs/sun.png)

上图由开发板运行 [sun.lua](examples/sun.lua) 逐行绘制。连接已刷写的 COM4 开发板，执行 `python -X utf8 tests/board.py --preview` 可离线重新导出，测试会重启设备。也可以在模拟器中打开 [bounce.lua](examples/bounce.lua) 查看多帧动画。

## 开始使用

接上已刷入配套固件的开发板，双击 Start.cmd。默认串口 COM4。如果端口不同，选好后点「恢复记录」。首次使用在「连接设置」手动填写 WiFi 和密钥，点「写入 ESP32」。以后只在更换配置时重填。启动只读板端会话，不打开相机、麦克风或调用付费服务。

- 「设备状态」直接读取板端日期、时间、芯片温度、网络和内存等信息。时区为北京时间 UTC+8。未同步时状态显示未同步，联网请求等待 SNTP 校时，超时后报错，不借用电脑时钟。校时需要 DNS 和 UDP 123。
- 右上角选择海星女声或暗潮男声，也可以说「以后用男声回答」。选择保存在设备上，Opus 和 PCM 使用同一音色。
- Enter 发送，Shift + Enter 换行。发送后清空输入框。等待回复时可以先写下一句。
- 在普通聊天里说「画一颗 8×8 的红心，白底」即可触发绘图。「绘图」按钮强制使用绘图工具。模拟器确认完整图像和画布尺寸并完成绘制后才会回复成功。普通聊天若只返回常见的绘图完成话术，板端会补调一次绘图工具。屏幕默认 240×240，可修改宽高后点击「应用尺寸」。指定画布尺寸优先，预览只缩小，点击成图打开原文件。
- 「Lua 脚本」显示最近一次加载的源码。可打开 examples 下的静图或动画，编辑宽高和源码后点「在设备上运行」。也可直接重放板上最后一次成功绘图。两者都不需要联网。结果按时间戳保存在 output，包含 Lua、原尺寸 BMP 帧和朗读 WAV。
- 「选择图片」或「摄像头拍照」生成最长边 640 像素、最多 48 KiB 的 JPEG。附件随下一次文字或麦克风提问发送一次。板端分片编码并上传。
- 点击「开始录音」，显示「正在录音」后说话。板端结合 WebRTC VAD、约 1.5 秒的动态底噪窗口与近 5 帧中的至少 3 帧有效人声判断是否继续录音，检测到连续语音后才开始计算句尾停顿，默认 1.8 秒，可选 1.2 或 2.7 秒。约 8 秒未检测到语音就结束。可提前点「结束并发送」，也可取消自动发送切换为手动模式。最长 119.94 秒。按下时即启动麦克风，16 kHz 单声道 PCM 从第一帧起排队等待板端读取，停止时排空队列。麦克风启动前不采集。勾选「连续对话」并开始一次录音后，答复结束会重新启动录音。取消勾选、手动结束、停止朗读或录音超时均可退出循环。尚未启用离线唤醒词。
- 「朗读回答」让板子在收到文字后请求 TTS，优先流式解码 Opus，必要时回退 PCM。电脑播放 24 kHz 单声道 PCM。绘图后的回答也会朗读。「停止朗读」停止本地播放并在传输期间通知板子取消语音请求。网络连接中的取消需等待当前阻塞调用返回。

## 录音链路

参考[小智的音频服务](https://github.com/78/xiaozhi-esp32/blob/main/main/audio/audio_service.h)，采用 16 kHz 单声道、60 ms 一帧、复杂度 0、VBR 和 DTX。每两个 30 ms 的输入块交给板端 libopus，目标码率 16 kbps。libogg 负责分页和校验。板端按编码器延迟设置预跳过并补齐尾帧，录音结束后向 [DeepSeek ASR](https://api-docs.deepseek.com/zh-cn/guides/asr/) 提交完整的 Ogg Opus 文件。压缩减少上传字节数，ASR 仍按录音时长计费。

连接 COM4，运行 `python -X utf8 tests/opus_capture.py 3998`，即可用测试信号离线检查最长录音。测试专用串口指令只回传当次测试的 Ogg 文件到 logs/test/capture.ogg。可用 `ffmpeg -v error -xerror -i logs/test/capture.ogg -f null -` 验证完整解码。

## 会话与数据

默认只有一个会话。C3 在独立的 dialog 分区循环保存最近 32 轮文字，每轮问题、回答分别占 1024、2048 字节空间，过长会截断。启动时恢复记录，每次请求按顺序带上最近 6 轮文字问答，不按主题过滤。系统提示要求优先回答当前问题。重新接线后可点「恢复记录」。旧固件的内存记录无法迁移。

板端另存最后一次成功的脚本和画布尺寸，用于查看及离线重放。历史上下文只含文字，不会自动把旧图片、录音或脚本全文发给模型。明确追问或修改时，模型可调用 recall_drawing 按需取回本版最近一次 AI 绘图源码。用户明确需要检查或修正造型时，模型可设置 inspect=true，板端重绘首帧并附上最长边 64 像素的 PNG 预览，会产生图片输入费用。动态内容可能随重绘时间变化。手动运行的脚本不可通过这个工具取回。

联网请求会产生 API 费用，工具结果回传、重试、历史、识图、ASR 和 TTS 都可能增加用量。首次配置通过 USB 明文传输，仅连接可信设备。WiFi 和 API 密钥保存在板端独立的 connection 命名空间，未启用 Flash 加密，丢失或转交设备前应擦除配置。密钥不写入会话。板端会话、脚本和电脑输出文件未加密。录音由 ESP32 编码，前 24 KiB 暂存在 RAM，超出部分按需写入 capture 分区，上传结束后擦除已写范围，突然掉电可能留下内容。全片擦除会丢失会话。

## 板端实现

1. main/agent.c 接收 USB 帧，管理 WiFi、TLS 和 HTTP。main/history.h 读写 NVS 并构造历史。
2. main/tools.h 为 deepseek-flash 发送系统提示、屏幕尺寸、历史、用户输入和 main/schema.h 的工具定义。日常聊天提供简版工具列表，模型通过 answer 返回纯文字。prepare_drawing 按需加载 run_lua 说明，直接点绘图可省去这轮请求。io_help 只返回指定的外设说明。main/device.h 管理连接配置、校时、芯片温度和设备状态。
3. 板子解析结构化 tool_calls，校验参数。在 main/display.c 内创建独立 Lua 5.4 状态，先记录图元，成功后逐行生成 BMP。显示端确认后板端直接报告成功。首次绘图调用报错时允许携带报错修正一次。
4. main/program.h 管理脚本上传和重放。main/mic.h、speech.h、audio.h 分别处理录音、Opus 和 PCM。接真实硬件时仍需替换 USB 输入输出，并接入对应驱动。

### 外设控制

在普通文字或语音对话中说「点亮板载灯」「让 GPIO8 每秒闪一次」「关闭板载灯」「读取 GPIO0 的 ADC 原始值」。板型接线和可用引脚在 [board.h](main/board.h) 配置，当前为 SuperMini。模拟器在日志中显示 IO Lua 和 IO OK 或 IO ERR，只有文字回答不代表硬件执行成功。普通对话允许模型直接执行 run_io，操作前没有人工确认。图片输入不开放硬件写入。仅用于可信输入和已确认接线的开发板，避免将执行器或危险负载直接交给模型控制。

[外设 Lua](main/io.c) 与绘图隔离，使用 Lua 5.4 基本语法，无标准库。一次脚本最多 2048 字节，分配上限 16 KiB，预算 8 秒，超时在调用或指令钩子处检查。用 return 返回一个数或整数数组。已执行的写入不会因后续错误撤销。GPIO 输出和 PWM 在脚本结束后保持，直到重新设置、release 或复位。事务型接口用完释放引脚，不能与持续输出共用。GPIO9 只读，USB 和 Flash 引脚不可用。

| 调用 | 约定 |
| --- | --- |
| read(p)、write(p,0或1)、input(p,pull)、release(p) | 读、写并回读、设输入并读、恢复浮空。pull 为 -1 下拉、0 浮空、1 上拉 |
| pwm(p,Hz,高电平千分比)、delay(ms) | 最多 4 路，1–9 Hz 用毫秒定时器，10–40000 Hz 用 LEDC。单次等待 1–5000 ms |
| adc(p) | ADC1，GPIO0–4，12 位原始值 |
| i2c(sda,scl) 或 i2c(sda,scl,addr,tx,n[,Hz]) | 扫描或 7 位地址写后读，10–400 kHz，默认 100 kHz |
| spi(clk,mosi,miso,cs,Hz,mode,tx) | SPI2 全双工，模式 0–3，10 kHz–10 MHz，最多 64 字节 |
| uart(txPin,rxPin,baud,tx,n) | UART1 8N1，1200–1000000，发送限 500 ms，接收等待 200 ms |
| i2s(bclk,ws,data,rate,tx 或 n) | Philips 主机，8–48 kHz，16 位立体声小端，4 字节对齐的单块读或写 |

tx 是 Lua 字节数组，n 是读取字节数，除 SPI 外单块最多 512 字节。I²S 用于短块测试，不提供持续音频流。空板断开所有外接设备后执行 python -X utf8 tests/hardware.py，可验证驱动调用与引脚占用检查。空板无法验证外设数据、波形和实际音质。

### 绘图 Lua 接口

画布每边 1–1024，坐标从左上角 (0,0) 开始，颜色使用 0xRRGGBB。可用 width、height、math、ipairs、rgb(r,g,b)、string.sub、string.byte、string.len。device() 返回只读快照，包含 year、month、day、hour、minute、second、chip_c、uptime，未同步时不提供日期时间字段。[表盘示例](examples/clock.lua) 每次执行时读取一次板端时间，未同步时只显示刻度。脚本没有文件、系统命令、网络、模块加载或任意硬件访问接口。

| 调用 | 功能 |
| --- | --- |
| clear(c) | 填充背景 |
| pixel(x,y,c) | 单个像素 |
| line(x1,y1,x2,y2,c) | 直线 |
| rect(x,y,w,h,c) 或 fill_rect | 实心矩形 |
| circle(x,y,r,c) 或 fill_circle | 空心圆或实心圆 |
| ellipse(x,y,rx,ry,c) 或 fill_ellipse | 空心或实心椭圆 |
| round_rect(x,y,w,h,r,c) | 实心圆角矩形 |
| path(d,fill,stroke,width,bottom) | 单个闭合轮廓，支持 SVG 的 M/L/Q/C/Z 和相对坐标。后三项可省略，线宽 0–12，底色形成垂直渐变。按曲率与缩放每段采样 2–32 点，每条路径最多 240 点。 |
| clip(d) / endclip() | 使用闭合路径裁剪其间的绘制。支持抗锯齿，单层，必须在 show 前结束 |
| transform(tx,ty,度数,sx,sy) | 后续 path 与 clip 先缩放再旋转平移，负缩放镜像，transform() 复位 |
| radial(cx,cy,rx,ry,中心色,边缘色) | 椭圆径向渐变 |
| shadow(cx,cy,rx,ry,c) | 椭圆阴影，边缘平滑淡出，可结合 opacity |
| polygon({x1,y1,x2,y2,...},c) | 3–128 顶点的实心多边形，支持凹形 |
| triangle(x1,y1,x2,y2,x3,y3,c) | 实心三角形 |
| arc(x,y,r,a,b,c) | 角度制圆弧，向右为 0，顺时针为正 |
| quad(x1,y1,cx,cy,x2,y2,c) | 二次贝塞尔曲线 |
| bezier(x1,y1,cx1,cy1,cx2,cy2,x2,y2,c) | 三次贝塞尔曲线 |
| gradient(x,y,w,h,c1,c2) 或 hgradient | 垂直或水平渐变 |
| glow(x,y,r,c) | 径向柔光 |
| opacity(a) 或 mix(c1,c2,t) | 设置后续绘制的不透明度或返回混合颜色，参数 0–1 |
| sprite(x,y,rows,palette,scale) | 字符串行数组和字符颜色表，未映射的字符透明，按整数缩放 |
| text(x,y,str,c,scale) | 3×5 点阵，英文字母、数字及部分标点，不含汉字 |
| show(ms) | 提交一帧，下一帧从黑底开始，间隔 0–1000 毫秒。末帧自动提交 |

[海岬灯塔](examples/coast.lua) 演示分层、透明度、光照和曲线。每条曲线、精灵、文字、渐变或多边形会占用多个绘图槽。源码最多 8192 字节，Lua 分配上限 32 KiB，约 50 万条指令，执行时间钩子限制 1.2 秒，不含输出时间。建议总计不超过 1500 个图元，最多 24 帧且 BMP 总量不超过 4 MiB。动画实际速度受 USB 吞吐影响。

## 构建与测试

Windows 使用 Python 3.13（含 Tk），新环境运行 python -m pip install -r requirements.txt。另需安装 esptool 5.x 用于烧录。WSL Ubuntu 使用 ESP-IDF 5.3.5，已配置 IDF_PATH 或通过用户目录下的 esp/esp-idf/export.sh 加载。Lua、WebRTC VAD（来自 webrtcvad-wheels 原生 C 源码）、libopus 和 libogg 源码包与许可在 components 下。

在项目目录的 PowerShell 运行以下命令。编译缓存放在 .build，固件放在 bin。确认目标串口后再刷写，命令会覆盖引导程序、分区表和应用。

~~~powershell
wsl -d Ubuntu -- bash build.sh
.\flash.cmd COM4
~~~

测试默认使用 COM4，板端测试使用独立 test 命名空间。实板脚本会重启设备，运行前请等待 GUI 请求结束。

~~~powershell
python -X utf8 tests/io_only.py
python -X utf8 tests/response.py
python -X utf8 tests/recording.py
python -X utf8 tests/screen_ui.py
python -X utf8 tests/test_camera.py
python -X utf8 tests/vad_pause.py
python -X utf8 tests/vad_noise.py
python -X utf8 tests/shapes.py
python -X utf8 tests/board.py
~~~

以下两项使用真实 API 并计费。语音测试使用本地示例 WAV，缺失时由 Windows SAPI 生成，静音接收，电脑端禁止 Python 网络连接。

~~~powershell
python -X utf8 tests/board.py --online
# 仅 SuperMini 空板，会实际操作板载灯并采样 GPIO0
python -X utf8 tests/actions.py
python -X utf8 tests/mic_latency.py
~~~
