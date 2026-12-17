"""实板代码存档测试，--online 额外通过模型读取 GPIO，不改变电平。"""
import sys,subprocess,time
from dataclasses import replace
import simulator as app
links=[]
def run(q='',**kwargs):
    return app.run('COM4',q,'',False,False,lambda *a:None,testing=True,on_link=links.append,**kwargs)
def rejected(**kwargs):
    try:run(**kwargs)
    except IOError as e:print(e)
    else:raise AssertionError('不应成功')
prior=set(app.OUT.glob('*.lua'))
run(reset=True)
src='clear(0x123456)'.ljust(8192)
run(script=src,screen=(13,9))
first=links[-1]
assert run(link=first)==src and first.width==13
rejected(link=first,script='bad()',screen=(13,9))
bad=links[-1]
assert not bad.ok and run(link=bad)=='bad()'
run(link=bad,script='clear(0xabcdef)',screen=(16,16))
assert links[-1].width==16 and run(link=first)==src
rejected(link=replace(first,uid=first.uid^1),script='clear(0)')
if '--online' in sys.argv:
    run('请用run_io读取GPIO8电平，只读，不改变输出。')
    ref=links[-1]
    assert not ref.width and ref.ok and 'read' in run(link=ref)
    run(link=ref,script='return read(8)')
    assert run(link=links[-1])=='return read(8)'
    assert run(link=first)==src
before=list(links)
subprocess.run([sys.executable,'-m','esptool','--chip','esp32c3','-p','COM4','run'],check=True)
time.sleep(2)
links.clear()
run(restore=True)
assert links==before and run(link=first)==src and run(link=bad)=='bad()'
for i in range(33):
    run(script=f'clear({i})',screen=(1,1))
rejected(link=first)
last=links[-1]
assert run(link=last)=='clear(32)'
run(reset=True)
rejected(link=last)
assert set(app.OUT.glob('*.lua'))==prior
print('PASS')
