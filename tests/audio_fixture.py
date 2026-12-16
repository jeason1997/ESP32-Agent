import wave
from pathlib import Path
root=Path(__file__).resolve().parents[1]
def speech_sample():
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
    return data
