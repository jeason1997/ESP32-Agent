"""实板离线断句回归。叠加风扇、随机底噪、周期按键和减弱的后半句。"""
import sys
from pathlib import Path
import numpy as np
from audio_fixture import speech_sample
sys.path.insert(0,str(Path(__file__).resolve().parents[1]))
from simulator import Board

def sample(kind):
    data=np.frombuffer(speech_sample(),dtype='<i2').astype(float)
    n=(len(data)//480)*480
    pause=40*480
    end=2*n+pause
    t=np.arange(end+144*480)/16000
    rng=np.random.default_rng(4)
    y=rng.normal(0,75,len(t))
    if kind=='fan':y+=1400*np.sin(t*2*np.pi*180)+480*np.sin(t*2*np.pi*360)
    if kind=='keys':
        for i in range(0,len(y)-320,480*19):
            y[i:i+320]+=rng.normal(0,2800,320)
    if kind=='noise':y+=rng.normal(0,550,len(t))
    y[:n]+=data[:n]
    y[n+pause:end]+=data[:n]*0.45
    return y.clip(-32768,32767).astype('<i2').tobytes(),end//480

def test(kind):
    raw,end=sample(kind)
    b=Board('COM4')
    try:
        b.s.timeout=5
        assert b.cmd('H',b'test')==b'C3-9'
        b.send('B',bytes([1]))
        pos=0
        while True:
            op,body=b.read()
            if op=='U':
                b.send('U',raw[pos:pos+960])
                pos+=960
            if op=='E':break
        delay=(pos//960-end)*30
        print(kind,delay,'ms after second sample',flush=True)
        return 1200<=delay<=2700
    finally:b.s.close()
if __name__=='__main__':
    assert all([test(kind) for kind in ('keys','fan','noise')])
    print('PASS')
