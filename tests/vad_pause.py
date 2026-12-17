"""离线回放两段话，验证中途停顿和轻声不会被误当作结束。"""
import array
from simulator import Board
from audio_fixture import speech_sample
data=speech_sample()
data=data[:len(data)//960*960]
quiet=array.array('h',(v//8 for v in array.array('h',data))).tobytes()
for mode,gap,limit in [(1,40,60),(4,65,90),(3,15,40)]:
    signal=data+bytes(960*gap)+quiet
    b=Board('COM4')
    try:
        b.s.timeout=5
        assert b.cmd('H',b'test')==b'C3-10'
        b.send('B',bytes([mode]))
        pos=0
        while True:
            op,body=b.read()
            if op=='U':
                assert pos<len(signal)+960*(limit+35)
                b.send('U',signal[pos:pos+960] or bytes(960))
                pos+=960
            elif op=='E':break
            elif op=='M':print(body.decode())
        tail=(pos-len(signal))//960
        print('pause',gap*30,'ms, end after second sample',tail*30,'ms')
        assert tail>=limit-10
    finally:b.s.close()
print('PASS')
