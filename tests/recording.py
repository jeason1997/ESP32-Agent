"""不访问真实麦克风。模拟板端握手期间开始、停止及队列排空。"""
from pathlib import Path
import sys,threading
sys.path.insert(0,str(Path(__file__).resolve().parents[1]))
import simulator,voice

last_read=threading.Event()
release=threading.Event()
expected=[bytes([i])*960 for i in (11,22,33,44)]
class Device:
    def open(self,**kwargs):
        self.index=0
        return self
    def read(self,count,**kwargs):
        i=self.index
        self.index+=1
        if i==3:
            last_read.set()
            assert release.wait(2)
        return expected[i]
    def close(self):pass
    def terminate(self):pass

class Board:
    def __init__(self,port):
        self.s=self
    def close(self):pass
    def cmd(self,op,data=b''):
        if op=='H':return b'C3-9'
        if op=='G':return data
        assert op=='W'
        assert last_read.wait(2) and mic.ready.is_set()
        mic.stop()
        release.set()
        assert mic.done.wait(2)
        return b'0.0.0.0'
    def send(self,op,data):
        if op=='Q':assert data==bytes(4)+bytes([1 if auto else 2])
        else:
            assert op=='U'
            sent.append(data)
    def read(self):
        return ('E',b'') if sent and not sent[-1] else ('U',b'')

voice.pa.PyAudio=Device
simulator.Board=Board
for auto in (False,True):
    sent=[]
    last_read.clear()
    release.clear()
    mic=voice.Recorder(None)
    simulator.run('USB','','',False,False,lambda msg:None,mic=mic,automatic=auto)
    assert sent==expected+[b''] and not mic.thread.is_alive()
print('PASS')
