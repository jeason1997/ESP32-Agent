"""通过 USB 读取设备入口。本机入口提供静态页面并转发 WebSocket。"""
import argparse, socket, socketserver, select, struct, time, webbrowser, zlib
import serial
from pathlib import Path


def access(port, portal=False):
    with serial.Serial(None,115200,timeout=2) as usb:
        usb.port=port
        usb.dtr=usb.rts=False
        usb.open()
        time.sleep(.1)
        usb.reset_input_buffer()
        op=b'g' if portal else b'h'
        usb.write(struct.pack('<2scHI',b'C3',op,0,0))
        deadline=time.monotonic()+3
        hdr=b''
        while time.monotonic()<deadline:
            hdr=(hdr+usb.read(1))[-3:]
            if hdr==b'C3'+op:
                hdr+=usb.read(6)
                break
        if len(hdr)!=9 or hdr[:3]!=b'C3'+op:
            raise RuntimeError('设备忙或固件未就绪，请稍后重试')
        n,check=struct.unpack('<HI',hdr[3:])
        data=usb.read(n)
        if zlib.crc32(data)!=check:
            raise RuntimeError('串口校验失败')
        return data.decode().split()


class Relay(socketserver.BaseRequestHandler):
    def handle(self):
        try:
            # 浏览器可预先打开空连接，等到第一个真实请求再占用板端套接字。
            if select.select([self.request],[],[],8)[0] and self.request.recv(1,socket.MSG_PEEK):
                self.forward()
        except (ConnectionError,TimeoutError):
            return

    def forward(self):
        # 本机入口只加载静态界面，WebSocket 仍直通板端。
        if self.request.recv(16,socket.MSG_PEEK).startswith(b"GET / HTTP/"):
            self.request.settimeout(5)
            headers=bytearray()
            while b"\r\n\r\n" not in headers:
                data=self.request.recv(2048)
                if not data or len(headers)>16384:return
                headers.extend(data)
            if b"\r\nhost: 127.0.0.1:8765\r\n" not in headers.lower():return
            body=Path(__file__).with_name("web").joinpath("index.html").read_bytes()
            self.request.sendall(b"HTTP/1.1 200 OK\r\nContent-Type: text/html; charset=utf-8\r\nCache-Control: no-store\r\nX-Frame-Options: DENY\r\nConnection: close\r\nContent-Length: "+str(len(body)).encode()+b"\r\n\r\n"+body)
            return
        with socket.create_connection((self.server.device,80),timeout=5) as dest:
            dest.settimeout(30)
            pair=[self.request,dest]
            while True:
                ready=select.select(pair,[],[],180)[0]
                if not ready:return
                for src in ready:
                    data=src.recv(16384)
                    if not data:return
                    (dest if src is self.request else self.request).sendall(data)


def main():
    p=argparse.ArgumentParser()
    p.add_argument('--port',default='COM4')
    p.add_argument('--portal',action='store_true')
    p.add_argument('--open',action='store_true')
    p.add_argument('--relay',action='store_true')
    args=p.parse_args()
    name,key,ip=access(args.port,args.portal)
    print('配网热点',name,'  热点密码 / 设备码',key)
    if ip=='0.0.0.0' and not args.portal:
        print('等待设备获取地址。首次配网可连接上述热点，打开 http://192.168.4.1/')
        for _ in range(30):
            time.sleep(1)
            name,key,ip=access(args.port)
            if ip!='0.0.0.0':break
    if ip=='0.0.0.0' or args.portal:
        print('连上热点后打开 http://192.168.4.1/')
    if ip=='0.0.0.0':
        print('尚未获得地址。完成配网后重新打开即可。')
        return
    print('同一局域网可直接打开 http://'+ip+'/')
    if args.open or args.relay:
        with socketserver.ThreadingTCPServer(('127.0.0.1',8765),Relay) as srv:
            srv.daemon_threads=True
            srv.device=ip
            print('使用摄像头或麦克风时请保持此窗口运行。')
            if args.open:webbrowser.open('http://127.0.0.1:8765/#'+key)
            srv.serve_forever()


if __name__=='__main__':main()
