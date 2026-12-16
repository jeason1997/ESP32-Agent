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
    from audio_fixture import speech_sample
    data=speech_sample()
    due=time.monotonic()
    raw=data+bytes(103680)
    for offset in range(0,len(raw)-959,960):
        due+=.030
        time.sleep(max(0,due-time.monotonic()))
        if offset<len(data):last=time.monotonic()
        yield raw[offset:offset+960]

start=time.monotonic()
last=None
def emit(msg):
    print('start + %.3f'% (time.monotonic()-start),'end + %.3f'%(time.monotonic()-last) if last else '',msg,flush=True)
simulator.run('COM4','','',False,True,emit,mic=fake_mic(),automatic="--auto" in sys.argv,mute=True,testing=True)

simulator.run('COM4','','',False,False,print,testing=True,reset=True)
