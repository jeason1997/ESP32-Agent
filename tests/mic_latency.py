import sys,time,wave
from pathlib import Path
root=Path(__file__).resolve().parents[1]
sys.path.insert(0,str(root))
import simulator,voice
simulator.OUT=root/"logs"/"test"
simulator.OUT.mkdir(parents=True,exist_ok=True)
def block_network(event,args):
    if event in ('socket.connect','socket.getaddrinfo'):raise AssertionError(event)
sys.addaudithook(block_network)
def fake_mic():
    global last
    fixture=root/'tests/hello.wav'
    if not fixture.exists():
        # 用 Windows 本地语音生成测试输入，不采集麦克风。
        import win32com.client
        stream=win32com.client.Dispatch('SAPI.SpFileStream')
        stream.Format.Type=26
        stream.Open(str(fixture),3,False)
        try:
            speaker=win32com.client.Dispatch('SAPI.SpVoice')
            speaker.AudioOutputStream=stream
            speaker.Speak('Hello, ESP32')
        finally:stream.Close()
    with wave.open(str(fixture)) as w:
        assert (w.getframerate(),w.getsampwidth(),w.getnchannels())==(24000,2,1)
        raw=w.readframes(w.getnframes())
    data=b''.join(raw[i:i+4] for i in range(0,len(raw),6))
    due=time.monotonic()
    raw=data+bytes(50000)
    for offset in range(0,len(raw)-959,960):
        due+=.030
        time.sleep(max(0,due-time.monotonic()))
        if offset<len(data):last=time.monotonic()
        yield raw[offset:offset+960]
voice.microphone=fake_mic
start=time.monotonic()
last=None
def emit(msg):
    print('start + %.3f'% (time.monotonic()-start),'end + %.3f'%(time.monotonic()-last) if last else '',msg,flush=True)
simulator.run('COM4',simulator.vault.load()[2],'','',False,True,emit,mic=True,mute=True,testing=True)

simulator.run('COM4','','','',False,False,print,testing=True,reset=True)
