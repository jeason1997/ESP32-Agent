"""通过串口比较整份记录与按游标拼接的记录，不调用模型。"""
from simulator import Board
b=Board('COM4')
b.s.timeout=4
def load(payload):
    b.send('J',payload)
    frames=[]
    while True:
        op,data=b.read()
        if op=='E':return frames,data
        frames.append((op,data))
try:
    b.cmd('H')
    expected,_=load(b'')
    combined=[]
    cursor=bytes(4)
    for _ in range(6):
        part,cursor=load(cursor)
        assert len(cursor)==4
        count=sum(k in ('a','m') for k,v in part)
        assert count<=6
        print('page',count)
        combined=part+combined
        if not int.from_bytes(cursor,'little'):break
    assert combined==expected
    print('PASS')
finally:b.s.close()
