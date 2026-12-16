import sys,time,subprocess
from pathlib import Path
root=Path(__file__).resolve().parents[1]
sys.path.insert(0,str(root))
import simulator
from PIL import Image
def offline(event,args):
    if event in ('socket.connect','socket.getaddrinfo'):raise AssertionError(event)
sys.addaudithook(offline)
simulator.OUT=root/'logs'/'test'
simulator.OUT.mkdir(exist_ok=True,parents=True)
port='COM4'
def run(q='',pic='',speak=False,**kw):
    messages=[]
    def emit(msg,p=None):
        print(msg,flush=True)
        messages.append(msg)
        if p:pictures.append(p)
    simulator.run(port,simulator.vault.load()[2],q,pic,False,speak,emit,mute=True,testing=True,
        on_script=lambda *a:scripts.append(a),**kw)
    return '\n'.join(messages)
pictures=[]
scripts=[]
run(reset=True)
src='clear(0x445566);pixel(0,0,0xff0000);rect(2,3,2,1,0x123456)'
run(script=src,screen=(13,9))
with Image.open(pictures[-1]) as im:
    assert im.size==(13,9) and im.getpixel((0,0))==(255,0,0) and im.getpixel((3,3))==(18,52,86)
for bad in ['os.execute("x")','while true do end','local t={} for i=1,50000 do t[i]=i end','clear(1);show();bad()','local f=ipairs({});f(1,2)','local =']:
    try:run(script=bad)
    except IOError as e:
        print(e)
        assert '设备 ·' in str(e)
    else:raise AssertionError(bad)
assert len(pictures)==1
run(replay=True)
assert pictures[0].read_bytes()==pictures[1].read_bytes()
for name in ('sun','bounce'):
    run(script=(root/'examples'/(name+'.lua')).read_text(encoding='utf8'),screen=(240,240) if name=='sun' else (32,24))
assert len(pictures)==15
if '--preview' in sys.argv:
    docs=root/'docs'
    docs.mkdir(exist_ok=True)
    with Image.open(pictures[2]) as frame:
        frame.save(docs/'sun.png')
if '--online' in sys.argv:
    run('请记住我的测试代号是蓝鲸73，只回复收到。')
    count=len(pictures)
    run('请画一个8x8像素红心，白色背景，不要放大')
    assert len(pictures)>count and scripts[-1][:2]==(8,8)
saved=scripts[-1]
scripts.clear()
subprocess.run([sys.executable,'-m','esptool','--chip','esp32c3','-p',port,'run'],check=True)
time.sleep(2)
log=run(restore=True)
assert scripts==[saved]
run(replay=True)
if '--online' in sys.argv:
    assert '蓝鲸73' in log
    assert '蓝鲸73' in run('我刚才的测试代号是什么？只回复代号。',speak=True)
    assert 'get_device_status' in run('通过设备工具获取当前WiFi信号强度')
    assert 'DeepSeek ·' in run('图上有什么？',pictures[2])
run(reset=True)
print('PASS')
