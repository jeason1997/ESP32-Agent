# ESP32 Agent

面向 ESP32 系列的设备端智能体，当前固件仅在 **ESP32-C3（4 MB Flash）** 上验证。开发板通过 WiFi 请求所选模型，管理对话、执行工具调用、运行 Lua，并生成画面和解码音频。

ESP32 自己托管 Web 界面。浏览器负责键盘、屏幕、摄像头、麦克风和扬声器，ESP32 独立联网、校时、调用模型、管理对话、执行 Lua、处理音频和绘图。网页不需要安装前端依赖，也不加载外部脚本。

## 切换对话模型

点击输入框右侧朗读按钮旁的模型名称，选择已配置的模型。通过「管理模型与接口」编辑配置。选择保存在 ESP32 上，所有浏览器共用，切换后沿用当前会话。下一次提问会将最近的上下文和工具定义发送给所选服务。请仅使用可信服务。语音识别和朗读继续使用配网时填写的 DeepSeek 密钥，可能产生费用。

- DeepSeek Flash（默认）和 DeepSeek V4 Pro 共用原有密钥。
- 本地模型通过 Wi-Fi 直连，填写模型 ID、局域网服务的 Base URL 和独立密钥，无需转发。此电脑可通过 WiFiModel.cmd 重新启动独立的 Qwen CPU 服务，依赖同级 Qwen35-9B 目录和本机私有配置 logs/wifi-address.txt、logs/wifi.dpapi。仅限可信网络，HTTP 数据未加密。
- 两个兼容接口可分别填写 HTTPS Base URL（如 https://api.example.com/v1）、模型 ID 和独立密钥。留空保留同地址密钥，更换地址会清除旧密钥。密钥不回传浏览器。板端追加 /chat/completions，要求支持非流式工具调用和足够的上下文；图片还要求模型支持图像输入。服务异常时不会自动改用其他模型。

## 实板输出

![板端 Lua 绘制的海岬灯塔](docs/coast.png)

![板端月夜狐狸](docs/moon-fox.png)

[月夜狐狸](examples/moon-fox.lua) 和 [海岬灯塔](examples/coast.lua) 用渐变、半透明光晕、多边形和曲线分层绘制。执行 `python -X utf8 tests/shapes.py --preview` 可检查像素并重新生成预览。

![ESP32-C3 运行 Lua 后输出的海上日落，240×240 像素](docs/sun.png)

上图由开发板运行 [sun.lua](examples/sun.lua) 逐行绘制。连接已刷写的 COM4 开发板，执行 `python -X utf8 tests/board.py --preview` 可离线重新导出，测试会重启设备。

## 开始使用

1. 刷入固件后，记录刷写窗口给出的热点名和 12 位设备码。也可接入 USB 后双击 Device.cmd 或运行 `python -X utf8 access.py --port COM4` 重新查询。已配网的板子直接用显示的网址。
2. 未配置时上电自动开热点。已配置但连续约 15 秒无法连接 Wi-Fi 时也会开热点并继续重试。手机连接 ESP32-xxxxxx，密码为设备码。保留此无互联网连接，等待系统弹窗。若没有弹窗，直接用浏览器打开 http://192.168.4.1/ 。已联网时可用 `python -X utf8 access.py --portal` 临时开启配网。
3. 输入设备码、2.4 GHz 网络名称、密码和 API 密钥。更换网络可留空密钥沿用原值。设备拿到地址才保存，连接失败会尝试恢复原配置。记下新地址，切回同一局域网。正常配网成功约 45 秒后关闭热点。切换无线信道可能短暂断连，必要时重新连热点或通过 USB 查询地址。
4. 浏览器打开设备网址，输入设备码。只需开发板供电，不依赖电脑常驻服务。点顶部连接状态可重新读取记录。同一时间仅处理一项交互，外设后台任务独立运行。
5. 局域网 HTTP 页面可以打字、上传图片、播放声音和下载绘图。浏览器可能限制实时录音和拍照。Windows 双击 Start.cmd 可通过 USB 读取地址和设备码并打开回环入口，保留终端窗口。回环端口 8765 只监听本机，从项目加载静态网页，WebSocket 直通 ESP32。摄像头和麦克风需授予浏览器权限。

