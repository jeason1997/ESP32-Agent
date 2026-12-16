import queue,threading,wave,time
import pyaudiowpatch as pa
stop=threading.Event()

def inputs():
    dev=pa.PyAudio()
    try:
        names={'系统默认输入':None}
        for i in range(dev.get_device_count()):
            d=dev.get_device_info_by_index(i)
            if not d['maxInputChannels'] or d['hostApi']!=0 or i==0:continue
            names[f"{i} · {d['name']}"]=i
        return names
    finally:dev.terminate()

class Recorder:
    """模拟麦克风 FIFO。先采集后等 USB 取帧，结束时保留尚未发送的帧。"""
    def __init__(self,device):
        self.stop_requested=threading.Event()
        self.ready=threading.Event()
        self.done=threading.Event()
        self.frames=queue.Queue(maxsize=3999)
        self.thread=threading.Thread(target=self._capture,args=(device,),daemon=True)
        self.thread.start()

    def _capture(self,device):
        dev=stream=None
        try:
            dev=pa.PyAudio()
            if self.stop_requested.is_set():return
            stream=dev.open(format=pa.paInt16,channels=1,rate=16000,input=True,
                            input_device_index=device,frames_per_buffer=480)
            for _ in range(3998):
                if self.stop_requested.is_set():break
                data=stream.read(480,exception_on_overflow=True)
                if len(data)!=960:raise IOError('麦克风返回的音频帧不完整')
                self.frames.put_nowait(data)
                self.ready.set()
        except Exception as exc:
            self.frames.put_nowait(exc)
        finally:
            self.done.set()
            self.frames.put_nowait(None)
            try:
                if stream:stream.close()
            finally:
                if dev:dev.terminate()

    def stop(self):
        self.stop_requested.set()

    def close(self):
        self.stop()
        self.thread.join(timeout=1)

    def __iter__(self):return self
    def __next__(self):
        try:data=self.frames.get(timeout=2)
        except queue.Empty:raise IOError('麦克风没有返回音频，请检查录音设备')
        if isinstance(data,Exception):raise IOError('录音失败 · '+str(data)) from data
        if data is None:raise StopIteration
        return data

class Speaker:
    def __init__(self,path,emit,mute):
        self.q=queue.Queue()
        self.path=path
        self.emit=emit
        self.mute=mute
        self.wav=wave.open(str(path),'wb')
        self.wav.setparams((1,2,24000,0,'NONE','PCM'))
        self.aborted=threading.Event()
        self.t=threading.Thread(target=self.play,daemon=True)
        self.t.start()
    def play(self):
        dev=stream=None
        try:
            dev=pa.PyAudio()
            stream=dev.open(format=pa.paInt16,channels=1,rate=24000,output=True,frames_per_buffer=1024)
            while not stop.is_set() and not self.aborted.is_set():
                try:data=self.q.get(timeout=.05)
                except queue.Empty:continue
                if data is None:break
                for offset in range(0,len(data),960):
                    if stop.is_set() or self.aborted.is_set():return
                    chunk=data[offset:offset+960]
                    stream.write(bytes(len(chunk)) if self.mute else chunk,exception_on_underflow=False)
        except Exception as exc:self.emit('扬声器异常 '+str(exc))
        finally:
            if stream:stream.close()
            if dev:dev.terminate()
    def feed(self,data):
        self.wav.writeframesraw(data)
        self.q.put(data)
    def close(self):
        self.wav.close()
        self.q.put(None)
        while self.t.is_alive():
            if stop.is_set():
                self.aborted.set()
                return
            self.t.join(timeout=.05)
