import os, io, struct, zlib, time, threading, voice
from pathlib import Path
import tkinter as tk
from tkinter import ttk, filedialog
import serial, camera, json, uuid
from serial.tools.list_ports import comports
from PIL import Image, ImageTk, ImageOps

ROOT=Path(__file__).resolve().parent
OUT=ROOT/'output'
OUT.mkdir(exist_ok=True)
HEADER=struct.Struct('<2scHI')

class Board:
    def __init__(self,port):
        self.s=serial.Serial(None,115200,timeout=90,write_timeout=5)
        self.s.port=port
        self.s.dtr=False
        self.s.rts=False
        self.s.open()
        time.sleep(.06)
        self.s.reset_input_buffer()
        while self.s.in_waiting:self.s.read(self.s.in_waiting)
    def send(self,op,data=b''):
        self.s.write(HEADER.pack(b'C3',op.encode(),len(data),zlib.crc32(data))+data)
    def read(self,sync=False):
        h=self.s.read(HEADER.size)
        if sync:
            for _ in range(4096):
                if not h or h[:3]==b'C3H':break
                h=h[1:]+self.s.read(1)
        if len(h)!=HEADER.size:raise IOError('C3 响应超时')
        magic,op,n,crc=HEADER.unpack(h)
        if h==b'esp_backt':
            # 跳过串口中的看门狗诊断数据，重新定位帧头。
            import warnings
            warnings.warn('C3 task watchdog diagnostic on USB')
            for _ in range(8192):
                if h[:2]==b'C3' and h[2:3] in (b'M',b'!',b'R',b'A',b'P',b'E',b'V',b'I',b'U',b'S',b'F',b'u',b'a'):break
                byte=self.s.read(1)
                if not byte:raise IOError('C3 无响应')
                h=h[1:]+byte
            magic,op,n,crc=HEADER.unpack(h)
        if magic!=b'C3':raise IOError('C3 重启或数据错位')
        data=self.s.read(n)
        if len(data)!=n or zlib.crc32(data)!=crc:raise IOError('USB 数据校验失败')
        if op==b'!':raise IOError('设备 · '+data.decode())
        return op.decode(),data
    def speech_frame(self,limit):
        # 等待首包时也能响应停止；保持读取，直到板端释放本次会话。
        end=time.monotonic()+limit
        while True:
            if voice.stop.is_set() and not self.cancel_sent:
                self.send('X')
                self.cancel_sent=True
            if self.s.in_waiting>=HEADER.size:break
            if time.monotonic()>=end:
                if not self.cancel_sent:self.send('X')
                raise IOError('朗读响应超时')
            time.sleep(.012)
        return self.read()
    def cmd(self,op,data=b''):
        self.send(op,data)
        reply,result=self.read(sync=op=='H')
        if op!=reply:raise IOError('请检查 C3 固件版本')
        return result

SCREEN=ROOT/'screen.json'
def dimensions(w,h):
    if not all(type(x) is int and 1<=x<=1024 for x in (w,h)):
        raise ValueError('宽、高必须为 1 到 1024 的整数')
    return w,h

def get_screen():
    try:
        cfg=json.loads(SCREEN.read_text(encoding='utf8'))
        return dimensions(cfg['width'],cfg['height'])
    except (OSError,ValueError,KeyError,TypeError):
        return 240,240

def bmp_size(data):
    if len(data)<54:return None
    w,h=dimensions(*struct.unpack_from('<ii',data,18))
    size=54+((3*w+3)&~3)*h
    if (data[:2]!=b'BM' or struct.unpack_from('<I',data,2)[0]!=size or
        struct.unpack_from('<II',data,10)!=(54,40) or struct.unpack_from('<HHI',data,26)!=(1,24,0) or len(data)>size):
        raise IOError('BMP 文件头或长度异常')
    return size

