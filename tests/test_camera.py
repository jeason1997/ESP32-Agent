import sys,io
from pathlib import Path
sys.path.insert(0,str(Path(__file__).resolve().parents[1]))
import camera,cv2,numpy as np
from PIL import Image
import tkinter as tk
class SimulatedCamera:
    def __init__(self,*a):pass
    def set(self,*a):pass
    def isOpened(self):return True
    def release(self):pass
    def read(self):
        import time
        time.sleep(.04)
        return True,np.zeros((480,640,3),dtype=np.uint8)
cv2.VideoCapture=SimulatedCamera
root=tk.Tk()
root.withdraw()
class Hidden(tk.Toplevel):
    def __init__(self,*args,**kw):
        super().__init__(*args,**kw)
        self.withdraw()
tk.Toplevel=Hidden
results=[]
camera.capture(root,lambda data,label:results.append(data))
win=root.winfo_children()[0]
def press():
    for w in win.winfo_children():
        if isinstance(w,tk.Button) and w.cget('text').startswith('拍照'):
            w.invoke()
            break
    root.quit()
root.after(500,press)
root.mainloop()
assert Image.open(io.BytesIO(results[0])).size==(640,480)
root.destroy()
for size in [(3840,2160),(1024,1024),(300,1500)]:
    pic=Image.fromarray(np.random.default_rng(4).integers(0,256,(*size,3),dtype=np.uint8))
    data=camera.prepare(pic)
    assert len(data)<=49152 and max(Image.open(io.BytesIO(data)).size)<=640
print('PASS')
