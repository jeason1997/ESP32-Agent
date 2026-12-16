"""无设备验证文字终止、朗读中断及结束帧缺失。"""
from pathlib import Path
import sys
sys.path.insert(0,str(Path(__file__).resolve().parents[1]))
import simulator as app
import io,struct
app.OUT=Path(__file__).resolve().parents[1]/'logs'/'test'
app.OUT.mkdir(parents=True,exist_ok=True)
sample=io.BytesIO()
app.Image.new('RGB',(8,8),'blue').save(sample,'BMP')
class Link:
    def __init__(self,port):
        self.s=self
        self.frames=iter([('M',b'STAT connect 100 -63 64000 4096'),('M',b'HTTP')]+([('P',sample.getvalue()),('K',struct.pack('<HH',8,8))] if draw and valid else [])+[('R',b'ok')])
    def close(self):pass
    def cmd(self,op,data=b''):return {'H':b'C3-9','G':data,'W':b'address'}[op]
    def send(self,op,data=b''):events.append(op)
    def read(self):return next(self.frames)
    def speech_frame(self,limit):
        if not hasattr(self,'ready'):
            self.ready=True
            return 'M',b'OPUS 24000 7200 100'
        assert limit==2
        raise IOError('模拟结束帧缺失')
app.Board=Link
valid=True
for draw in [False,True]:
    for speak in [False,True]:
        events=[]
        messages=[]
        app.run('USB','测试','',draw,speak,lambda msg,*a:messages.append(msg))
        assert events==(['D','K'] if draw else ['Q'])+(['Z'] if speak else [])
        assert 'DeepSeek · ok' in messages
        if speak:assert any('模拟结束帧缺失' in m for m in messages)
valid=False
try:app.run('USB','测试','',True,False,lambda *args:None)
except IOError as exc:assert '未确认' in str(exc)
else:raise AssertionError('无画面不能报成功')
print('PASS')
