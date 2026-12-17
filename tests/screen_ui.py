"""无头验证设备 WebSocket 与网页，不调用付费接口。"""
import os,sys,time
from pathlib import Path
from playwright.sync_api import sync_playwright
root=Path(__file__).resolve().parents[1]
sys.path.insert(0,str(root))
from access import access
tmp=root/'.build'/'tmp'
tmp.mkdir(parents=True,exist_ok=True)
(root/'logs').mkdir(exist_ok=True)
os.environ['TMP']=os.environ['TEMP']=str(tmp)
for _ in range(35):
    name,key,ip=access('COM4')
    if ip!='0.0.0.0':break
    time.sleep(1)
else:raise RuntimeError('设备未获取局域网地址')
with sync_playwright() as p:
    browser=p.chromium.launch(channel='chrome',headless=True,args=['--no-proxy-server'])
    page=browser.new_page()
    page.set_default_timeout(25000)
    page.on('console',lambda e:print(e.text[:155]) if e.type=='error' else None)
    page.on('pageerror',lambda e:print('JS',str(e)[:100]))
    url='http://'+ip+'/'
    page.goto(url)
    if '--source' in sys.argv:
        page.set_content((root/'web/index.html').read_text('utf8'))
    page.fill('#key',key)
    page.click('#login button')
    page.wait_for_function('!busy')
    print('login',page.inner_text('#state'),page.inner_text('#loginerr'),page.inner_text('#tip'))
    assert page.inner_text('#state')=='已连接'
    print('history',page.locator('section').count())
    assert page.locator('#draw').count()==0
    assert page.locator('section').count()<=6
    assert page.evaluate('scroller.scrollHeight-scroller.scrollTop-scroller.clientHeight<2')
    if page.evaluate('!!cursor'):
        page.evaluate("""() => {
          window.oldNode=$('chat').firstElementChild
          scroller.scrollTop=0
          window.oldTop=oldNode.getBoundingClientRect().top
          scroller.dispatchEvent(new WheelEvent('wheel',{deltaY:-100}))
        }""")
        page.wait_for_function('!busy && document.querySelectorAll("section").length>6')
        assert page.evaluate('Math.abs(oldNode.getBoundingClientRect().top-oldTop)<2')
        print('pagination and anchor passed')
    for name in ('示例.txt','main.cpp','test.lua','配置.json'):
        page.set_input_files('#file',dict(name=name,mimeType='text/plain',buffer='中文测试'.encode()))
        page.wait_for_function('photoData?.name==='+repr(name))
        page.click('#filetag')
    page.set_input_files('#file',dict(name='big.txt',mimeType='text/plain',buffer=b'x'*16385))
    assert not page.is_visible('#filetag')
    assert '16 KiB' in page.inner_text('#tip')
    page.set_input_files('#file',str(root/'docs/sun.png'))
    page.wait_for_function('photoData?.url && photoData.data.length<=49152')
    page.click('#filetag')
    print('file picker passed')
    for w in (1280,390):
        page.set_viewport_size({'width':w,'height':800})
        assert page.evaluate('document.documentElement.scrollWidth<=innerWidth')
    page.click('button[title="设备设置"]')
    page.wait_for_function('!busy')
    print('status',page.inner_text('#info')[:28])
    page.click('#prefs button[title="关闭"]')
    page.click('button[title="后台任务"]')
    page.wait_for_function('!busy')
    print('jobs',page.inner_text('#jobs')[:18])
    page.click('#task button[title="关闭"]')
    if page.locator('.link').count():
        page.locator('details:has(.link) summary').last.click()
        assert '.0 ' not in page.locator('.link').last.inner_text()
        page.locator('.link').last.click()
        page.wait_for_function('!busy')
        assert page.is_visible('#edit')
        print('lua bytes',len(page.input_value('#source').encode()))
        page.click('#edit button[title="关闭"]')
    page.evaluate("start('能操作 PWM 吗？');trace('设备已响应');answer('可以。你想控制哪个引脚？');finish();bottom(true)")
    assert page.evaluate("document.querySelector('.user:last-of-type')?.offsetWidth<300 || document.querySelector('section:last-child .user').offsetWidth<300")
    page.set_viewport_size({'width':1000,'height':720})
    page.evaluate('''() => {
      $('chat').replaceChildren()
      start('能操作 PWM 吗？');trace('查询外设能力')
      answer('可以。支持 1–40000 Hz 调频，也可以调节占空比。你想控制哪个引脚？');finish()
      start('让板载灯循环呼吸，每次两秒');trace('执行外设操作');trace('',bytes(1,0,0,0,0,0,0,0,0,0,0,0,0,0,1,1))
      answer('呼吸灯已启动，每 2 秒完成一次明暗变化。');finish()
    }''')
    page.screenshot(path=root/'logs'/'web-preview.png')
    page.evaluate('''async()=>{let c=await socket();try{await c.cmd('b');throw Error('auth bypass')}catch(e){if(!e.message.includes('授权'))throw e}finally{await c.close()}}''')
    page.evaluate('''async()=>{let c=await socket();try{await c.cmd('h',enc(code));await c.cmd('C',bytes());throw Error('config bypass')}catch(e){if(!e.message.includes('授权'))throw e}finally{await c.close()}}''')
    print('auth checks passed')
    page.route('http://192.168.4.1/setup',lambda r:r.fulfill(path=root/'web/index.html',content_type='text/html; charset=utf-8'))
    page.goto('http://192.168.4.1/setup')
    assert page.is_visible('#setup') and not page.is_visible('#app')
    page.fill('#pair','123456789012')
    page.fill('#ssid','配网测试')
    page.fill('#pwd','wrong')
    page.click('#provision button')
    assert '长度' in page.inner_text('#result')
    page.evaluate("""() => {
        socket=async()=>({cmd:async(op,b)=>{
          if(op=='C' && (b[0]!=12 || b[1]!=8))throw Error('配置长度异常')
          return op=='i'?'192.0.2.1':'OK'
        },close:async()=>{}})
    }""")
    page.fill('#pwd','12345678')
    page.fill('#api','demo-key')
    page.click('#provision button')
    page.wait_for_function("document.querySelector('#result').innerText.includes('192.0.2.1')")
    assert not page.input_value('#api') and not page.input_value('#pwd')
    print('setup UI passed')
    browser.close()
