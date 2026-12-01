"""End-to-end browser checks against the actual ESP32, without changing its layout."""
import json,time,urllib.request,ssl
from pathlib import Path
from playwright.sync_api import sync_playwright,expect

BASE='http://192.168.0.21'
ROOT=Path(__file__).resolve().parent.parent
def get(path):
    if path=='/api/calibration':
        a=json.loads((ROOT/'private/device_access.json').read_text())
        ctx=ssl.create_default_context(cafile=str(ROOT/'private/device_ca.pem'))
        import http.cookiejar
        base='https://192.168.0.21:81'
        op=urllib.request.build_opener(urllib.request.HTTPSHandler(context=ctx),urllib.request.HTTPCookieProcessor(http.cookiejar.CookieJar()))
        req=urllib.request.Request(base+'/auth/login',data=json.dumps({'password':a['password']}).encode(),headers={'Content-Type':'application/json','Origin':base})
        op.open(req,timeout=30).read()
        return json.load(op.open(base+path,timeout=30))
    return json.load(urllib.request.urlopen(BASE+path,timeout=12))
def span(page):return page.locator('#chart0').evaluate('(c)=>{const a=c.title.split(" — ").map(Date.parse);return a[1]-a[0]}')

initial=get('/api/storage')
initial_cal=get('/api/calibration')
initial_dashboard=get('/api/dashboard')
with sync_playwright() as p:
    browser=p.chromium.launch(channel='msedge',headless=True)
    page=browser.new_page(viewport={'width':1440,'height':1100})
    errors=[];page.on('pageerror',lambda e:errors.append(str(e)))
    page.goto(BASE+'/',wait_until='domcontentloaded',timeout=30000)
    page.wait_for_function("dateSet && rows.length>1 && !loading && document.getElementById('archiveStatus').textContent.includes('Архів SD')",timeout=120000)
    print('DAY:',page.locator('#archiveStatus').inner_text(),flush=True)
    points=page.evaluate('rows');assert len(points)>1
    assert any(r['values'][0] is not None for r in points)
    assert all(r['values'][1] is None for r in points),'unplugged water-out must stay null'
    assert all(r['values'][7] is None for r in points),'absent electrical monitor must stay null'
    (ROOT/'build/history-after.json').write_text(json.dumps(points),encoding='utf8')
    page.locator('#charts').screenshot(path=str(ROOT/'build/history-day.png'))
    # Near midnight, noon is in the future. Exercise zoom on a populated day.
    if len(points)<20:
        page.evaluate('move(-1)')
        page.wait_for_function('rows.length>20 && !loading',timeout=120000)
    title=page.locator('#chart0').get_attribute('title');width=span(page)
    box=page.locator('#chart0').bounding_box();page.mouse.move(box['x']+box['width']*.5,box['y']+box['height']*.5)
    for _ in range(3):page.mouse.wheel(0,-100);page.wait_for_timeout(80)
    assert span(page)<width*.2
    zoomed=page.locator('#chart0').get_attribute('title')
    page.wait_for_timeout(16000)
    assert page.locator('#chart0').get_attribute('title')==zoomed,'archive refresh reset zoom'
    page.mouse.down();page.mouse.move(box['x']+box['width']*.6,box['y']+box['height']*.5,steps=8);page.mouse.up()
    assert page.locator('#chart0').get_attribute('title')!=zoomed,'pan did not change time range'
    yrange=page.locator('#chart0').evaluate('c=>c._ranges[0].hi-c._ranges[0].lo')
    page.keyboard.down('Shift');page.mouse.wheel(0,-100);page.keyboard.up('Shift');page.wait_for_timeout(100)
    assert page.locator('#chart0').evaluate('c=>c._ranges[0].hi-c._ranges[0].lo')<yrange
    page.locator('[data-zoom-reset="0"]').click();assert page.locator('#chart0').get_attribute('title')==title
    print('PASS real canvas: time zoom, preserved after refresh, drag, Shift-value zoom, reset',flush=True)
    watcher=browser.new_page()
    watcher.goto(BASE+'/',wait_until='domcontentloaded')
    watcher.wait_for_function('rows.length>0 && !loading',timeout=30000)
    for period in ['week','month','year','day']:
        page.locator('[data-period="'+period+'"]').click()
        page.wait_for_function("dateSet && rows.length>1 && !loading && document.getElementById('archiveStatus').textContent.includes('Архів SD')",timeout=120000)
        print(period.upper()+':',page.locator('#archiveStatus').inner_text(),flush=True)
    assert page.locator('[data-period]').count()==4
    assert page.evaluate('rows.every(r=>r.values[1]===null && r.values[7]===null && r.values[8]===null)')
    assert watcher.evaluate('rows.length')>0,'second day view lost its independent cache'
    print('PASS concurrent day tab while week/month/year requests complete',flush=True)
    page.screenshot(path=str(ROOT/'build/history-browser.png'),full_page=True)
    assert not errors,errors
    browser.close()
final=get('/api/storage');assert final['state']=='recording' and final['dropped_rows']==0
assert final['written_rows']>initial['written_rows']
assert get('/api/dashboard')==initial_dashboard,'layout changed unexpectedly'
cal=get('/api/calibration');assert cal['gain']==initial_cal['gain'] and cal['offset']==initial_cal['offset']
print('PASS SD recording, zero lost rows, preserved layout and calibration',flush=True)
