"""离线验证板端像素结果，使用隔离的测试命名空间。"""
from pathlib import Path
import sys
root=Path(__file__).resolve().parents[1]
import simulator as app
images=[]
def received(msg,p=None):
    if p:
        with app.Image.open(p) as im:images.append(im.copy())
def draw(code):
    app.run('COM4','','',False,False,received,testing=True,screen=(240,240),script=code)
    return images[-1]
im=draw("""
clear(0)
gradient(0,0,2,10,0xff0000,0x0000ff)
hgradient(5,0,10,2,0x00ff00,0xff0000)
opacity(0.5)
round_rect(20,0,12,12,5,0xffffff)
opacity(1)
triangle(40,0,50,10,30,10,0x112233)
sprite(60,0,{"AA.","..A"},{A=0xabcdef},2)
fill_ellipse(90,10,6,5,0x00ff00)
ellipse(110,10,8,6,0xffffff)
text(130,0,"A1",0xffffff,2)
arc(180,10,5,0,180,0xffffff)
rect(200,0,2,2,mix(0,0xffffff,0.5))
""")
for xy,c in [((0,0),0xff0000),((0,9),0xff),((5,0),0xff00),((14,0),0xff0000),
             ((20,0),0),((25,6),0x808080),((40,5),0x112233),((63,1),0xabcdef),
             ((64,1),0),((90,10),0xff00),((118,10),0xffffff),((132,0),0xffffff),
             ((180,15),0xffffff),((200,0),0x808080)]:
    assert im.getpixel(xy)==tuple(c.to_bytes(3,'big')),xy
# 不透明 ARGB 和只有两个点的描边路径。
stroke=draw("""hgradient(0,0,240,240,0xff112233,0xff112233)
path("M10 40 L90 40",0,0xff00ffcc,3)""")
assert stroke.getpixel((50,40))==(0,255,204)
assert stroke.getpixel((50,45))==(17,34,51)
for invalid in ['path("M10 10 L40 50",0)','clip("M10 10 L40 50")','clear(0x80112233)']:
    try:draw(invalid)
    except IOError:pass
    else:raise AssertionError(invalid)
curve=draw("""path("M10 70 Q60 0 110 70 L110 100 L10 100Z",0xff0000,0xffffff,2,0x0000ff)
path("M140 50 c0 -40 60 -40 60 0 l0 40 l-60 0z",0xffcc11)""")
assert curve.getpixel((60,45))[0]>curve.getpixel((60,90))[0]
assert curve.getpixel((10,85))==(255,255,255)
assert curve.getpixel((170,45))==(255,204,17)
assert curve.getpixel((50,5))==(0,0,0)
coast=draw((root/'examples/coast.lua').read_text(encoding='utf8'))
assert len(coast.getcolors(65536))>250
if '--preview' in sys.argv:coast.save(root/'docs/coast.png')
fox=draw((root/'examples/moon-fox.lua').read_text(encoding='utf8'))
assert len(fox.getcolors(65536))>100
if '--preview' in sys.argv:fox.save(root/'docs/moon-fox.png')
mask=draw("""
clear(0)
transform(90,10,90,1,-1)
clip("M0 0 L40 0 40 50 0 50 Z")
rect(0,0,240,240,0xff00ff)
endclip()
transform()
radial(32,100,20,10,0xffffff,0x222222)
shadow(100,100,20,10,0xffffff)
""")
assert mask.getpixel((92,12))==(255,0,255)
assert mask.getpixel((119,49))==(255,0,255)
assert mask.getpixel((89,20))==mask.getpixel((125,50))==(0,0,0)
assert mask.getpixel((32,100))==(255,255,255)
assert mask.getpixel((52,100))==(34,34,34)
assert mask.getpixel((100,100))[0]>mask.getpixel((110,100))[0]>mask.getpixel((120,100))[0]
for bad in ['clip("M0 0L1 0L1 1")','endclip()','clip("M0 0L1 0L1 1") clip("M0 0L1 0L1 1")']:
    try:draw(bad)
    except IOError as exc:assert 'clip' in str(exc)
    else:raise AssertionError(bad)
long='--'+('a'*8172)+'\nclear(0x123456)'
long=long.ljust(8192)
assert draw(long).getpixel((0,0))==(18,52,86)
app.run('COM4','','',False,False,received,testing=True,replay=True)
assert images[-1].getpixel((0,0))==(18,52,86)
app.run('COM4','','',False,False,received,testing=True,reset=True)
print('PASS extended')
