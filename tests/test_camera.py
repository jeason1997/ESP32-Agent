import io
import camera,numpy as np
from PIL import Image
for size in [(3840,2160),(1024,1024),(300,1500)]:
    pic=Image.fromarray(np.random.default_rng(4).integers(0,256,(*size,3),dtype=np.uint8))
    data=camera.prepare(pic)
    assert len(data)<=49152 and max(Image.open(io.BytesIO(data)).size)<=640
print('PASS')
