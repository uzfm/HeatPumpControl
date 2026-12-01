const fs=require('fs'),vm=require('vm'),assert=require('assert');
const nodes=new Map(),calls=[],labels=[];
const context=new Proxy({measureText:s=>({width:s.length*6})},{get:(o,k)=>k in o?o[k]:(...args)=>{for(const a of args)if(typeof a==='number')assert(Number.isFinite(a),k+' nonfinite');if(k==='fillText')labels.push(args[0]);calls.push(k);},set:(o,k,v)=>(o[k]=v,true)});
const node=()=>({textContent:'',innerHTML:'',style:{setProperty(){}},clientWidth:500,events:{},addEventListener(k,f){this.events[k]=f},getBoundingClientRect:()=>({left:0,top:0,width:500}),setPointerCapture(){},getContext:()=>context});
const document={querySelector:s=>{if(!nodes.has(s))nodes.set(s,node());return nodes.get(s)}};
const sandbox={window:{devicePixelRatio:1},document,console,Intl,Math,Number,Set,Map,Date};
vm.createContext(sandbox);vm.runInContext(fs.readFileSync('src/dashboard.js','utf8'),sandbox);
const d=sandbox.window.Dashboard,c=d.defaults();
assert.equal(c.cards.length,16);assert.equal(c.charts.length,8);
d.mount(c);d.update(c,{water_in:23.45,cop:3.14});assert.equal(nodes.get('[data-card="4"]').textContent,'23.45');
const start=Date.UTC(2026,9,30),rows=Array.from({length:10},(_,i)=>({epoch_ms:start+i*60000,values:Array.from({length:11},(_,j)=>i+j+1)}));
for(const type of ['line','area','bar','scatter','pie','doughnut']){
 const v=d.normalize({...c,charts:[{title:type,type,keys:['water_in','water_out'],height:240}]});
 d.mount(v);d.draw(v,rows,start,start+900000,60);d.draw(v,[],start,start+900000,60);
}
const mixed=d.normalize({...c,charts:[{type:'pie',keys:['water_in','voltage']}]});
d.mount(mixed);d.draw(mixed,rows,start,start+900000,60);
assert(nodes.get('#note0').textContent.includes('Кругові'));
const limits=d.normalize({...c,cardColumns:99,chartColumns:-4,refreshSeconds:0,cards:Array(40).fill(c.cards[0]),charts:Array(20).fill(c.charts[0])});
assert.equal(limits.cardColumns,6);assert.equal(limits.chartColumns,1);assert.equal(limits.cards.length,32);assert.equal(limits.charts.length,16);
for(const n of ['index','settings']){const html=fs.readFileSync('src/'+n+'.html','utf8');for(const m of html.matchAll(/<script>([\s\S]*?)<\/script>/g))new Function(m[1]);}
assert(calls.includes('arc'));assert(calls.includes('fillRect'));
const zoom=d.normalize({...c,chartColumns:1,charts:[{title:'Zoom',type:'line',keys:['water_in'],fullWidth:true}]});
d.mount(zoom);d.draw(zoom,rows,start,start+900000,60);
assert.equal(zoom.chartColumns,1);assert.equal(zoom.charts[0].fullWidth,true);
const cv=nodes.get('#chart0');let prevented=false;const before=calls.length;
cv.events.wheel({clientX:260,deltaY:-100,preventDefault(){prevented=true}});assert(prevented);assert(calls.length>before);
const zoomedTitle=cv.title;d.draw(zoom,rows,start+60000,start+960000,60);assert.equal(cv.title,zoomedTitle,'15-minute live refresh must preserve zoom');
cv.events.pointerdown({button:0,clientX:250,pointerId:1});cv.events.pointermove({clientX:290});cv.events.pointerup();cv.events.dblclick();
const yrange=cv._ranges[0].hi-cv._ranges[0].lo;
cv.events.wheel({clientX:250,clientY:120,deltaY:-100,shiftKey:true,preventDefault(){}});
assert(cv._ranges[0].hi-cv._ranges[0].lo<yrange,'Shift-wheel zooms value axis');
const yzoom=JSON.stringify(cv._ranges);d.draw(zoom,rows,start+120000,start+1020000,60);assert.equal(JSON.stringify(cv._ranges),yzoom,'live-minute advance must preserve Y-only zoom');
cv.events.dblclick();
for(let i=0;i<14;i++)cv.events.wheel({clientX:75,clientY:120,deltaY:-100,preventDefault(){}});
labels.length=0;d.draw(zoom,rows,start+60000,start+960000,60);
assert(!labels.some(t=>t.includes('Немає даних')),'zoom between samples must keep boundary neighbours');
assert(nodes.get('#charts').innerHTML.includes('Скинути масштаб'));
for(const width of [220,480,1300])for(const height of [180,260,600])for(const duration of [1000,60000,900000,86400000,7*86400000,31*86400000,365*86400000]){
 const cfg=d.normalize({...c,charts:[{type:'line',keys:['water_in'],height}]});d.mount(cfg);const canvas=nodes.get('#chart0');canvas.clientWidth=width;
 const samples=Array.from({length:37},(_,i)=>({epoch_ms:start+i*duration/36,values:[20+i/10]}));
 d.draw(cfg,samples,start,start+duration,Math.max(.1,duration/360000));
 const ticks=canvas._ticks;assert(ticks.x.length>0&&ticks.y[0].length>=2);
 assert.equal(new Set(ticks.x.map(t=>t.label)).size,ticks.x.length,'X labels must remain distinct at short scales');
 assert.equal(new Set(ticks.y[0].map(t=>t.label)).size,ticks.y[0].length,'Y labels must remain distinct');
 let edge=-Infinity;for(const t of ticks.x){const pos=Math.max(canvas._plot.left,Math.min(canvas._plot.right-t.width,t.x-t.width/2));assert(pos>=edge+10,'X labels overlap: '+JSON.stringify({width,height,duration,ticks:ticks.x,plot:canvas._plot}));edge=pos+t.width;}
 if(width===1300&&height===600&&duration===86400000){assert(ticks.x.length>=8,'wide day graph needs more than three X labels');assert(ticks.y[0].length>=8,'tall graph needs more than five Y labels');}
}
console.log('PASS adaptive axes: 63 width/height/time combinations, distinct labels and no X overlap');
console.log('PASS: graphs-only full row, wheel zoom, drag pan and double-click reset');
console.log('PASS: six chart types, missing data, mixed units, card updates, limits, HTML JavaScript');
