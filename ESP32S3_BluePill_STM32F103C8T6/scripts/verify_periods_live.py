from pathlib import Path
from playwright.sync_api import sync_playwright,expect
import json,urllib.request
root=Path(__file__).resolve().parent.parent
out=root/'build/tests';out.mkdir(exist_ok=True)
initial=json.load(urllib.request.urlopen('http://192.168.0.21/api/storage'));reports={}
with sync_playwright() as p:
 b=p.chromium.launch(channel='msedge',headless=True);q=b.new_page(viewport={'width':1440,'height':1000});errors=[];q.on('pageerror',lambda e:errors.append(str(e)))
 q.goto('http://192.168.0.21/',wait_until='domcontentloaded');q.wait_for_function('()=>dateSet && !loading && rows.length>0',timeout=90000)
 assert q.locator('[data-period]').count()==4
 for period in ['day','week','month','year']:
  q.locator('[data-period="'+period+'"]').click()
  q.wait_for_function('(p)=>period===p && !loading && rows.length>0 && document.querySelector("#archiveStatus").textContent.includes("Архів SD")',arg=period,timeout=120000)
  report=q.evaluate('()=>({bounds:bounds(),rows:rows.length,samples:rows.reduce((s,p)=>s+p.count,0),first:rows[0].epoch_ms,last:rows.at(-1).epoch_ms,status:document.querySelector("#archiveStatus").textContent,title:document.querySelector("#chart0").title})')
  reports[period]=report;assert report['first']>=report['bounds'][0] and report['last']<report['bounds'][1]
  assert q.evaluate('rows.every(r=>r.values[1]===null&&r.values[7]===null)')
  q.locator('#charts .panel').first.screenshot(path=str(out/('period-'+period+'.png')))
  print(period,json.dumps(report,ensure_ascii=False),flush=True)
 assert len({tuple(r['bounds']) for r in reports.values()})==4
 assert reports['week']['samples']>reports['day']['samples']
 assert reports['month']['samples']>=reports['week']['samples']-300
 assert reports['year']['samples']>=reports['month']['samples']-300
 # Rapid switching must leave the selected interval, not an earlier response.
 for period in ['year','day','month','week']:q.locator('[data-period="'+period+'"]').click()
 q.wait_for_function('()=>period==="week" && !loading && rows.length>0',timeout=90000)
 a,z=q.evaluate('bounds()');assert a<=q.evaluate('rows[0].epoch_ms')<z
 q.set_viewport_size({'width':390,'height':844});assert q.evaluate('document.documentElement.scrollWidth<=innerWidth')
 q.screenshot(path=str(out/'periods-mobile.png'),full_page=True)
 assert not errors,errors
 b.close()
final=json.load(urllib.request.urlopen('http://192.168.0.21/api/storage'));assert final['state']=='recording' and final['dropped_rows']==initial['dropped_rows']==0;assert final['written_rows']>initial['written_rows']
(out/'periods-live-result.json').write_text(json.dumps(reports,indent=2,ensure_ascii=False),encoding='utf-8')
print('PASS live periods, all available archive, rapid switching, missing channels remain null, mobile layout, SD recording and zero dropped rows')
