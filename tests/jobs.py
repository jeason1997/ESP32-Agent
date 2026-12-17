"""SuperMini 空板多任务测试，驱动 GPIO4 和 8。--online 额外测试联网。"""
import sys,time,threading
import simulator as app
refs=[]
def run(q='',**kw):
    return app.run('COM4',q,'',False,False,lambda m,*args:print(m,flush=True),testing=True,on_link=refs.append,**kw)
def cancel(src,link=None):
    event=threading.Event()
    def phase(text):
        if text=='脚本执行中…':threading.Timer(.25,event.set).start()
    start=time.monotonic()
    run(script=src,link=link,cancel=event,on_phase=phase,screen=(24,24))
    elapsed=time.monotonic()-start
    print('cancel',elapsed,flush=True)
    assert event.is_set() and elapsed<2 and not refs[-1].ok
def manage(action='l',number=0):
    text=run(job_action=(action,number))
    print(text,flush=True)
    return text
def ids(text):
    return {int(line.split()[0][1:]) for line in text.splitlines() if line.startswith('#')}
def start(code):
    before=ids(manage())
    run(new_io=True,script=code)
    after=ids(manage())
    assert len(after-before)==1
    return (after-before).pop()
def sample(pin,method='read',n=12):
    board=app.Board('COM4')
    try:
        board.cmd('H',b'test')
        board.s.timeout=3
        values=[]
        for _ in range(n):
            values.append(int(board.cmd('T',f'return {method}({pin})'.encode())))
            time.sleep(.06)
        print(values,flush=True)
        return set(values)
    finally:board.s.close()
if ids(manage()):raise SystemExit('已有任务，测试前请先停止，避免干扰。')
run(reset=True)
try:
    cancel('for i=1,10 do clear(255) show(900) end')
    led=start('while true do write(8,0) delay(130) write(8,1) delay(170) end')
    servo=start('while true do for i=50,100,5 do pwm(4,50,i) delay(75) end end')
    start_time=time.monotonic()
    assert sample(8)=={0,1} and len(sample(4,'duty'))>2
    assert '已暂停' in manage('p',led)
    assert len(sample(8))==1 and len(sample(4,'duty'))>2
    manage('r',led)
    assert sample(8)=={0,1}
    spin=start('local i=0 while true do i=(i+1)%100 end')
    assert ids(manage())=={led,servo,spin}
    assert ids(manage('s',spin))=={led,servo}
    if '--online' in sys.argv:
        run('请用一句话介绍自己')
        run('查询当前后台任务列表')
    time.sleep(max(0,13-time.monotonic()+start_time))
    assert ids(manage())=={led,servo}
    assert sample(8)=={0,1} and len(sample(4,'duty'))>2
    assert ids(manage('s',led))=={servo}
    assert len(sample(4,'duty'))>2
    assert not ids(manage('s',servo))
    sleeper=start('delay(60000) write(8,0)')
    manage('p',sleeper)
    assert not ids(manage('s',sleeper))
    short=start('delay(600) return 42')
    time.sleep(.8)
    assert f'#{short} 执行完成 42' in manage()
    fail=start('delay(600) bad()')
    time.sleep(.8)
    assert f'#{fail} 执行失败' in manage()
finally:
    run(stop_waves=True)
    run(new_io=True,script='write(8,1)')
    run(reset=True)
print('PASS')
