"""Live verification of the local-only management policy introduced in ota1.18."""
from pathlib import Path
import json,ssl,urllib.request,urllib.error
from playwright.sync_api import sync_playwright,expect

ROOT=Path(__file__).resolve().parent.parent
ACCESS=json.loads((ROOT/'private/device_access.json').read_text())
CTX=ssl.create_default_context(cafile=str(ROOT/'private/device_ca.pem'))
for path in ['/auth/status','/api/calibration','/api/ota/status']:
    req=urllib.request.Request('https://192.168.0.21:81'+path,headers={'X-HeatPump-Key':ACCESS['bridge_key']})
    try:urllib.request.urlopen(req,context=CTX,timeout=35)
    except urllib.error.HTTPError as e:assert e.code==401,(path,e.code)
    else:raise AssertionError('Old management key still grants access')
for path in ['/api/calibration','/api/ota/status','/api/stm32/boot-toggle']:
    try:urllib.request.urlopen('http://93.170.40.152:8081'+path,timeout=8)
    except urllib.error.HTTPError as e:assert e.code in (403,404,405)
    else:raise AssertionError('Private endpoint exposed on public data port')
print('PASS old management key rejected; private public-port endpoints blocked',flush=True)

with sync_playwright() as p:
    browser=p.chromium.launch(channel='msedge',headless=True)
    c=browser.new_context(viewport={'width':1100,'height':850});q=c.new_page()
    q.goto('http://93.170.40.152:8081/',wait_until='domcontentloaded')
    expect(q.locator('.gear')).to_have_attribute('href','/settings')
    q.locator('.gear').click();expect(q.locator('#localSettingsLink')).to_be_visible()
    expect(q.locator('#localSettingsLink')).to_have_attribute('href','https://192.168.0.21:81/settings')
    assert q.locator('#devicePasswordForm').count()==0
    assert q.locator('#localAddress').inner_text()=='https://192.168.0.21:81/settings'
    q.screenshot(path=str(ROOT/'build/tests/local-settings-instructions.png'),full_page=True)
    q.set_viewport_size({'width':390,'height':844})
    assert q.evaluate('document.documentElement.scrollWidth<=innerWidth')
    q.screenshot(path=str(ROOT/'build/tests/local-settings-instructions-mobile.png'),full_page=True)
    print('PASS public gear opens instructions only, correct internal URL, desktop/mobile layout',flush=True)
    q.goto('https://www.softgroup.uk/admin',wait_until='domcontentloaded')
    q.locator('#username').fill('admin');q.locator('#password').fill('1304');q.locator('#signIn').click()
    q.locator('#adminDevices .card').first.wait_for(timeout=30000)
    assert q.locator('a[href*="/manage/"]').count()==0
    data=q.evaluate("async()=>{const r=await fetch('/api/admin');return await r.json()}")
    assert all(not d['management_available'] for d in data['devices'])
    for method,path in [('GET','/manage/main/settings'),('POST','/manage/main/api/stm32/erase'),('POST','/manage/main/api/ota/upload')]:
        r=c.request.fetch('https://www.softgroup.uk'+path,method=method,headers={'Origin':'https://www.softgroup.uk','X-SoftGroup':'1'},data='{}' if method=='POST' else None)
        assert r.status==403,(path,r.status)
    q.locator('#logout').click();expect(q.locator('#username')).to_have_value('admin');expect(q.locator('#password')).to_have_value('')
    print('PASS authenticated SoftGroup cannot manage device; legacy GET/POST URLs denied; remembered login preserved',flush=True)
    # Public SSL is verified normally above. Only the isolated local browser context bypasses its missing OS CA trust;
    # the local TLS chain was independently verified with CTX before browser navigation.
    local=browser.new_context(ignore_https_errors=True);s=local.new_page()
    s.goto('http://192.168.0.21/',wait_until='domcontentloaded');s.locator('.gear').click();s.locator('#localSettingsLink').click()
    expect(s.locator('#form')).to_be_visible()
    s.locator('#password').fill(ACCESS['password']);s.locator('#submit').click()
    expect(s.locator('#cm')).to_contain_text('Прочитано',timeout=60000)
    for tab in ['security','layout','stream','w','m','c']:
        s.locator('[data-p="'+tab+'"]').click();expect(s.locator('#'+tab)).to_be_visible()
    print('PASS local button, password login, actual calibration read and all settings tabs',flush=True)
    s.locator('[data-p="security"]').click();s.locator('#deviceLogout').click();expect(s.locator('#form')).to_be_visible()
    browser.close()
