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
    calls.append((args[2],kw))
    if kw['restore']:
        for line in ['你 · 上次问题','DeepSeek · 上次回答','已同步板端会话']:args[6](line)
    else:args[6]('DeepSeek · 本次回答')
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
    root.destroy()
(rootdir/'logs').mkdir(exist_ok=True)
with tempfile.TemporaryDirectory(dir=rootdir/'logs') as tmp:
    simulator.SCREEN=Path(tmp)/'screen.json'
    simulator.run=mock
    simulator.voice.inputs=lambda:{'系统默认输入':None}
    simulator.vault.load=lambda:['','','']
    simulator.threading.Thread=Worker
    tk.Tk.mainloop=main
    simulator.gui()
print('PASS')