- 浏览器按站点保存设备码、音频偏好、麦克风与屏幕尺寸。设置里可忘记设备码。音色、对话、执行代码由设备保存。打开网页不会自动录音。
- 「任务」按名称分行显示，可新建、改名、暂停、继续和结束单个外设 Lua 任务。AI 创建时会提供简短名称，手动新建可选填。手动名称按脚本内容缓存在板端的 32 个槽位中，发生冲突时由新名称覆盖。刷新可同步其他客户端的修改。展开「资源详情」可查看内存，点击代码编号从板端读取当前任务源码。对话中修改运行任务时，模型通过 lua_jobs 的 edit 读取目标源码，再提交完整替换脚本。多个任务并存时建议明确任务编号。模型修改和网页「替换并重新运行」都会先检查 Lua 语法，再停止原任务、以新编号启动并存档。语法错误保留旧任务，运行时错误不会自动回滚。管理任务，不需要互联网。点击刷新可查看编号、状态、运行时间、使用过的引脚、对应的历史代码编号和最近结束的结果。每个任务的 RAM 估算包含预留栈、Lua 当前堆、任务结构、源码与输出缓冲区，不含分配器开销、FreeRTOS 控制块和共享驱动。Lua 峰值单列，不重复相加。未统计 CPU 占用率。也可以让 AI 查询或按编号管理任务。点击「全部停止」请求终止所有后台任务并释放 PWM、脉冲和渐变通道。
- 外设 Lua 每次启动独立的 FreeRTOS 任务，C3 单核分时调度。短查询最多等待约 60 毫秒，长任务返回编号并继续运行。启动成功仅表示已经调度，后续错误见任务管理。暂停会冻结 Lua 和剩余等待时间，保持当前输出，独立硬件波形仍会继续。正在进行的总线事务需要先返回。绘图使用单独的可取消任务，仍需等待屏幕接收确认。
- 「设置」直接读取板端日期、时间、芯片温度、网络和内存等信息。时区为北京时间 UTC+8。未同步时状态显示未同步，联网请求等待 SNTP 校时，超时后报错，不借用电脑时钟。校时需要 DNS 和 UDP 123。
- 在设置中选择海星女声或暗潮男声，也可以说「以后用男声回答」。选择保存在设备上，Opus 和 PCM 使用同一音色。
- Enter 发送，Shift + Enter 换行。发送后清空输入框。等待回复时可以先写下一句。
- 在普通聊天里说「画一颗 8×8 的红心，白底」即可触发绘图。浏览器确认完整图像和画布尺寸并完成绘制后才会回复成功。普通聊天若只返回常见的绘图完成话术，板端会补调一次绘图工具。屏幕默认 240×240，可修改宽高后点击「保存」。指定画布尺寸优先，预览只缩小，点击成图下载原文件。
- 用户消息靠右、AI 回复靠左，均不显示说话者前缀。对话执行时展开详细步骤，结束后自动折叠，点击「执行详情」可再次展开。显示实际收到的工具、网络和音频事件。重连时从板端恢复文字和代码链接，不保存临时网络和音频日志。
- 展开执行详情，点击代码链接可从 Flash 打开对应步骤的 Lua。修改后点击「在设备上执行」生成独立记录。外设代码会实际操作硬件，绘图代码可调整宽高。
- 浏览器临时显示画面和播放音频，不自动向电脑写入文件。
- 打开网页时只取最近 6 轮对话。上滑到顶部或点击「加载更早的消息」按轮次向前读取，设备最多保留 32 轮。翻页不会触发 AI 调用。
- 点击「+」可选一张图片或一个 UTF-8 文本文件，包括 TXT、Markdown、CSV、JSON、日志、Lua、Python、C/C++ 等。文本最大 16 KiB，配合键盘提问或直接发送进行概括。它会发往模型，仅作为数据，不启用工具。设备历史保留文件名、问题和回答，不保留附件原文。包含大量转义字符时可能超过请求区容量，请缩短内容。
- 「+」选择图片或点击相机拍照，生成最长边 640 像素、最多 48 KiB 的 JPEG。附件随下一次文字或麦克风提问发送一次。板端分片编码并上传。
- 点击麦克风，显示「录音中」后说话。板端结合 WebRTC VAD、约 1.5 秒的动态底噪窗口与近 5 帧中的至少 3 帧有效人声判断是否继续录音，检测到连续语音后才开始计算句尾停顿，默认 1.8 秒，可选 1.2 或 2.7 秒。约 8 秒未检测到语音就结束。可提前点「结束」，也可取消自动发送切换为手动模式。最长 119.94 秒。按下时即启动麦克风，16 kHz 单声道 PCM 从第一帧起排队等待板端读取，停止时排空队列。麦克风启动前不采集。勾选「连续对话」并开始一次录音后，答复结束会重新启动录音。取消勾选、手动结束、停止朗读或录音超时均可退出循环。尚未启用离线唤醒词。
- 「朗读回答」让板子在收到文字后请求 TTS，优先流式解码 Opus，必要时回退 PCM。电脑播放 24 kHz 单声道 PCM。绘图后的回答也会朗读。「停止朗读」停止本地播放并在传输期间通知板子取消语音请求。网络连接中的取消需等待当前阻塞调用返回。

