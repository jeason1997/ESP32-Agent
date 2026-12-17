"""SuperMini 实板验证数字输出与 PWM 呼吸衔接，使用独立测试会话。"""
import time, re
import simulator as app
def run(**kw):
    return app.run('COM4','','',False,False,print,testing=True,**kw)
code="""while true do
  write(8,0) delay(1000)
  write(8,1) delay(1000)
  ramp(8,2000)
end"""
if re.search(r'^#\d+',run(job_action=('l',0)),re.M):
    raise SystemExit('请先停止正在运行的任务')
refs=[]
run(new_io=True,script=code,on_link=refs.append)
origin=time.monotonic()-.06
assert run(link=refs[-1])==code
job=int(re.search(r'^#(\d+)',run(job_action=('l',0)),re.M).group(1))
board=app.Board('COM4')
try:
    board.cmd('H',b'test')
    board.s.timeout=3
    for cycle in range(2):
        for when,query,lo,hi in [
            (.35,'read',0,0),(.85,'read',0,0),(1.3,'read',1,1),(1.85,'read',1,1),
            (2.15,'duty',820,1000),(2.5,'duty',290,750),(3,'duty',0,110),
            (3.5,'duty',250,750),(3.88,'duty',790,1000)]:
            time.sleep(max(0,origin+cycle*4+when-time.monotonic()))
            value=int(board.cmd('T',f'return {query}(8)'.encode()))
            print(round(time.monotonic()-origin,2),query,value,flush=True)
            assert lo<=value<=hi
finally:
    board.s.close()
    run(job_action=('s',job))
    run(new_io=True,script='write(8,1)')
print('PASS')
