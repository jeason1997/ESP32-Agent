# ESP32 Agent

面向 ESP32 系列的设备端智能体，当前固件仅在 **ESP32-C3（4 MB Flash）** 上验证。开发板通过 WiFi 请求 DeepSeek，管理对话、执行工具调用、运行 Lua，并生成画面和解码音频。

**ESP32 Agent Simulator** 是开发阶段的外设模拟器。Windows 通过 USB 模拟键盘、屏幕、摄像头、麦克风和扬声器，并向板子提供连接参数和时间。电脑端不访问模型服务，也不执行 Lua。

## 实板输出

![ESP32-C3 运行 Lua 后输出的海上日落，240×240 像素](docs/sun.png)

上图由开发板运行 [sun.lua](examples/sun.lua) 逐行绘制。连接已刷写的 COM4 开发板，执行 `python -X utf8 tests/board.py --preview` 可离线重新导出，测试会重启设备。也可以在模拟器中打开 [bounce.lua](examples/bounce.lua) 查看多帧动画。

## 开始使用

接上已刷入配套固件的开发板，双击 Start.cmd。默认串口 COM4。如果端口不同，选好后点「恢复记录」。首次使用在「连接设置」填写 WiFi 和密钥。启动只读板端会话，不打开相机、麦克风或调用付费服务。

- Enter 发送，Shift + Enter 换行。发送后清空输入框。等待回复时可以先写下一句。
- 在普通聊天里说「画一颗 8×8 的红心，白底」即可触发绘图。「绘图」按钮强制使用绘图工具。屏幕默认 240×240，可修改宽高后点击「应用尺寸」。指定画布尺寸优先，预览只缩小，点击成图打开原文件。
- 「Lua 脚本」显示最近一次加载的源码。可打开 examples 下的静图或动画，编辑宽高和源码后点「在设备上运行」。也可直接重放板上最后一次成功绘图。两者都不需要联网。结果按时间戳保存在 output，包含 Lua、原尺寸 BMP 帧和朗读 WAV。
- 「选择图片」或「摄像头拍照」生成最长边 640 像素、最多 48 KiB 的 JPEG。附件随下一次文字或麦克风提问发送一次。板端分片编码并上传。
- 点击「麦克风」，等提示后说话。C3 对 16 kHz 单声道音频检测停顿，约 0.78 秒静音后发送，约 5 秒无语音放弃，最长 15 秒。可手动结束。尚未启用离线唤醒词。
- 「朗读回答」让板子在收到文字后请求 TTS，优先流式解码 Opus，必要时回退 PCM。电脑播放 24 kHz 单声道 PCM。「停止朗读」只停止播放。绘图成功时跳过朗读。

## 会话与数据

默认只有一个会话。C3 在独立的 dialog 分区循环保存最近 32 轮文字，每轮问题、回答分别占 1024、2048 字节空间，过长会截断。启动时恢复记录，每次请求携带最近 6 轮文字。重新接线后可点「恢复记录」。旧固件的内存记录无法迁移。

板端另存最后一次成功的脚本和画布尺寸，用于查看及离线重放。历史上下文只含文字，不会自动把旧图片、录音或脚本全文发给模型。修改旧图时模型可能重绘，精确编辑可用 Lua 编辑器。

联网请求会产生 API 费用，工具结果回传、重试、历史、识图、ASR 和 TTS 都可能增加用量。Windows 使用 DPAPI 保存连接配置，USB 下发时为明文，只连接可信设备。密钥不写入会话。板端会话、脚本和电脑输出文件未加密。录音暂存在 capture 分区，请求后擦除有效范围，突然掉电可能留下内容。全片擦除会丢失会话。

## 板端实现

1. main/simulator.c 接收 USB 帧，管理 WiFi、TLS 和 HTTP。main/history.h 读写 NVS 并构造历史。
2. main/tools.h 为 deepseek-flash 发送系统提示、屏幕尺寸、历史、用户输入和 main/schema.h 的工具定义。普通聊天由模型决定是否调用 run_lua 或 get_device_status。设备工具可读 WiFi 信号、空闲堆和开机时间。
3. 板子解析结构化 tool_calls，校验参数。在 main/display.c 内创建独立 Lua 5.4 状态，先记录图元，成功后逐行生成 BMP。工具结果返回模型生成文字。首次绘图调用报错时允许携带报错修正一次。
4. main/program.h 管理脚本上传和重放。main/mic.h、speech.h、audio.h 分别处理录音、Opus 和 PCM。接真实硬件时仍需替换 USB 输入输出及配置下发，并接入对应驱动。

### Lua 接口

画布每边 1–1024，坐标从左上角 (0,0) 开始，颜色使用 0xRRGGBB。可用 width、height、math、ipairs、rgb(r,g,b)。没有文件、系统、网络、模块加载或任意硬件访问接口。

| 调用 | 功能 |
| --- | --- |
| clear(c) | 填充背景 |
| pixel(x,y,c) | 单个像素 |
| line(x1,y1,x2,y2,c) | 直线 |
| rect(x,y,w,h,c) 或 fill_rect | 实心矩形 |
| circle(x,y,r,c) 或 fill_circle | 空心圆或实心圆 |
| show(ms) | 提交一帧，下一帧从黑底开始，间隔 0–1000 毫秒。末帧自动提交 |

源码最多 4096 字节，Lua 分配上限 32 KiB，约 50 万条指令，执行时间钩子限制 1.2 秒，不含输出时间。建议总计不超过 1500 个图元，最多 24 帧且 BMP 总量不超过 4 MiB。动画实际速度受 USB 吞吐影响。

## 构建与测试

Windows 使用 Python 3.13（含 Tk），新环境运行 python -m pip install -r requirements.txt。另需安装 esptool 5.x 用于烧录。WSL Ubuntu 使用 ESP-IDF 5.3.5，已配置 IDF_PATH 或通过用户目录下的 esp/esp-idf/export.sh 加载。Lua 和 Opus 源码包与许可在 components 下。

在项目目录的 PowerShell 运行以下命令。编译缓存放在 .build，固件放在 bin。确认目标串口后再刷写，命令会覆盖引导程序、分区表和应用。

~~~powershell
wsl -d Ubuntu -- bash build.sh
.\flash.cmd COM4
~~~

测试默认使用 COM4，板端测试使用独立 test 命名空间。实板脚本会重启设备，运行前请等待 GUI 请求结束。

~~~powershell
python -X utf8 tests/screen_ui.py
python -X utf8 tests/test_camera.py
python -X utf8 tests/board.py
~~~

以下两项使用真实 API 并计费。语音测试使用本地示例 WAV，缺失时由 Windows SAPI 生成，静音接收，电脑端禁止 Python 网络连接。

~~~powershell
python -X utf8 tests/board.py --online
python -X utf8 tests/mic_latency.py
~~~
