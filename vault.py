import win32crypt,json
from pathlib import Path
p=Path(__file__).with_name('local.dpapi')
def save(values):
    p.write_bytes(win32crypt.CryptProtectData(json.dumps(values).encode(),None,None,None,None,0))
def load():
    return json.loads(win32crypt.CryptUnprotectData(p.read_bytes(),None,None,None,0)[1]) if p.exists() else ['','','']