def run(port,q,path,draw,speak,emit,mic=None,mute=False,reset=False,screen=None,
        testing=False,restore=False,script=None,replay=False,on_script=None,config=None,voice_id=None,on_voice=None,automatic=True,pause=1.8,on_phase=None):
    jpeg=b''
    if path:
        if draw:raise ValueError('绘图前请移除附件')
        if isinstance(path,bytes):jpeg=path
        else:
            with Image.open(path) as src:jpeg=camera.prepare(src)
        if not q:q='请用中文描述图片。'
    source=mic
    b=speaker=None
    try:
        b=Board(port)
        b.s.timeout=1
        try:
            hello=b.cmd('H',b'test' if testing else b'')
        except IOError:
            b.s.reset_input_buffer()
            b.s.timeout=5
            hello=b.cmd('H',b'test' if testing else b'')
        if hello!=b'C3-9':raise IOError('需要新版固件')
        dims=dimensions(*(screen or get_screen()))
        packet=struct.pack('<HH',*dims)
        if b.cmd('G',packet)!=packet:raise IOError('屏幕配置未确认')
        if reset:
            if b.cmd('N')!=b'OK':raise IOError('重置失败')
            emit('新对话 · 已清除 C3 上的历史')
            return
        b.s.timeout=48
        if config is not None:
            name,password,key=[v.encode() for v in config]
            if not (1<=len(name)<=32 and len(password)<=63 and 5<=len(key)<=175):
                raise ValueError('请检查 WiFi 名称、密码和 API 密钥')
            if b.cmd('C',bytes([len(name),len(password)])+name+password+key)!=b'OK':
                raise IOError('设备未保存配置')
            emit('已写入设备，正在连接 WiFi 并校时…')
        if voice_id is not None or restore:
            selected=b.cmd('V',(voice_id or '').encode()).decode()
            if on_voice:on_voice(selected)
            if voice_id is not None:
                emit('设备已保存音色 · '+selected)
                return
        raw=b''
        if restore:b.send('J')
        elif replay:b.send('Y')
        elif script is not None:
            raw=script.encode()
            if not 1<=len(raw)<=8192 or b'\0' in raw:raise ValueError('Lua 脚本应为 1–8192 字节')
            b.send('L',struct.pack('<HHH',*dims,len(raw)))
        else:
            if not (q or path or mic) and config is None:
                emit(b.cmd('O').decode())
                return
            ip=b.cmd('W')
            if config is not None:
                emit(b.cmd('O').decode())
                return
            emit('ESP32-C3 · WiFi '+ip.decode())
            if mic is not None:
                first=next(source,None)
                if first is None:raise ValueError('已停止，未采集到声音')
                prompt=bytes([{1.2:3,1.8:1,2.7:4}[pause] if automatic else 2])
            else:prompt=q.encode()
            if len(prompt)>2044:raise ValueError('问题过长')
            b.s.timeout=100
            b.send('D' if draw else 'Q',struct.pack('<I',len(jpeg))+prompt)
            if not mic:emit('设备正在请求 Flash…')
        frames=0
        confirmed=False
        pos=0
        stamp=uuid.uuid4().hex
        art=bytearray()
        speech=False
        idle=18
        def set_phase(text):
            if on_phase:on_phase(text)
        while True:
            if speech:
                try:op,data=b.speech_frame(idle)
                except IOError as exc:
                    if not voice.stop.is_set():emit('朗读中断 · '+str(exc))
                    break
            else:op,data=b.read()
            if op=='U':
                if source is None:raise IOError('设备意外请求麦克风数据')
                frame=first if first is not None else next(source,b'')
                first=None
                b.send('U',frame)
                continue
            if source is not None:
                source.close()
                source=None
            if op=='F':
                b.send('F',raw[pos:pos+2048])
                pos+=2048
            elif op in ('u','a'):
                emit(('\n你  ·  ' if op=='u' else 'DeepSeek · ')+data.decode())
            elif op=='K':
                if art or not frames or data!=struct.pack('<HH',w,h):
                    b.send('K')
                    raise IOError('没有收到尺寸匹配的完整画面')
                b.send('K',data)
                confirmed=True
            elif op=='S':
                w,h=struct.unpack_from('<HH',data)
                code=data[4:].decode()
                if on_script:on_script(w,h,code)
                if not restore:(OUT/(stamp+'.lua')).write_bytes(data[4:])
            elif op=='I':
                b.send('I',jpeg[pos:pos+768])
                pos+=768
            elif op=='M':
                if data==b'ASR':set_phase('识别语音…')
                elif data==b'LUA':set_phase('绘图中…')
                elif data==b'TTS':set_phase('合成语音…')
                elif data in (b'HTTP',b'DATA') and not speech:set_phase('等待回复…')
                elif data.startswith((b'OPUS ',b'PCM ')):idle=2
                status={b'TLS':'板端 TLS 握手',b'HTTP':'已发送请求',b'DATA':'正在接收响应',b'ASR':'语音识别',b'TTS':'语音合成'}
                status.update({b'REPAIR':'脚本或参数有误，正在请模型修正一次',b'CACHE':'接收偏慢，正在板上缓冲语音',b'LIVE':'实时播放模式',b'DEVICE':'get_device_status · 读取板端状态'})
                status.update({b'PREVIEW':'板端已生成复查缩略图',b'IO':'板端执行外设操作',b'RECALL':'读取上一次 AI 绘图',b'LUA':'板端执行 Lua',b'SAVE_ERROR':'板端存储失败，本次内容可能无法恢复'})
                if data==b'DRAW_RETRY':emit('设备 · 尚未出图，正在补调绘图工具…')
                elif data.startswith(b'IO '):emit('设备 · '+data.decode(errors='replace'))
                elif data==b'NO_SPEECH':emit('8 秒未检测到连续语音')
                elif data.startswith(b'MIC '):
                    _,ms,size,flash,cpu,peak,stack=data.split()
                    emit(f'录音 {int(ms)/1000:.2f} 秒 · Ogg Opus {int(size)/1024:.1f} KiB · 板端编码 {int(cpu)} ms · Flash {int(flash)//1024} KiB')
                elif data==b'MIC_RAM':emit('设备内存不足，无法启动录音编码')
                elif data.startswith(b'Rendered '):emit('设备 · '+data.decode())
                elif data.startswith(b'STAT '):
                    _,phase,ms,value,heap,stack=data.split()
                    if phase in (b'connect',b'reuse'):
                        label='首次连接' if phase==b'connect' else '复用连接'
                        emit(f'设备 · {label} {int(ms)} ms · WiFi {int(value)} dBm')
                    elif phase==b'first':
                        emit(f'设备 · Opus 首包 {int(ms)} ms')
                elif data.startswith(b'OPUS '):
                    _,samples,size,cpu=data.split()
                    emit(f'语音 {int(samples)/24000:.1f} 秒 · Opus {int(size)/1024:.1f} KiB · 板端解码 {int(cpu)} ms')
                elif data==b'FALLBACK':emit('Opus 不可用，C3 改用 PCM')
                elif data.startswith(b'PCM '):
                    _,size,read,usb,gap=data.split()
                    emit(f'语音 {int(size)/48000:.1f} 秒 · HTTPS 读取 {int(read)/1000:.1f} 秒 · 最长间隔 {int(gap)} ms')
                else:emit('设备 · '+status.get(data,'处理中'))
            elif op=='R':
                if (frames or draw) and not confirmed:raise IOError('未确认新画面，绘图未完成')
                emit('DeepSeek · '+data.decode())
                if not speak or voice.stop.is_set():break
                speech=True
                set_phase('准备朗读…')
                b.s.timeout=3
                b.cancel_sent=False
                b.send('Z')
            elif op=='v':
                if on_voice:on_voice(data.decode())
            elif op=='V':emit('你说  ·  '+data.decode())
            elif op=='A':
                if voice.stop.is_set():continue
                if not speaker:
                    set_phase('朗读中…')
                    speaker=voice.Speaker(OUT/(stamp+'.wav'),emit,mute)
                    emit('收到设备音频流')
                speaker.feed(data)
            elif op=='P':
                art.extend(data)
                if len(art)>=54:
                    size=bmp_size(art)
                    if len(art)==size:
                        with Image.open(io.BytesIO(art)) as rendered:
                            rendered.load()
                            w,h=rendered.size
                        frames+=1
                        p=OUT/f'{stamp}_{frames:02d}_{w}x{h}.bmp'
                        p.write_bytes(art)
                        art.clear()
                        emit('设备绘图完成 '+str(p) if frames==1 else '',p)
            elif op=='E':break
            else:raise IOError('未知数据类型')
        if restore:emit('已同步板端会话')
        if art:raise IOError('BMP 传输未完成')
        if speech and voice.stop.is_set():emit('已停止朗读')
        elif speaker:emit('接收完成 '+str(speaker.path))
    finally:
        if b:b.s.close()
        if source is not None:source.close()
        if speaker:speaker.close()

