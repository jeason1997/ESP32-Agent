"""测试会话中的文本附件分片，使用 --online 时调用一次模型。"""
import sys,struct
from simulator import Board

def check(board,data):
    question='附件 · sample.py\n只回复变量 marker 的值，不要解释。'
    board.send('f',struct.pack('<I',len(data))+question.encode())
    offset=0
    while True:
        op,body=board.read()
        if op=='F':
            part=data[offset:offset+2048]
            assert part
            board.send('F',part)
            offset+=len(part)
        elif op=='R':
            return body.decode()
        else:
            assert op=='M' and body not in [b'IO',b'LUA']

b=Board('COM4')
try:
    b.cmd('H',b'test')
    b.cmd('W')
    assert '非文本' in check(b,b'abc\0def')
    if '--online' in sys.argv:
        code=b'#'+b'x'*2046+'中文\r\npath=".\\\\logs"\nmarker = "OK_7239"\n'.encode()
        reply=check(b,code)
        print(reply[:70])
        assert 'OK_7239' in reply
finally:
    b.cmd('H')
    b.s.close()
