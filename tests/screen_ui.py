from pathlib import Path
import sys,tempfile
rootdir=Path(__file__).resolve().parents[1]
sys.path.insert(0,str(rootdir))
import simulator
tk=simulator.tk
def children(widget):
    for child in widget.winfo_children():
        yield child
        yield from children(child)
calls=[]
def mock(*args,**kw):
    calls.append((args[1],kw))
    if kw['restore']:
        for line in ['你 · 上次问题','DeepSeek · 上次回答','已同步板端会话']:args[5](line)
    else:args[5]('DeepSeek · 本次回答')
class Worker:
    def __init__(self,target,**kw):self.start=target
def main(root):
    root.withdraw()
    root.update()
    widgets=list(children(root))
    entry=next(w for w in widgets if type(w)==tk.Text)
    log=next(w for w in widgets if isinstance(w,tk.Text) and w!=entry)
    buttons={w.cget('text'):w for w in widgets if type(w)==tk.Button}
    assert calls[0][1]['restore'] and '上次回答' in log.get('1.0','end')
    assert '新对话' not in buttons
    entries=[w for w in widgets if type(w)==simulator.ttk.Entry]
    assert [int(w.get()) for w in entries]==[240,240]
    for w,v in zip(entries,(320,180)):
        w.delete(0,'end')
        w.insert(0,str(v))
    buttons['应用尺寸'].invoke()
    assert simulator.get_screen()==(320,180)
    for label in ['发送 / 看图','绘图']:
        entry.delete('1.0','end')
        entry.insert('1.0','测试')
        buttons[label].invoke()
        assert calls[-1][0]=='测试' and not entry.get('1.0','end-1c')
        entry.insert('1.0','下一句')
        root.update()
        assert entry.get('1.0','end-1c')=='下一句'
    # 模拟尚未完成的录音请求，验证同一个按钮可以结束，处理中不能重复发送。
    class Flag:
        def __init__(self):self.value=False
        def is_set(self):return self.value
    class Capture:
        def __init__(self,device):
            self.done=Flag()
            self.ready=Flag()
            self.stop_requested=Flag()
        def stop(self):self.stop_requested.value=True
    simulator.voice.Recorder=Capture
    pending=[]
    class Pending:
        def __init__(self,target,**kw):pending.append(target)
        def start(self):pass
    simulator.threading.Thread=Pending
    mic=buttons['开始录音']
    assert '结束录音' not in buttons
    mic.invoke()
    assert mic.cget('text')=='结束并发送' and str(mic['state'])=='normal'
    mic.invoke()
    mic.invoke()
    assert len(pending)==1 and str(mic['state'])=='disabled'
    pending.pop()()
    root.update()
    assert calls[-1][1]['mic'].stop_requested.is_set()
    assert calls[-1][1]['automatic']
    assert mic.cget('text')=='开始录音' and str(mic['state'])=='normal'
    continuous=next(w for w in widgets if type(w)==tk.Checkbutton and w.cget('text')=='连续对话')
    continuous.invoke()
    mic.invoke()
    pending.pop()()
    root.update()
    root.after(510)
    root.update()
    assert len(pending)==1 and mic.cget('text')=='结束并发送'
    continuous.invoke()
    pending.pop()()
    root.update()
    assert not pending and mic.cget('text')=='开始录音'
    root.destroy()
(rootdir/'logs').mkdir(exist_ok=True)
with tempfile.TemporaryDirectory(dir=rootdir/'logs') as tmp:
    simulator.SCREEN=Path(tmp)/'screen.json'
    simulator.run=mock
    simulator.voice.inputs=lambda:{'系统默认输入':None}
    simulator.threading.Thread=Worker
    tk.Tk.mainloop=main
    simulator.gui()
print('PASS')
