"""联网回归，使用开发板自己的网络和密钥。仅在无外接负载的 SuperMini 上执行。"""
import sys
from pathlib import Path
root=Path(__file__).resolve().parents[1]
sys.path.insert(0,str(root))
import simulator as app
app.OUT=root/'logs/test'
app.OUT.mkdir(exist_ok=True,parents=True)
def ask(q):
    log=[]
    def emit(text,p=None):
        log.append(text)
        if text.startswith(('设备 · IO','DeepSeek','设备 · 板端','设备 · 读取')):print(text[:120],flush=True)
    app.run('COM4',q,'',False,False,emit,testing=True)
    return '\n'.join(log)
def pin(code):
    b=app.Board('COM4')
    try:
        b.cmd('H',b'test')
        return b.cmd('T',code.encode())
    finally:b.s.close()
try:
    assert '板端执行外设' not in ask('用一句话解释PWM原理，不操作硬件。')
    for q,value in [('点亮板载灯',b'0'),('关掉它',b'1'),('请再打开板载LED并读回电平',b'0'),('关闭板载灯并读回电平',b'1')]:
        assert 'IO OK' in ask(q) and pin('return read(8)')==value,q
    for _ in range(2):
        assert 'IO OK' in ask('读取GPIO0 ADC原始值')
    assert 'Rendered 16x16' in ask('画一个16x16的蓝色月亮像素画')
    assert '板端已生成复查缩略图' in ask('用inspect=true查看之前生成的成图预览，简短检查月亮颜色，不重画。')
    assert 'Rendered 16x16' in ask('把刚才那幅图里的月亮改成金黄色，保留尺寸')
    print('PASS')
finally:
    pin('return write(8,1)')
