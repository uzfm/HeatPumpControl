from pathlib import Path
from playwright.sync_api import sync_playwright,expect
import json
root=Path(__file__).resolve().parent.parent
with sync_playwright() as p:
 b=p.chromium.launch(channel='msedge',headless=True)
 q=b.new_page();seen=[]
 def route(r):
  from urllib.parse import urlsplit,parse_qs
  u=urlsplit(r.request.url)
  if u.path=='/':return r.fulfill(content_type='text/html',body=(root/'src/index.html').read_text(encoding='utf-8'))
  if u.path=='/dashboard.js':return r.fulfill(content_type='text/javascript',body=(root/'src/dashboard.js').read_text())
  if u.path=='/api/telemetry':return r.fulfill(json={'epoch_ms':1793608615845,'time_synced':True,'fresh':True,'sequence':1,'storage':'recording'})
  if u.path=='/api/history':
   a=parse_qs(u.query);start=int(a['from'][0]);end=int(a['to'][0]);seen.append((start,end))
   return r.fulfill(json={'from_seconds':start,'to_seconds':end,'resolution_seconds':(end-start)//360,'files':1,'points':[{'epoch_ms':start*1000,'count':1,'values':[20]*11}]})
  return r.fulfill(json={})
 q.route('**/*',route);q.goto('http://test.local/',wait_until='load')
 expect(q.locator('#archiveStatus')).to_contain_text('Архів SD')
 assert q.locator('[data-period]').count()==4
 results={}
 for period in ['day','week','month','year']:
  q.locator('[data-period="'+period+'"]').click();expect(q.locator('#archiveStatus')).to_contain_text('Архів SD')
  bounds=q.evaluate('bounds()');results[period]=bounds
  assert seen[-1]==tuple(int(t/1000) for t in bounds)
  assert q.evaluate('rows[0].epoch_ms')==bounds[0]
 assert len({tuple(v) for v in results.values()})==4
 assert results['day'][1]==results['week'][1]==results['month'][1]==results['year'][1]
 assert results['week'][1]-results['week'][0]==7*86400000
 # Calendar-day boundaries must survive DST; month/year clipping must survive leap day.
 for date in ['2026-03-29','2026-10-25','2024-02-29','2026-03-31']:
  q.locator('#date').fill(date);q.locator('#date').dispatch_event('change')
  for period in ['day','week','month','year']:
   q.locator('[data-period="'+period+'"]').click();expect(q.locator('#archiveStatus')).to_contain_text('Архів SD')
   a,z=q.evaluate('bounds()');assert a<z
   assert q.evaluate('parts(bounds()[0]).hour')==0
   assert q.evaluate('parts(bounds()[1]).hour')==0
 print('PASS four real range requests, no 15m/24h, trailing bounds, DST and leap month/year boundaries',results)
 b.close()