## 录音链路

参考[小智的音频服务](https://github.com/78/xiaozhi-esp32/blob/main/main/audio/audio_service.h)，采用 16 kHz 单声道、60 ms 一帧、复杂度 0、VBR 和 DTX。每两个 30 ms 的输入块交给板端 libopus，目标码率 16 kbps。libogg 负责分页和校验。板端按编码器延迟设置预跳过并补齐尾帧，录音结束后向 [DeepSeek ASR](https://api-docs.deepseek.com/zh-cn/guides/asr/) 提交完整的 Ogg Opus 文件。压缩减少上传字节数，ASR 仍按录音时长计费。

使用诊断版固件连接 COM4，运行 `python -X utf8 tests/opus_capture.py 3998`，即可用测试信号离线检查最长录音。测试专用串口指令只回传当次测试的 Ogg 文件到 logs/test/capture.ogg。可用 `ffmpeg -v error -xerror -i logs/test/capture.ogg -f null -` 验证完整解码。

## 会话与数据

默认只有一个会话。C3 在独立的 dialog 分区循环保存最近 32 条记录（含手动执行），每轮问题、回答分别占 1024、2048 字节空间，过长会截断。启动时恢复记录，每次请求按顺序带上最近 6 轮文字问答（跳过手动执行记录），不按主题过滤。系统提示要求优先回答当前问题。点击顶部连接状态可重新读取记录。

每条记录最多保存两次执行（含绘图纠错）。scripts 分区独立保存源码，默认与测试会话分开。环形覆盖或清空会话后，链接失效，原始扇区在复用时擦除。升级到此版本必须同时刷写分区表和固件，原有分区地址不变。板端另存最后一次成功绘图用于模型按需取回。最近六轮上下文包含问答和每轮最后一个工具的精简调用与结果，按本地会话编号配对。旧记录可根据脚本索引恢复绘图及外设执行信息。不会自动把旧图片、录音或脚本全文发给模型。明确追问或修改时，模型可调用 recall_drawing 按需取回本版最近一次 AI 绘图源码。描述或检查画面时默认 inspect=true，板端重绘首帧并附上最长边 64 像素的 PNG 预览，会产生图片输入费用。动态内容可能随重绘时间变化。手动运行的脚本不可通过这个工具取回。

联网请求会产生 API 费用，工具结果回传、重试、历史、识图、ASR 和 TTS 都可能增加用量。配网热点采用 WPA2。网页和 WebSocket 使用明文 HTTP，仅在可信局域网使用，不要映射到公网。持有设备码的人可读取历史并控制外设。WiFi 和 API 密钥保存在板端独立的 connection 命名空间，未启用 Flash 加密，丢失或转交设备前应擦除配置。密钥不写入会话。板端会话、脚本和电脑输出文件未加密。录音由 ESP32 编码，前 24 KiB 暂存在 RAM，超出部分按需写入 capture 分区，上传结束后擦除已写范围，突然掉电可能留下内容。全片擦除会丢失会话。

## 板端实现

1. main/web.h 和 main/portal.h 负责 HTTP、WebSocket、热点、DNS 和配网。main/agent.c 复用 WebSocket 与 USB 的板端命令处理。main/history.h 读写 NVS 并构造历史。
2. main/tools.h 为当前模型 发送系统提示、屏幕尺寸、历史、用户输入和 main/schema.h 的工具定义。日常聊天提供简版工具列表，模型可直接返回文字，也可按当前请求选择工具。prepare_drawing 按需加载 run_lua 说明。io_help 只返回指定的外设说明。main/device.h 管理连接配置、校时、芯片温度和设备状态。
3. 板子解析结构化 tool_calls，校验参数。在 main/display.c 内创建独立 Lua 5.4 状态，先记录图元，成功后逐行生成 BMP。显示端确认后板端直接报告成功。首次绘图调用报错时允许携带报错修正一次。
4. main/program.h 管理脚本上传和重放。main/mic.h、speech.h、audio.h 分别处理录音、Opus 和 PCM。接真实硬件时仍需替换 USB 输入输出，并接入对应驱动。

### 多任务

两个独立的外设脚本可以在不同引脚上各自执行，例如通过「任务 → 新建 Lua 任务」分别启动以下代码。确认接线后使用，示例仅输出数字电平和 PWM。

~~~lua
while true do
    write(8,0)
    delay(250)
    write(8,1)
    delay(700)
end
~~~

~~~lua
while true do
    for level=50,100,5 do
        pwm(4,50,level)
        delay(80)
    end
end
~~~

新任务接管已占用的输出引脚会请求停止原任务。读取不会接管。任务编号只在当前开机期间有效，断电后仅保留执行记录，恢复记录不会自动驱动外设。保持独立供电时，关闭网页不影响外设任务。AI 可在一次 run_io 调用中提供 code 与 parallel 两段独立脚本。lua_jobs 通过 list、pause、resume、stop 操作管理任务。

### 外设控制

在普通文字或语音对话中说「点亮板载灯」「让 GPIO8 每秒闪一次」「关闭板载灯」「读取 GPIO0 的 ADC 原始值」。板型接线和可用引脚在 [board.h](main/board.h) 配置，当前为 SuperMini。网页在日志中显示 可点击的外设代码链接和 IO OK 或 IO ERR，只有文字回答不代表硬件执行成功。普通对话允许模型直接执行 run_io，操作前没有人工确认。图片输入不开放硬件写入。仅用于可信输入和已确认接线的开发板，避免将执行器或危险负载直接交给模型控制。

[外设 Lua](main/io.c) 与绘图隔离，使用 Lua 5.4 基本语法，无标准库。一次脚本最多 2048 字节，分配上限 16 KiB，最多 3 个外设任务同时运行，实际取决于剩余内存。循环没有累计等待和总时长限制，纯计算循环也会定期让出 CPU。用 return 返回一个数或整数数组。脚本出错或中断时释放本次更改的输出引脚，已经发送的总线数据无法撤销。GPIO 输出和 PWM 在脚本结束后保持，直到重新设置、release 或复位。事务型接口用完释放引脚，不能与持续输出共用。GPIO9 只读，USB 和 Flash 引脚不可用。

| 调用 | 约定 |
| --- | --- |
| read(p)、write(p,0或1)、input(p,pull)、release(p) | 读、写并回读、设输入并读、恢复浮空。pull 为 -1 下拉、0 浮空、1 上拉 |
| ramp(p,周期毫秒[,最小值,最大值])、duty(p) | 以 2 kHz PWM 持续平滑往返，周期 100–120000 毫秒，占空比默认 0–1000 千分比。从前一次数字输出电平开始往返。同一脚本后续改写该引脚会自动等待首周期完成，已经过去的时间计入周期。读取占空比、其他任务和其他引脚不受此等待影响。duty 读取硬件 PWM 占空比。例如 `ramp(8,4000)` 每 4 秒呼吸一次，不需要 Lua 死循环 |
| pulse(p,高毫秒,低毫秒) | 后台持续输出，两段各 1–60000 毫秒，与 PWM 共用通道。例：`pulse(8,800,800)` 持续慢闪，`write(8,1)` 停止并熄灭 SuperMini 板载灯。复位后停止 |
| pwm(p,Hz,高电平千分比)、delay(ms) | 最多 4 路，1–9 Hz 用毫秒定时器，10–40000 Hz 用 LEDC。单次等待 1–86400000 ms |
| adc(p) | ADC1，GPIO0–4，12 位原始值 |
| i2c(sda,scl) 或 i2c(sda,scl,addr,tx,n[,Hz]) | 扫描或 7 位地址写后读，10–400 kHz，默认 100 kHz |
| spi(clk,mosi,miso,cs,Hz,mode,tx) | SPI2 全双工，模式 0–3，10 kHz–10 MHz，最多 64 字节 |
| uart(txPin,rxPin,baud,tx,n) | UART1 8N1，1200–1000000，发送限 500 ms，接收等待 200 ms |
| i2s(bclk,ws,data,rate,tx 或 n) | Philips 主机，8–48 kHz，16 位立体声小端，4 字节对齐的单块读或写 |

tx 是 Lua 字节数组，n 是读取字节数，除 SPI 外单块最多 512 字节。I²S 用于短块测试，不提供持续音频流。烧入诊断版并断开所有外接设备后执行 python -X utf8 tests/hardware.py，可验证驱动调用与引脚占用检查。空板无法验证外设数据、波形和实际音质。

### 绘图 Lua 接口

画布每边 1–1024，坐标从左上角 (0,0) 开始，颜色使用 0xRRGGBB，也兼容不透明的 0xFFRRGGBB。两点路径必须指定描边，填充和裁剪轮廓至少需要三个点。可用 width、height、math、ipairs、rgb(r,g,b)、string.sub、string.byte、string.len。device() 返回只读快照，包含 year、month、day、hour、minute、second、chip_c、uptime，未同步时不提供日期时间字段。[表盘示例](examples/clock.lua) 每次执行时读取一次板端时间，未同步时只显示刻度。脚本没有文件、系统命令、网络、模块加载或任意硬件访问接口。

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

## 构建与烧录

开发环境为 Windows、Python 3.13、WSL Ubuntu 和 ESP-IDF 5.3.5。WSL 中需要已设置 IDF_PATH，或已经在用户目录下的 esp/esp-idf 安装工具链。Lua、WebRTC VAD、libopus 和 libogg 的源码包及许可在 components 下。

从项目根目录运行以下命令。构建脚本会压缩 web/index.html 并嵌入固件，编译缓存位于 .build。烧录会更新引导程序、分区表和应用。请按实际串口替换 COM4，升级前核对分区布局。

~~~powershell
python -m pip install -r requirements.txt
wsl -d Ubuntu -- bash build.sh
.\flash.cmd COM4
~~~

常规固件输出到 bin。USB 查询地址、网页交互和日常设备控制都不需要诊断版。只使用局域网网址时，访问端无需安装 Python。

## 测试说明

串口测试客户端、摄像头和音频测试辅助模块统一放在 tests 下，正式入口不依赖这些模块。安装测试依赖后从项目根目录启动脚本。网页测试使用本机 Chrome 无头运行，预览图写入 logs。实板测试默认连接 COM4，运行前请等待当前请求结束。

~~~powershell
python -m pip install -r tests/requirements.txt
# 无需开发板
python -X utf8 tests/io_only.py
python -X utf8 tests/response.py
python -X utf8 tests/recording.py
python -X utf8 tests/test_camera.py

# 读取日常记录，检查分页及网页交互，不调用模型
python -X utf8 tests/pages.py
python -X utf8 tests/screen_ui.py

# 使用测试会话，可能清空测试记录或重启开发板
python -X utf8 tests/shapes.py
python -X utf8 tests/links.py
python -X utf8 tests/board.py
~~~

以下测试会调用付费接口。请先核对设备连接和模型配置。语音测试缺少样本时会用 Windows SAPI 生成本地输入。

~~~powershell
python -X utf8 tests/document.py --online
python -X utf8 tests/chat_routing.py --online --art
python -X utf8 tests/board.py --online
python -X utf8 tests/links.py --online
python -X utf8 tests/mic_latency.py
~~~

### 诊断固件

只有诊断版会编入 USB 同步外设测试和录音回读命令。它们只接受隔离测试会话的请求，网页无法调用。诊断版输出到 bin/diagnostics，常规烧录不会选用该目录。

~~~powershell
wsl -d Ubuntu -- bash build.sh --diagnostics
.\flash.cmd COM4 --diagnostics
python -X utf8 tests/opus_capture.py 3998
python -X utf8 tests/vad_pause.py
python -X utf8 tests/vad_noise.py
~~~

下列脚本会驱动真实引脚。仅在断开外接负载的 SuperMini 空板上运行。测试会话与日常记录分开，但使用同一套真实硬件。完成后重新烧录常规固件。

~~~powershell
python -X utf8 tests/hardware.py
python -X utf8 tests/jobs.py
python -X utf8 tests/ramp_sequence.py
# 使用真实 API 并计费
python -X utf8 tests/actions.py
~~~
