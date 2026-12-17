"""COM4 实板回归。--online 使用计费接口，--art 加测出图及跨轮追问。"""
import sys
import time

from simulator import Board

def query(b,text):
    b.send('Q',bytes(4)+text.encode())
    events=[]
    while True:
        op,data=b.read()
        if op=='P':
            if 'pixels' not in events:events.append('pixels')
        if op=='K':
            assert 'pixels' in events
            b.send('K',data)
        if op=='M':
            events.append(data.decode())
        if op=='R':
            print(text, data.decode()[:90],flush=True)
            return events,data.decode()

def main():
    b=Board('COM4')
    try:
        b.cmd('H')
        before=b.cmd('b')
        b.cmd('H',b'test')
        code=b'delay(800) return 1'
        b.send('L',bytes(4)+len(code).to_bytes(2,'little'))
        assert b.read()[0]=='F'
        b.send('F',code)
        while b.read()[0]!='E':
            pass
        assert b.cmd('b').startswith(b'#')
        b.cmd('H')
        assert b.cmd('b')==before
        time.sleep(1)
        assert b.cmd('b')==before
        b.cmd('H',b'test')
        assert '执行完成' in b.cmd('b').decode()
        print('任务隔离通过',flush=True)
        if '--online' in sys.argv:
            b.cmd('W')
            steps,reply=query(b,'用 run_io 执行 Lua 代码 return 6*7，不要操作任何引脚，告诉我结果')
            assert 'IO' in steps and '42' in reply
            steps,reply=query(b,'刚刚计算出来的数字加一是多少？')
            assert '43' in reply and 'IO' not in steps
            steps,_=query(b,'现在有什么后台任务在运行？')
            assert 'lua_jobs' in steps
            steps,reply=query(b,'你好')
            assert reply and '任务' not in reply
            assert not {'lua_jobs','IO','DEVICE','LUA','RECALL'}.intersection(steps)
            if '--art' in sys.argv:
                steps,_=query(b,'画一幅像素画，深蓝色夜空下有一轮黄色圆月')
                assert 'pixels' in steps
                b.cmd('H')
                b.cmd('H',b'test')
                steps,reply=query(b,'跟我描述下这副画的内容')
                assert {'RECALL','PREVIEW'}<=set(steps) and 'pixels' not in steps
                assert '月' in reply and 'Lua:' not in reply
                steps,reply=query(b,'你好')
                assert not {'RECALL','LUA','IO','lua_jobs'}.intersection(steps)
    finally:
        try:
            b.cmd('H')
        finally:
            b.s.close()

if __name__=='__main__':
    main()
