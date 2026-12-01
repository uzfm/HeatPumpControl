"""Check adaptive tick density using real canvas font metrics on the ESP32 UI."""
from pathlib import Path
from playwright.sync_api import sync_playwright

ROOT=Path(__file__).resolve().parent.parent
BASE='http://192.168.0.21'
with sync_playwright() as p:
    browser=p.chromium.launch(channel='msedge',headless=True)
    page=browser.new_page(viewport={'width':1440,'height':1000})
    errors=[];page.on('pageerror',lambda e:errors.append(str(e)))
    page.goto(BASE+'/',wait_until='domcontentloaded')
    page.wait_for_function('rows.length>0 && !loading',timeout=90000)
    def ticks():
        info=page.locator('#chart0').evaluate('c=>({ticks:c._ticks,plot:c._plot,ranges:c._ranges,width:c.clientWidth})')
        x=info['ticks']['x'];last=-1e20
        for t in x:
            left=max(info['plot']['left'],min(info['plot']['right']-t['width'],t['x']-t['width']/2))
            assert left>=last+10,(info,x)
            last=left+t['width']
        assert len({t['label'] for t in x})==len(x)
        for values in info['ticks']['y']:
            assert len({t['label'] for t in values})==len(values)
        return info
    info=ticks();assert len(info['ticks']['x'])>3 and len(info['ticks']['y'][0])>5
    page.locator('#charts .panel').first.screenshot(path=str(ROOT/'build/axes-day-desktop.png'))
    print('Desktop day ticks:',len(info['ticks']['x']),'X /',len(info['ticks']['y'][0]),'Y',flush=True)
    for width in (390,768,1440):
        page.set_viewport_size({'width':width,'height':1000});page.wait_for_timeout(150);v=ticks()
        print('Viewport',width,'ticks',len(v['ticks']['x']),len(v['ticks']['y'][0]),flush=True)
        if width==390:page.locator('#charts .panel').first.screenshot(path=str(ROOT/'build/axes-day-mobile.png'))
    for period in ('week','month','year','day'):
        page.locator('[data-period="'+period+'"]').click()
        page.wait_for_function('period==='+repr(period)+' && rows.length>0 && !loading',timeout=90000)
        v=ticks();print(period,len(v['ticks']['x']),len(v['ticks']['y'][0]),flush=True)
    canvas=page.locator('#chart0');canvas.scroll_into_view_if_needed();box=canvas.bounding_box()
    # Early in a new day, noon has no samples. Anchor over existing data.
    anchor=page.evaluate('(()=>{const c=document.getElementById("chart0"),r=rows[Math.floor(rows.length/2)],b=bounds();return c._plot.left+(r.epoch_ms-b[0])/(b[1]-b[0])*(c._plot.right-c._plot.left)})()')
    page.mouse.move(box['x']+anchor,box['y']+box['height']/2)
    for _ in range(12):page.mouse.wheel(0,-100);page.wait_for_timeout(30)
    page.wait_for_timeout(100);v=ticks()
    assert all(t['label'].count(':')>=2 for t in v['ticks']['x']),'seconds missing at tight time zoom'
    page.keyboard.down('Shift')
    for _ in range(12):page.mouse.wheel(0,-100);page.wait_for_timeout(30)
    page.keyboard.up('Shift');page.wait_for_timeout(100);v=ticks()
    assert len(v['ticks']['y'][0])>=5
    page.locator('#charts .panel').first.screenshot(path=str(ROOT/'build/axes-zoom.png'))
    print('Tight zoom X:',[t['label'] for t in v['ticks']['x']],flush=True)
    print('Tight zoom Y:',[t['label'] for t in v['ticks']['y'][0]],flush=True)
    page.locator('[data-zoom-reset="0"]').click();ticks()
    assert not errors,errors
    browser.close()
print('PASS adaptive axes: actual desktop/mobile fonts, day/week/month/year, seconds, fine Y precision, no overlapping/duplicate labels, reset')
