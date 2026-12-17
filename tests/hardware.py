"""SuperMini 空板实测。先断开外接设备，运行时会驱动 3..8 引脚。"""
import json, time
from simulator import Board
b=Board('COM4')
def io(code):
    reply=b.cmd('T',code.encode()).decode()
    print(code, reply[:90],flush=True)
    return reply
try:
    b.cmd('H',b'test')
    for bad in ('write(18,1)','write(9,0)','read(12)','i2c(4,4)','while true do end','os.execute("x")'):
        try:io(bad)
        except IOError as e:assert 'IO error' in str(e),e
        else:raise AssertionError(bad)
    assert io('write(8,0) delay(200) return read(8)')=='0'
    assert io('return write(8,1)')=='1'
    # 复现 5 次亮灭正好耗尽 8 秒等待预算的边界。
    assert io('for i=1,5 do write(8,0) delay(800) write(8,1) delay(800) end return read(8)')=='1'
    assert io('pulse(8,800,800)')=='OK'
    try:
        time.sleep(10.0)
        assert io('local a=read(8) delay(800) return {a,read(8)}')=='[1,0]'
    finally:
        assert io('return write(8,1)')=='1'
    assert io('delay(1000) return read(8)')=='1'
    assert io('pwm(8,1,500) delay(100) local a=read(8) delay(500) return {a,read(8)}')=='[1,0]'
    assert io('pwm(8,50,500)')=='OK'
    assert io('pwm(8,1000,500) delay(200)')=='OK'
    try:io('i2c(4,8)')
    except IOError as e:assert 'busy' in str(e)
    else:raise AssertionError('PWM')
    assert io('release(8) return write(8,1)')=='1'
    assert 0<=int(io('return adc(0)'))<=4095
    for _ in range(2):
        assert json.loads(io('return i2c(4,5)'))==[]
        assert len(json.loads(io('return spi(4,5,6,7,1000000,0,{85,170})')))==2
        assert io('return uart(4,5,9600,{65,66},0)')=='[]'
        assert io('return i2s(4,5,6,16000,{0,0,0,0})')=='[]'
        assert len(json.loads(io('return i2s(4,5,6,16000,16)')))==16
    print('PASS')
finally:
    b.s.close()
