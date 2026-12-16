"""不联网，回读 ESP32 对测试信号的编码结果，检查页和采样数。"""
import math,struct,sys,time
from pathlib import Path
root=Path(__file__).resolve().parents[1]
sys.path.insert(0,str(root))
from simulator import Board
blocks=int(sys.argv[1]) if len(sys.argv)>1 else 601
assert 1<=blocks<=3998
raw=struct.pack('<16000h',*(int(10500*math.sin(i*0.12+math.sin(i*0.004)*10)+4200*math.cos(i*0.05)) for i in range(16000)))
raw=(raw*2)
b=Board('COM4')
b.s.timeout=8
audio=bytearray()
sent=0
try:
    assert b.cmd('H',b'test')==b'C3-9'
    start=time.monotonic()
    b.send('B')
    while True:
        op,data=b.read()
        if op=='U':
            i=sent*960%32000
            b.send('U',raw[i:i+960] if sent<blocks else b'')
            sent+=1
        elif op=='M':print(data.decode(),flush=True)
        elif op=='p':audio.extend(data)
        elif op=='E':break
        else:raise AssertionError(op)
finally:b.s.close()
assert audio.startswith(b'OggS') and audio[28:36]==b'OpusHead'
pos=seq=0
while pos<len(audio):
    assert audio[pos:pos+4]==b'OggS'
    assert struct.unpack_from('<I',audio,pos+18)[0]==seq
    granule=struct.unpack_from('<Q',audio,pos+6)[0]
    flags=audio[pos+5]
    n=audio[pos+26]
    pos+=27+n+sum(audio[pos+27:pos+27+n])
    seq+=1
assert pos==len(audio) and flags&4
assert granule-struct.unpack_from('<H',audio,38)[0]==blocks*1440
out=root/'logs'/'test'
out.mkdir(parents=True,exist_ok=True)
(out/'capture.ogg').write_bytes(audio)
print(f'PASS {blocks*.03:.2f}s {blocks*960} -> {len(audio)} bytes, elapsed {time.monotonic()-start:.2f}s')
