const fs=require('fs'),vm=require('vm'),assert=require('assert');
const base=process.argv[2]||'http://192.168.0.21';
const env={window:{}};vm.createContext(env);vm.runInContext(fs.readFileSync('src/dashboard.js','utf8'),env);
async function req(path,value){const r=await fetch(base+path,value===undefined?{}:{method:'POST',headers:{'Content-Type':'application/json'},body:JSON.stringify(value)});const t=await r.text();assert(r.ok,path+': '+r.status+' '+t);return JSON.parse(t);}
(async()=>{
const original=await req('/api/dashboard'),normal=JSON.parse(JSON.stringify(original||env.window.Dashboard.defaults()));
const fixtures=JSON.parse(JSON.stringify(env.window.Dashboard.defaults()));
const trial=JSON.parse(JSON.stringify(normal));trial.title='Перевірка налаштувань';trial.cardColumns=3;trial.charts=fixtures.charts.slice(0,3);trial.charts[0].type='bar';trial.charts[1].type='area';trial.charts[2].type='doughnut';
try{
assert.deepStrictEqual(await req('/api/dashboard',trial),trial);
assert.deepStrictEqual(await req('/api/dashboard'),trial);
const js=await fetch(base+'/dashboard.js');assert(js.ok);new Function(await js.text());
const html=await(await fetch(base+'/settings')).text();assert(html.includes('data-p="layout"'));
const empty={...trial,cards:[],charts:[]};assert.deepStrictEqual(await req('/api/dashboard',empty),empty);
const maximum=JSON.parse(JSON.stringify(normal));maximum.cards=Array.from({length:32},(_,i)=>({...fixtures.cards[i%fixtures.cards.length]}));maximum.charts=Array.from({length:16},(_,i)=>({...fixtures.charts[i%fixtures.charts.length]}));assert.deepStrictEqual(await req('/api/dashboard',maximum),maximum);console.log('PASS: maximum 32 cards / 16 charts saved');
console.log('PASS: dashboard settings API save/read, 0 cards/charts, served script and settings tab');
}finally{assert.deepStrictEqual(await req('/api/dashboard',normal),normal);console.log('PASS: original dashboard restored');}
})().catch(e=>{console.error(e);process.exitCode=1;});
