"""模拟摄像头，仅在用户拍照后交付图像。"""
from pathlib import Path
import sys,io,threading,queue
import tkinter as tk
from PIL import Image,ImageOps,ImageTk
sys.path.insert(0,str(Path(__file__).resolve().parent/'camera_lib'))

def prepare(src):
    im=ImageOps.exif_transpose(src)
    im.thumbnail((640,640),Image.Resampling.LANCZOS)
    if im.mode in ('RGBA','LA') or 'transparency' in im.info:
        rgba=im.convert('RGBA')
        im=Image.new('RGB',rgba.size,'white')
        im.paste(rgba,mask=rgba.getchannel('A'))
    im=im.convert('RGB')
    for size in (640,512,384,320,240):
        im.thumbnail((size,size),Image.Resampling.LANCZOS)
        for quality in (85,75,65,55):
            out=io.BytesIO()
            im.save(out,'JPEG',quality=quality,optimize=True)
            if out.tell()<=48*1024:return out.getvalue()
    raise ValueError('无法压缩图片')

def capture(root,accept):
    win=tk.Toplevel(root)
    win.title('本地预览 · 拍照后仍需点击发送')
    win.transient(root)
    win.grab_set()
    canvas=tk.Canvas(win,width=640,height=480,bg='#122932',highlightthickness=0)
    canvas.pack()
    canvas.create_text(320,240,text='正在打开摄像头…',fill='white')
    events=queue.Queue(maxsize=1)
    stop=threading.Event()
    def reader():
        cap=None
        try:
            import cv2
            for backend in (cv2.CAP_DSHOW,cv2.CAP_MSMF):
                if stop.is_set():return
                cap=cv2.VideoCapture(0,backend)
                if cap.isOpened():break
                cap.release()
            if not cap.isOpened():raise RuntimeError('无法打开摄像头，请检查 Windows 权限或占用情况')
            cap.set(cv2.CAP_PROP_FRAME_WIDTH,640)
            cap.set(cv2.CAP_PROP_FRAME_HEIGHT,480)
            while not stop.is_set():
                ok,frame=cap.read()
                if not ok:raise RuntimeError('未收到画面，请关闭其他相机应用后重试')
                if events.empty():events.put(Image.fromarray(cv2.cvtColor(frame,cv2.COLOR_BGR2RGB)))
        except Exception as exc:
            while not stop.is_set():
                try:events.put(str(exc),timeout=.1);break
                except queue.Full:pass
        finally:
            if cap is not None:cap.release()
    def close():
        stop.set()
        win.destroy()
    def take():
        frame=canvas.frame
        close()
        accept(prepare(frame),'摄像头')
    btn=tk.Button(win,text='拍照并附上',command=take,state='disabled',padx=20,pady=8)
    btn.pack(side='left')
    tk.Button(win,text='取消',command=close,padx=20,pady=8).pack(side='right')
    win.protocol('WM_DELETE_WINDOW',close)
    win.bind('<Escape>',lambda e:close())
    def update():
        if not events.empty():
            frame=events.get()
            canvas.delete('all')
            if isinstance(frame,str):
                btn.config(state='disabled')
                canvas.create_text(320,240,text=frame,fill='white',width=570)
                return
            canvas.frame=frame
            canvas.pic=ImageTk.PhotoImage(ImageOps.contain(frame,(640,480)))
            canvas.create_image(320,240,image=canvas.pic)
            btn.config(state='normal')
        win.after(40,update)
    threading.Thread(target=reader,daemon=True).start()
    update()
