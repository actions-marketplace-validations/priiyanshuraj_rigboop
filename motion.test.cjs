const {test}=require('node:test'), assert=require('node:assert/strict'),M=require('./motion.cjs');
const {spawnSync}=require('node:child_process'),fs=require('node:fs'),vm=require('node:vm');
const a=fs.readFileSync('offset.csv','utf8');
const close=(x,y)=>assert.ok(Math.abs(x-y)<1e-8);
test('straight arm max reach',()=>close(M.pose(0,0,220,200)[1][0],420));
test('relative elbow',()=>close(M.pose(90,-90,220,200)[1][0],200));
test('elbow chord at 5 degrees',()=>close(M.compare(M.parse(a),220,200).max,400*Math.sin(2.5*Math.PI/180)));
test('absolute shoulder rotation at full extension',()=>close(M.compare([[0,0,0,0,0]],220,200,5,0).max,840*Math.sin(2.5*Math.PI/180)));
test('RMS and peak',()=>{const r=M.compare([[0,0,0,0,0],[1,0,0,0,180]],220,200);close(r.rms,400/Math.sqrt(2));assert.equal(r.peak,1)});
test('strict clock order',()=>assert.throws(()=>M.parse(a.replace('\n20,','\n0,'))));
test('reject nonnumbers',()=>assert.throws(()=>M.parse(a.replace('124.00','NaN'))));
test('reject invalid length',()=>assert.throws(()=>M.compare(M.sample(),0,1)));
for(const [file,n] of [['match',0],['offset',1],['missing',2]])test('CLI '+file,()=>assert.equal(spawnSync(process.execPath,['motion.cjs',''+file+'.csv','220','200','10']).status,n));
test('offline interface handlers and exports',async()=>{
 const html=fs.readFileSync('RobotLock-Motion.html','utf8');
 const node=()=>({setAttribute(k,v){this[k]=v},querySelector(){return {}},click(){},remove(){}});
 const ids=Object.fromEntries([...html.matchAll(/ id="([^"]+)"/g)].map(m=>[m[1],node()]));
 for (const [k,v] of Object.entries({l1:220,l2:200,delta:5}))ids[k].value=v;
 ids.terms.previousElementSibling=node();
 const output=[];
 const ctx={document:{getElementById:k=>ids[k],createElement:node,body:{appendChild(){}}},
   setTimeout(){},URL:{createObjectURL(b){output.push(b)}},Blob};
 vm.runInNewContext([...html.matchAll(/<script[^>]*>([\s\S]*?)<\/script>/g)].map(x=>x[1]).join('\n'),ctx);
 assert.equal(ids.readout.textContent,'17.4 mm');
 if(process.env.SAVE_PREVIEW)fs.writeFileSync('preview.svg','<svg xmlns="http://www.w3.org/2000/svg" viewBox="0 0 700 492" width="700" height="492">'+ids.art.innerHTML+'</svg>');
 ids.delta.value=0;ids.delta.oninput();assert.equal(ids.readout.textContent,'0.0 mm');
 ids.shoulder.onclick();ids.reset.onclick();ids.sample.onclick();
 const csv=await output[0].text();await ids.file.onchange({target:{files:[{text:async()=>csv,size:csv.length}]}});
 assert.equal(ids.readout.textContent,'17.4 mm');ids.report.onclick();
 assert.equal(JSON.parse(await output[1].text()).frames.length,121)
});
