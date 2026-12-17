"""测试图片压缩。网页的实际采集和压缩逻辑在 web/index.html。"""
import io
from PIL import Image,ImageOps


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
