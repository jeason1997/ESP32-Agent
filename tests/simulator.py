"""仅用于实板回归的串口协议客户端。日常交互由设备网页提供。"""
import io, struct, zlib, time, voice
from dataclasses import dataclass
from pathlib import Path
import serial, camera, uuid
from PIL import Image

OUT=Path(__file__).resolve().parents[1]/"logs"/"test"
OUT.mkdir(parents=True,exist_ok=True)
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

def dimensions(w,h):
    if not all(type(x) is int and 1<=x<=1024 for x in (w,h)):
        raise ValueError('宽、高必须为 1 到 1024 的整数')
    return w,h

def bmp_size(data):
    if len(data)<54:return None
    w,h=dimensions(*struct.unpack_from('<ii',data,18))
    size=54+((3*w+3)&~3)*h
    if (data[:2]!=b'BM' or struct.unpack_from('<I',data,2)[0]!=size or
        struct.unpack_from('<II',data,10)!=(54,40) or struct.unpack_from('<HHI',data,26)!=(1,24,0) or len(data)>size):
        raise IOError('BMP 文件头或长度异常')
    return size

REF=struct.Struct('<IIHHHBB')
@dataclass(frozen=True)
class ScriptLink:
    turn:int
    uid:int
    width:int
    height:int
    length:int
    step:int
    ok:int
    def pack(self):
        return REF.pack(self.turn,self.uid,self.width,self.height,self.length,self.step,self.ok)
def run(port,q,path,draw,speak,emit,mic=None,mute=False,reset=False,screen=None,
        testing=False,restore=False,script=None,replay=False,on_link=None,link=None,voice_id=None,automatic=True,pause=1.8,on_phase=None,cancel=None,stop_waves=False,job_action=None,new_io=False):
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
        if hello!=b'C3-10':raise IOError('需要新版固件')
        dims=dimensions(*(screen or (240,240)))
        packet=struct.pack('<HH',*dims)
        if b.cmd('G',packet)!=packet:raise IOError('屏幕配置未确认')
        if reset:
            if b.cmd('N')!=b'OK':raise IOError('重置失败')
            emit('新对话 · 已清除 C3 上的历史')
            return
        b.s.timeout=48
        if job_action:
            action,number=job_action
            if action!='l':
                emit('设备 · '+b.cmd('b',struct.pack('<cI',action.encode(),number)).decode())
                time.sleep(.06)
            return b.cmd('b').decode()
        if stop_waves:
            emit('设备 · '+b.cmd('z').decode())
            return
        if link and script is None:
            raw=b.cmd('j',link.pack())
            if len(raw)!=link.length:raise IOError('板端脚本不完整')
            return raw.decode()
        if voice_id is not None or restore:
            selected=b.cmd('V',(voice_id or '').encode()).decode()
            if voice_id is not None:
                emit('设备已保存音色 · '+selected)
                return
        raw=b''
        if restore:b.send('J')
        elif replay:b.send('Y')
        elif script is not None:
            raw=script.encode()
            io_mode=new_io or (link and not link.width)
            limit=2048 if io_mode else 8192
            if not 1<=len(raw)<=limit or b'\0' in raw:raise ValueError(f'Lua 脚本应为 1–{limit} 字节')
            header=struct.pack('<HHH',*((0,0) if io_mode else dims),len(raw))
            if link:b.send('e',link.pack()+header)
            else:b.send('L',header)
        else:
            if not (q or path or mic):
                emit(b.cmd('O').decode())
                return
            ip=b.cmd('W')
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
        running=cancelled=sent=False
        idle=18
        def set_phase(text):
            if on_phase:on_phase(text)
        while True:
            if speech:
                try:op,data=b.speech_frame(idle)
                except IOError as exc:
                    if not voice.stop.is_set():emit('朗读中断 · '+str(exc))
                    break
            else:
                if running and cancel is not None:
                    until=time.monotonic()+b.s.timeout
                    while not b.s.in_waiting and not cancel.is_set():
                        if time.monotonic()>until:raise IOError('等待脚本超时')
                        time.sleep(.01)
                    if cancel.is_set() and not sent:
                        b.send('x')
                        sent=True
                try:op,data=b.read()
                except IOError:
                    if cancelled:
                        emit('设备 · 脚本已停止')
                        return
                    raise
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
            elif op=='k':
                if on_link:on_link(ScriptLink(*REF.unpack(data)))
            elif op=='m':
                if restore or not frames:emit('设备 · '+data.decode())
            elif op=='I':
                b.send('I',jpeg[pos:pos+768])
                pos+=768
            elif op=='M':
                if data in (b'JOB',b'DONE',b'CANCEL'):
                    running=data==b'JOB'
                    if data==b'CANCEL':
                        cancelled=True
                        art.clear()
                    set_phase('脚本执行中…' if running else '脚本已结束')
                    continue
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
                if cancelled:
                    emit('设备 · 脚本已停止')
                    return
                if (frames or draw) and not confirmed:raise IOError('未确认新画面，绘图未完成')
                emit('DeepSeek · '+data.decode())
                if not speak or voice.stop.is_set():break
                speech=True
                set_phase('准备朗读…')
                b.s.timeout=3
                b.cancel_sent=False
                b.send('Z')
            elif op=='v':
                emit('音色 · '+data.decode())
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