def gui():
    from tkinter.scrolledtext import ScrolledText
    root=tk.Tk()
    root.title('ESP32 Agent Simulator · 外设模拟器')
    root.geometry('990x760')
    root.minsize(910,650)
    bg='#eff3f6'
    ink='#132f3c'
    accent='#006f66'
    root.configure(bg=bg)
    root.option_add('*Font',('Microsoft YaHei UI',10))
    def row():
        f=tk.Frame(root,bg=bg)
        f.pack(fill='x',padx=22,pady=5)
        return f
    def button(f,label,fn,color='white'):
        btn=tk.Button(f,text=label,command=fn,bg=color,fg=ink if color=='white' else 'white',relief='flat',padx=14,pady=6,cursor='hand2')
        btn.pack(side='left',padx=(0,7))
        return btn
    top=row()
    tk.Label(top,text='ESP32 Agent Simulator',bg=bg,fg=ink,font=('Segoe UI',22,'bold')).pack(side='left')
    tk.Label(top,text='DeepSeek Flash  ·  板载 WiFi',bg=bg,fg=accent).pack(side='right')
    bar=row()
    port=tk.StringVar(value='COM4')
    ttk.Combobox(bar,textvariable=port,values=[p.device for p in comports()],width=10).pack(side='left',padx=(0,10))
    test=button(bar,'设备状态',lambda:submit('test'))
    sync=button(bar,'恢复记录',lambda:submit('restore'),ink)
    button(bar,'打开输出目录',lambda:os.startfile(OUT))
    def settings():
        win=tk.Toplevel(root)
        win.title('连接设置')
        fields=[]
        for i,label in enumerate(['WiFi 名称','WiFi 密码','DeepSeek API Key']):
            tk.Label(win,text=label).grid(row=i,column=0,padx=10,pady=10)
            e=tk.Entry(win,width=42,show='*' if i else '')
            e.grid(row=i,column=1,padx=10)
            fields.append(e)
        def save():
            if str(send['state'])=='disabled':return
            submit('config',config=[e.get() for e in fields])
            win.destroy()
        tk.Label(win,text='仅首次或更换配置时填写。设备 Flash 未加密。').grid(row=3,columnspan=2)
        tk.Button(win,text='写入 ESP32',command=save).grid(row=4,column=1,pady=10)
    button(bar,'连接设置',settings)
    speak=tk.BooleanVar(value=True)
    tk.Checkbutton(bar,text='朗读回答',variable=speak,bg=bg,fg=ink).pack(side='right')
    voices={'海星 · 女声':'stella','暗潮 · 男声':'tide'}
    voicebox=ttk.Combobox(bar,values=list(voices),state='readonly',width=12)
    voicebox.pack(side='right',padx=4)
    voicebox.bind('<<ComboboxSelected>>',lambda e:submit('voice',voice_id=voices[voicebox.get()]))
    def update_voice(v):
        voicebox.set(next((k for k,val in voices.items() if val==v),v))
    devices=row()
    tk.Label(devices,text='录音设备',bg=bg,fg=ink).pack(side='left')
    names=voice.inputs()
    selected=tk.StringVar(value=next((n for n in names if 'AirPods' in n),'系统默认输入'))
    sourcebox=ttk.Combobox(devices,state='readonly',textvariable=selected,values=list(names),width=36)
    sourcebox.pack(side='left',padx=10)
    auto=tk.BooleanVar(value=True)
    autocheck=tk.Checkbutton(devices,text='停顿后发送',variable=auto,bg=bg,fg=ink)
    autocheck.pack(side='left')
    pausebox=ttk.Combobox(devices,state='readonly',values=['1.2 秒','1.8 秒','2.7 秒'],width=7)
    pausebox.current(1)
    pausebox.pack(side='left',padx=4)
    continuous=tk.BooleanVar(value=False)
    def continuous_changed():
        if continuous.get():auto.set(True)
    tk.Checkbutton(devices,text='连续对话',variable=continuous,command=continuous_changed,bg=bg,fg=ink).pack(side='left')
    autocheck.config(command=lambda:None if auto.get() else continuous.set(False))
    tk.Label(devices,text='最长约 120 秒',bg=bg,fg=accent).pack(side='left')
    area=tk.Frame(root,bg='white')
    area.pack(fill='both',expand=True,padx=22,pady=10)
    log=ScrolledText(area,wrap='word',width=40,height=8,relief='flat',padx=14,pady=14,fg=ink,spacing3=6)
    log.pack(side='left',fill='both',expand=True)
    panel=tk.Frame(area,bg='#dde9ec',width=380)
    panel.pack(side='right',fill='both',expand=True)
    screen_size=list(get_screen())
    picture=[None]
    last_picture=[None]
    caption=tk.Label(panel,bg='#dde9ec',fg=ink)
    caption.pack(side='bottom',pady=6)
    stage=tk.Canvas(panel,highlightthickness=0,bg='#dde9ec',width=365,height=260)
    stage.pack(fill='both',expand=True)
    cfg=row()
    tk.Label(cfg,text='模拟屏幕   宽',bg=bg,fg=ink).pack(side='left')
    fields=[]
    for i,value in enumerate(screen_size):
        if i:tk.Label(cfg,text='高',bg=bg,fg=ink).pack(side='left')
        e=ttk.Entry(cfg,width=6)
        e.insert(0,str(value))
        e.pack(side='left',padx=8)
        fields.append(e)
    def redraw(event=None):
        w,h=screen_size
        cw,ch=max(stage.winfo_width(),1),max(stage.winfo_height(),1)
        ratio=min(1,max(1,cw-16)/w,max(1,ch-16)/h)
        dw,dh=max(1,round(w*ratio)),max(1,round(h*ratio))
        x,y=(cw-dw)//2,(ch-dh)//2
        stage.delete('all')
        stage.create_rectangle(x,y,x+dw,y+dh,fill='#121b26',outline='')
        label=f'屏幕 {w} × {h}'
        if picture[0] is not None:
            image=picture[0].copy()
            image.thumbnail((dw,dh),Image.Resampling.LANCZOS)
            stage.image=ImageTk.PhotoImage(image)
            stage.create_image(x+(dw-image.width)//2,y+(dh-image.height)//2,image=stage.image,anchor='nw')
            label+=f'   ·   图 {picture[0].width} × {picture[0].height}'
            if last_picture[0]:label+='   ·   点击打开'
        if ratio<1:label+='   ·   缩略'
        caption.config(text=label)
        stage.config(cursor='hand2' if last_picture[0] else '')
    stage.bind('<Configure>',redraw)
    stage.bind('<Button-1>',lambda e:os.startfile(last_picture[0]) if last_picture[0] else None)
    def apply_screen():
        try:
            w,h=dimensions(*(int(e.get()) for e in fields))
            tmp=SCREEN.with_suffix('.tmp')
            tmp.write_text(json.dumps(dict(width=w,height=h)),encoding='utf8')
            tmp.replace(SCREEN)
        except (ValueError,OSError) as exc:
            show('屏幕设置未保存，请检查宽高（1–1024）及写入权限。')
            return
        screen_size[:]=[w,h]
        redraw()
        show(f'已保存屏幕 {w} × {h}，每次请求前自动同步到板端。')
    applybtn=button(cfg,'应用尺寸',apply_screen)
    tk.Label(cfg,text='新图默认使用屏幕尺寸，指定尺寸时保留原图。',bg=bg,fg=accent).pack(side='left')
    def show(msg,p=None):
        log.config(state='normal')
        if msg is None:log.delete('1.0','end')
        elif msg:log.insert('end',msg+'\n')
        log.see('end')
        log.config(state='disabled')
        if p:
            with Image.open(p) as src:
                picture[0]=ImageOps.exif_transpose(src).copy()
                last_picture[0]=p if isinstance(p,Path) else None
                redraw()
    show('设备自动保存最近 32 轮文字，继续对话时使用最近 6 轮。\n输入问题后按 Enter 发送，Shift + Enter 换行。\n附图后可直接发送。输入「给我画一张 8×8 像素画」即可出图。\n点「开始录音」，说完停顿后自动发送。勾选「连续对话」会在回答后再次录音，取消勾选可退出。图片与录音会发往 DeepSeek。')
    path=tk.StringVar()
    attach=row()
    attachment=[b'']
    def accept(data,label):
        attachment[0]=data
        with Image.open(io.BytesIO(data)) as pic:
            desc=f'{label[:20]}  ·  {pic.width} × {pic.height}  ·  {len(data)/1024:.1f} KiB'
        path.set(desc)
        show('已附上 '+desc,io.BytesIO(data))
    def clear():
        attachment[0]=b''
        path.set('')
        last_picture[0]=None
        picture[0]=None
        redraw()
    def choose():
        p=filedialog.askopenfilename(filetypes=[('图片','*.png *.jpg *.jpeg *.webp *.bmp')])
        if p:
            try:
                with Image.open(p) as src:accept(camera.prepare(src),Path(p).name)
            except Exception as exc:show('无法打开图片 '+str(exc))
    cam=button(attach,'摄像头拍照',lambda:camera.capture(root,accept))
    pick=button(attach,'选择图片',choose)
    remove=button(attach,'移除图片',clear)
    tk.Label(attach,textvariable=path,bg=bg,fg=accent,anchor='w').pack(side='left')
    entry=tk.Text(root,height=3,relief='flat',padx=10,pady=9,wrap='word')
    entry.pack(fill='x',padx=22,pady=6)
    actions=row()
    send=button(actions,'发送 / 看图',lambda:submit('ask'),accent)
    draw=button(actions,'绘图',lambda:submit('draw'),ink)
    current=[None]
    def recording_state(rec):
        if current[0] is not rec:return
        if rec.done.is_set() or rec.stop_requested.is_set():
            micbtn.config(text='已停止',state='disabled',bg='white',fg=ink)
            status.set('已停止 · 正在处理…')
            return
        status.set('正在录音' if rec.ready.is_set() else '麦克风启动中…')
        root.after(30,recording_state,rec)
    def toggle():
        rec=current[0]
        if rec is None:submit('mic')
        else:
            continuous.set(False)
            rec.stop()
            recording_state(rec)
    micbtn=button(actions,'开始录音',toggle)
    micbtn.config(width=10)
    # 按下即开始采集，避免等待鼠标释放，也保留键盘触发。
    micbtn.bind('<ButtonPress-1>',lambda e:(micbtn.invoke(),'break')[1])
    micbtn.bind('<ButtonRelease-1>',lambda e:'break')
    def stop_reading():
        continuous.set(False)
        voice.stop.set()
        stopbtn.config(state='disabled')
        status.set('已停止朗读 · 正在收尾')
    stopbtn=button(actions,'停止朗读',stop_reading)
    stopbtn.config(state='disabled')
    status=tk.StringVar(value='就绪')
    tk.Label(actions,textvariable=status,bg=bg,fg=accent).pack(side='right')
    def busy(flag):
        for btn in (send,draw,test,micbtn,cam,pick,remove,sync,applybtn):btn.config(state='disabled' if flag else 'normal')
        if not flag:
            stopbtn.config(state='disabled')
            current[0]=None
            micbtn.config(text='开始录音',bg='white',fg=ink)
        pausebox.config(state='disabled' if flag else 'readonly')
        sourcebox.config(state='disabled' if flag else 'readonly')
        autocheck.config(state='disabled' if flag else 'normal')
        voicebox.config(state='disabled' if flag else 'readonly')
        status.set('处理中…' if flag else '就绪')
    latest=[]
    def received(w,h,code):
        latest[:]=[w,h,code]
    def editor():
        win=tk.Toplevel(root)
        win.title('Lua · 由设备离线执行')
        code=ScrolledText(win,width=72,height=22,font=('Consolas',11))
        code.pack(fill='both',expand=True)
        opts=tk.Frame(win)
        opts.pack(fill='x')
        dims=[]
        for value in (latest[:2] or screen_size):
            box=ttk.Entry(opts,width=6)
            box.insert(0,str(value))
            box.pack(side='left',padx=4)
            dims.append(box)
        def loadfile():
            file=filedialog.askopenfilename(parent=win,initialdir=ROOT/'examples',filetypes=[('Lua','*.lua')])
            if file:
                src=Path(file).read_text(encoding='utf-8-sig')
                code.delete('1.0','end')
                code.insert('1.0',src)
        def execute():
            try:size=dimensions(*(int(e.get()) for e in dims))
            except ValueError:
                show('脚本宽高应为 1–1024')
                return
            submit('script',code.get('1.0','end-1c'),size)
        code.insert('1.0',latest[2] if latest else (ROOT/'examples'/'sun.lua').read_text(encoding='utf8'))
        button(opts,'打开脚本',loadfile)
        button(opts,'在设备上运行',execute,accent)
        button(opts,'重放板端上次绘图',lambda:submit('replay'))
    button(bar,'Lua 脚本',editor)
    def submit(kind,script=None,size=None,config=None,voice_id=None):
        if str(send['state'])=='disabled':return
        typed=kind in ('ask','draw')
        q=entry.get('1.0','end').strip() if typed else ''
        p=attachment[0] if typed or kind=='mic' else b''
        if typed and not q and not p:return
        if kind=='draw' and p:
            show('绘图前请移除附件')
            return
        dims=size or tuple(screen_size)
        args=(port.get(),q,p,kind=='draw',speak.get())
        if typed:
            entry.delete('1.0','end')
            show('\n你  ·  '+(q or '请用中文描述图片。'))
        if p:
            attachment[0]=b''
            path.set('')
        voice.stop.clear()
        automatic=auto.get()
        pause=(1.2,1.8,2.7)[pausebox.current()]
        again=kind=='mic' and automatic and continuous.get()
        rec=voice.Recorder(names[selected.get()]) if kind=='mic' else None
        busy(True)
        if rec is not None:
            current[0]=rec
            micbtn.config(state='normal',text='结束并发送',bg='#b12e36',fg='white')
            recording_state(rec)
        def update_phase(text):
            if str(send['state'])!='disabled':return
            current[0]=None
            micbtn.config(text='开始录音',state='disabled',bg='white',fg=ink)
            if not voice.stop.is_set():
                status.set(text)
                if text in ('准备朗读…','合成语音…','朗读中…'):stopbtn.config(state='normal')
        def emit(*a):
            if len(a)<2:return root.after(0,show,*a)
            # 确认主线程完成绘制，避免提前向板端回复成功。
            ready=threading.Event()
            def display_frame():
                show(*a)
                stage.update_idletasks()
                ready.set()
            root.after(0,display_frame)
            if not ready.wait(1.8):raise IOError('屏幕显示超时')
        def finish(ok):
            busy(False)
            if ok and again and continuous.get() and not voice.stop.is_set():
                status.set('连续对话 · 即将录音')
                def resume():
                    if continuous.get() and auto.get() and str(send['state'])!='disabled' and not attachment[0]:
                        submit('mic')
                    elif str(send['state'])!='disabled':status.set('就绪')
                root.after(450,resume)
        def work():
            ok=False
            try:
                history=[]
                def receive_script(*data):root.after(0,received,*data)
                run(*args,history.append if kind=='restore' else emit,mic=rec,automatic=automatic,pause=pause,screen=dims,
                    restore=kind=='restore',script=script,replay=kind=='replay',on_script=receive_script,config=config,voice_id=voice_id,
                    on_voice=lambda v:root.after(0,update_voice,v),on_phase=lambda t:root.after(0,update_phase,t))
                if kind=='restore' and len(history)>1:
                    emit(None)
                    emit('\n'.join(history))
                elif history:emit(history[0])
                ok=True
            except Exception as exc:emit('请求失败  ·  '+str(exc))
            finally:
                if rec is not None:rec.stop()
                root.after(0,finish,ok)
        threading.Thread(target=work,daemon=True).start()
    entry.bind('<Return>',lambda e:None if e.state&1 else (submit('ask'),'break')[1])
    entry.focus_set()
    root.after(0,lambda:submit('restore'))
    root.mainloop()

if __name__=='__main__':gui()
