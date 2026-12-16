"""普通问答只能传屏幕尺寸、用户输入及控制帧，不得带入主机时间或凭据。"""
from pathlib import Path
import struct,sys
sys.path.insert(0,str(Path(__file__).resolve().parents[1]))
import simulator
class Link:
    def __init__(self,port):
        self.s=self
    def close(self):pass
    def cmd(self,op,data=b''):
        frames.append((op,data))
        return {'H':b'C3-9','G':data,'W':b'0.0.0.0'}[op]
    def send(self,op,data):frames.append((op,data))
    def read(self):return 'E',b''
simulator.Board=Link
for q,draw,speak,op in [('现在几点',False,False,'Q'),('今天星期几',False,True,'Q'),('画一棵树',True,False,'D')]:
    frames=[]
    simulator.run('USB',q,'',draw,speak,lambda text:None,screen=(240,240))
    assert frames==[('H',b''),('G',struct.pack('<HH',240,240)),('W',b''),(op,bytes(4)+q.encode())]
print('PASS')
