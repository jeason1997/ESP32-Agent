import queue,threading,wave,time
import pyaudiowpatch as pa
stop=threading.Event()
endmic=threading.Event()

input_id=None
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

def microphone():
    dev=pa.PyAudio()
    stream=None
    try:
        stream=dev.open(format=pa.paInt16,channels=1,rate=16000,input=True,input_device_index=input_id,frames_per_buffer=480)
        while not endmic.is_set():
            yield stream.read(480,exception_on_overflow=False)
    finally:
        if stream:stream.close()
        dev.terminate()

class Speaker:
    def __init__(self,path,emit,mute):
        self.q=queue.Queue()
        self.path=path
        self.emit=emit
        self.mute=mute
        self.wav=wave.open(str(path),'wb')
        self.wav.setparams((1,2,24000,0,'NONE','PCM'))
        self.t=threading.Thread(target=self.play,daemon=True)
        self.t.start()
    def play(self):
        dev=stream=None
        try:
            dev=pa.PyAudio()
            stream=dev.open(format=pa.paInt16,channels=1,rate=24000,output=True,frames_per_buffer=1024)
            while not stop.is_set():
                data=self.q.get()
                if data is None:break
                stream.write(bytes(len(data)) if self.mute else data,exception_on_underflow=False)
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
        self.t.join()
