from pathlib import Path
from html.parser import HTMLParser
from playwright.sync_api import sync_playwright
root=Path(r'E:\PROGRAM\HeatPumpControl\docs\admin-help')
class Audit(HTMLParser):
 def __init__(self):super().__init__();self.ids=set();self.refs=[];self.images=[]
 def handle_starttag(self,tag,attrs):
  a=dict(attrs)
  if 'id' in a:assert a['id'] not in self.ids,a['id'];self.ids.add(a['id'])
  if tag=='a':self.refs.append(a.get('href',''))
  if tag=='img':self.images.append(a['src'])
a=Audit();html=(root/'index.html').read_text(encoding='utf-8');a.feed(html)
for ref in a.refs:
 if ref.startswith('#'):assert ref[1:] in a.ids,ref
for src in a.images:assert (root/src).is_file(),src
assert all(ord(c)>=32 or c in '\n\r\t' for c in html)
with sync_playwright() as p:
 b=p.chromium.launch(channel='msedge',headless=True)
 q=b.new_page(viewport={'width':1440,'height':1000});errors=[];q.on('pageerror',lambda e:errors.append(str(e)))
 q.goto((root/'index.html').as_uri(),wait_until='load');q.locator('img').evaluate_all('(imgs)=>imgs.forEach(i=>i.loading="eager")');q.wait_for_timeout(800)
 assert q.locator('section').count()==20
 assert q.locator('img').evaluate_all('(imgs)=>imgs.every(i=>i.complete&&i.naturalWidth>0)')
 q.screenshot(path=str(root/'images/guide-desktop-preview.png'))
 q.locator('#ten').scroll_into_view_if_needed();q.screenshot(path=str(root/'images/guide-pin-plan-preview.png'))
 q.locator('#search').fill('10 ');assert q.locator('aside nav a:visible').count()==1
 q.locator('#search').fill('')
 q.locator('#checks input').first.check();q.reload();assert q.locator('#checks input').first.is_checked();q.locator('#checks input').first.uncheck()
 for width in [390,768,1440]:
  q.set_viewport_size({'width':width,'height':844});q.goto((root/'index.html').as_uri(),wait_until='load')
  assert q.evaluate('document.documentElement.scrollWidth<=innerWidth'),width
  if width==390:q.screenshot(path=str(root/'images/guide-mobile-preview.png'))
 assert not errors,errors
 b.close()
print('PASS: 20 sections, all anchors/images, no JS errors, search, checklist persistence, no horizontal overflow at 390/768/1440 px.')
