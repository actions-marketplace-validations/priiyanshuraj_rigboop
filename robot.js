import {parseRobot,requireOK as check,num} from './urdf.js'
import {inspection} from './inspection.js'
import * as view from './robot-view.js'
const $=id=>document.getElementById(id),text=(id,s)=>$(id).textContent=s
let model,frames=[],q=[],t=0,raf=0,epoch=0,revision=0,mapping=null,summary
const end=()=>frames.at(-1)?.t||0
function notice(msg=''){$('noticeBox').hidden=!msg;text('noticeBox',msg);if(msg)$('noticeBox').scrollIntoView({block:'nearest'})}
async function attempt(fn){try{notice();await fn()}catch(e){notice(e.message)}}
const button=(id,fn)=>$(id).onclick=()=>attempt(fn)
const openFile=(id,input,fn)=>{
 button(id,()=>$(input).click())
 $(input).onchange=()=>{let a=Array.from($(input).files);$(input).value='';if(a.length)attempt(()=>fn(a))}
}
const reviewTools=inspection({state:()=>({frames,q,review,draw:()=>pose(q)}),pause,seek,download,attempt,openFile})
function refresh(){
 $('play').disabled=frames.length<2
 $('undo').disabled=$('clear').disabled=!frames.length
 $('timeline').disabled=frames.length<2;$('timeline').max=end()||1;$('timeline').value=t
 text('at',frames.length+(frames.length===1?' pose':' poses')+(end()?' · '+t.toFixed(2)+' s':''))
}
function pose(v){
 q=v.slice();model.apply(q);reviewTools.current();view.update(q)
 for(let d of model.drivers){
   let n=q[d.index],s=d.input
   if(!Number.isFinite(d.min)&&(!s.hasAttribute('min')||n<Number(s.min)||n>Number(s.max))){
     s.min=n-Math.PI;s.max=n+Math.PI
   }
   s.value=n
   d.out.textContent=d.type==='prismatic'?(1000*n).toFixed(2)+' mm':(180*n/Math.PI).toFixed(1)+'°'
 }
}
function pause(){cancelAnimationFrame(raf);raf=0;text('play','Play')}
function manual(a,s){pause();pose(a);text('feedback',s)}
view.controls(()=>q,manual)
function jointRows(){
 $('inputs').replaceChildren()
 for(let d of model.drivers){
   let row=document.createElement('label'),line=document.createElement('span'),label=document.createElement('span')
   row.className='joint';line.className='flex';label.className='label';label.textContent=d.name
   let input=d.input=document.createElement('input'),out=d.out=document.createElement('output')
   input.type='range';input.setAttribute('aria-label',d.name);input.step='any'
   if(Number.isFinite(d.min)){input.min=d.min;input.max=d.max;input.disabled=d.max===d.min}
   input.oninput=()=>{let v=q.slice();v[d.index]=Number(input.value);manual(v,'Save this pose, then move a joint to set the next one.')}
   line.append(label,out);row.append(line,input);$('inputs').append(row)
 }
 $('inputs').scrollTop=0
 if(!model.drivers.length)text('inputs','This model has only fixed joints.')
}
function seek(time){
 t=Math.min(end(),Math.max(0,time));if(!frames.length)return
 let l=0,r=frames.length-1
 while(r-l>1){let m=(l+r)>>1;if(frames[m].t<=t)l=m;else r=m}
 let a=frames[l],b=frames[r],f=l===r?0:(t-a.t)/(b.t-a.t)
 pose(a.q.map((x,i)=>x+(b.q[i]-x)*f));refresh()
}
function animate(now){
 seek((now-epoch)/1000)
 if(t>=end()){pause();text('feedback','Replay complete.')}else raf=requestAnimationFrame(animate)
}
let tracking=null,traceVersion=0
function resetTracking(){
 traceVersion++;tracking=null
 text('deviation','No measured trace compared.')
}
function inspect(){
 resetTracking()
 reviewTools.invalidate()
 let issues=0,first='',missing=model.active.filter(j=>j.speed===null).map(j=>j.name)
 for(let i=1;i<frames.length;i++){
   let a=frames[i-1],b=frames[i]
   for(let j of model.active)if(j.speed!==null){
     const k=j.driver.index,rate=Math.abs((b.q[k]-a.q[k])*j.mul)/(b.t-a.t)
     if(rate>j.speed+1e-9){
       if(!issues)first=j.name+' at '+b.t.toFixed(3)+' s · '+rate.toFixed(4)+' > '+j.speed+(j.type==='prismatic'?' m/s':' rad/s')
       issues++
     }
   }
 }
 summary={positions:frames.length?'within declared limits':'no poses',segments:Math.max(0,frames.length-1),over_speed:issues,first,missing_velocity:missing}
 let report=frames.length?'Positions within declared limits. ':''
 if(frames.length>1)report+=issues?issues+' speed exceedances. First · '+first+'. ':'No segment exceeds a declared velocity limit. '
 if(missing.length)report+='No velocity limit for '+missing.join(', ')+'. '
 let missingMeshes=model.notes.filter(s=>s.startsWith('Omitted mesh')).length
 let detail=model.notes.filter(s=>!s.startsWith('Omitted mesh'))
 if(missingMeshes)detail.push(missingMeshes+' mesh references omitted. See model details.')
 text('checks',report+detail.join(' '))
 $('checks').style.color=issues||missing.length||model.notes.length?'var(--orange)':'var(--mint)'
 refresh()
}
function setFrames(data,msg){
 pause();frames=data;t=0;if(data.length)seek(0)
 text('feedback',msg);inspect()
}
async function load(files,sample=false){
 let job=++revision
 let urdfs=files.filter(f=>/\.(urdf|xml|xacro)$/i.test(f.name))
 check(urdfs.length===1,'Choose one expanded .urdf and optionally its STL files together.')
 let m=await parseRobot(urdfs[0],files)
 if(job!==revision)return
 pause();model=m;mapping=null
 $('mapping').style.color='';text('name',m.name);text('count',m.links.size+' links · '+m.drivers.length+' controls')
 text('mapping','Compare your rig.json to this layout by joint name.')
 text('spec','URDF SHA-256  '+m.digest+'\n'+[...m.joints.values()].map(j=>j.name+' · '+j.type+' · '+j.p.name+' → '+j.c.name+(j.ref?' · follows '+j.ref:'')+(j.axis?' · axis '+j.axis.toArray().map(n=>+n.toFixed(4)).join(' ')+' · '+(j.type==='continuous'?'continuous':j.lo+' … '+j.hi+(j.type==='prismatic'?' m':' rad')):'')).join('\n')+'\n'+m.notes.join('\n'))
 view.setup(m,sample);reviewTools.init(m,sample);jointRows();pose(m.initial)
 for(let id of ['teach','template','read'])$(id).disabled=!m.drivers.length
 setFrames([],sample?'Save your first pose, then drag the target.':'Model ready. Move any joint or guide a link.')
 if(sample&&m.drivers.length===6){pose([0,-.28,.36,.55,0,.033]);$('fit').click()}
}
async function sample(){
 let job=++revision,r=await fetch('/workcell.urdf')
 check(r.ok,'Could not load sample. Open your own URDF.')
 let file=new File([await r.arrayBuffer()],'workcell.urdf')
 if(job===revision)await load([file],true)
}
openFile('load','files',files=>load(files))
button('sample',sample)
document.ondragover=e=>{e.preventDefault();document.body.classList.add('drag')}
document.ondragleave=e=>{if(!e.relatedTarget)document.body.classList.remove('drag')}
document.ondrop=e=>{e.preventDefault();document.body.classList.remove('drag');attempt(()=>load([...e.dataTransfer.files]))}
button('zero',()=>{manual(model.initial,'Reset to zero within declared limits.');$('fit').click()})
button('teach',()=>{
 pause()
 check(frames.length<20000,'Maximum 20,000 poses per review.')
 let seconds=1
 if(frames.length){
   let last=frames.at(-1).q
   check(q.some((v,i)=>Math.abs(v-last[i])>1e-10),'Move a joint before saving the next pose.')
   for(let j of model.active)if(j.speed>0){
     let i=j.driver.index
     seconds=Math.max(seconds,Math.abs(j.mul*(q[i]-last[i]))/j.speed)
   }
 }
 t=frames.length?end()+seconds:0
 frames.push({t,q:q.slice()});inspect()
 text('feedback',frames.length===1?'Move a joint and save another pose.':'Pose saved. Press Play to review your motion.')
})
button('clear',()=>setFrames([],'Motion cleared. Current pose retained.'))
button('undo',()=>{pause();frames.pop();if(frames.length)seek(end());else t=0;inspect();text('feedback','Last pose removed.')})
$('timeline').oninput=()=>{pause();seek(Number($('timeline').value))}
button('play',()=>{
 if(raf){pause();return}
 if(t>=end())t=0
 epoch=performance.now()-t*1000;text('play','Pause');text('feedback','Replaying saved joint positions.');raf=requestAnimationFrame(animate)
})
function download(name,s){
 const url=URL.createObjectURL(new Blob([s],{type:name.endsWith('.json')?'application/json':'text/csv'}))
 let a=document.createElement('a');a.href=url;a.download=name;a.click();setTimeout(()=>URL.revokeObjectURL(url),5000)
}
const names=()=>model.drivers.map(j=>j.name)
button('template',()=>{
 check(names().every(x=>!/^[-+=@]/.test(x)&&x!=='time_s'),'Unsupported joint name for CSV.')
 download('positions.csv',['time_s',...names()].join(',')+'\n'+[0,...q].join(',')+'\n')
})
function review(){return {schema:'rigboop.review.1',robot:model.name,urdf_sha256:model.digest,joints:names(),units:'seconds, radians, metres',frames,pose:q,checks:summary,model_notes:model.notes,rig_comparison:mapping,tracking,...reviewTools.record(),scope:'Kinematic review only. Evidence is unverified. No safety or hardware approval.'}}
button('export',()=>{
 check(model,'Open a model first.')
 download('robot-review.json',JSON.stringify(review()))
 text('feedback','Review downloaded. Share it with the matching model.')
})
function validated(cols,rows){
 check(Array.isArray(cols)&&new Set(cols).size===cols.length&&cols.length===model.drivers.length,'Provide each independent joint exactly once.')
 let order=names().map(n=>{let k=cols.indexOf(n);check(k>=0,'Missing joint '+n);return k})
 check(Array.isArray(rows)&&rows.length>0&&rows.length<=20000,'Expected 1–20,000 poses.')
 let start=num(rows[0].t),prev=-Infinity
 return rows.map((r,i)=>{
   let t=num(r.t)-start
   check(t>prev,'Time must increase at pose '+(i+1));prev=t
   check(Array.isArray(r.q)&&r.q.length===cols.length,'Wrong column count at pose '+(i+1))
   let q=order.map((k,index)=>{
     let v=num(r.q[k]),d=model.drivers[index]
     check(v>=d.min&&v<=d.max,d.name+' is outside its declared or coupled limits at pose '+(i+1)+'. Use radians and metres.')
     return v
   })
   return {t,q}
 })
}
openFile('read','trace',async ([file])=>{
 let job=revision
 check(file.size<=32e6,'Review or CSV must be under 32 MB.')
 let s=(await file.text()).trim();if(job!==revision)return
 let data,comparison
 if(/\.json$/i.test(file.name)){
   let r=JSON.parse(s)
   check(r?.schema==='rigboop.review.1'&&r.urdf_sha256===model.digest,'Review does not match this URDF. Open the exact original model first.')
   if(r.stl_files){
     const refs=a=>a.map(x=>JSON.stringify([x.file,x.sha256])).sort().join('|')
     check(Array.isArray(r.stl_files)&&refs(r.stl_files)===refs(model.assetHashes),'Mesh files differ. Open the same STL assets as the review.')
   }
   if(r.rig_comparison?.joints){
     check(Array.isArray(r.rig_comparison.joints)&&r.rig_comparison.joints.length<=1000&&r.rig_comparison.joints.every(j=>typeof j?.name==='string'&&j.name&&Number.isInteger(j.id)),'Invalid rig comparison.')
     comparison=r.rig_comparison
   }
   data=validated(r.joints,r.frames?.length?r.frames:[{t:0,q:r.pose}])
 }else{
   data=readCsv(s)
 }
 if(comparison)compareRig(comparison)
 setFrames(data,/\.json$/i.test(file.name)?'Poses loaded. Check the box settings, reattach evidence and rescan.':data.length>1?'Recording loaded. Play or scrub to review.':'One pose loaded.')
 $('fit').click()
})
openFile('check','rig',async ([file])=>{
 let job=revision;check(file.size<2e6,'Use a rig.json under 2 MB.')
 let rig=JSON.parse(await file.text());if(job!==revision)return
 check(Array.isArray(rig?.joints)&&rig.joints.every(j=>typeof j?.name==='string'&&j.name&&Number.isInteger(j.id)),'Expected a rig.json with joint names and integer IDs.')
 compareRig(rig)
})
function compareRig(rig){
 let list=rig.joints.map(j=>j.name),ids=rig.joints.map(j=>j.id),expected=names()
 let missing=expected.filter(x=>!list.includes(x)),extra=list.filter(x=>!expected.includes(x))
 let problems=[missing.length?'Missing · '+missing.join(', '):'',extra.length?'Extra · '+extra.join(', '):'',new Set(list).size!==list.length?'Duplicate joint names':'',new Set(ids).size!==ids.length?'Duplicate motor IDs':''].filter(Boolean)
 mapping={joints:rig.joints.map(({name,id})=>({name,id})),problems}
 text('mapping',problems.join(' / ')||'All '+list.length+' independent joint names match. Motor IDs are unique. Verify controller order and units separately.')
 $('mapping').style.color=problems.length?'var(--orange)':'var(--mint)'
}
let step=0
const tour=[['load','Open one URDF and its STL files, or practice on this sample.'],['link','Choose a link. Drag the mint target to move it, or orbit to change the direction.'],['inputs','Move one joint at a time. Each slider follows the model’s position limits.'],['teach','Save a pose, move the robot, then save another pose. Play the motion.'],['export','Compare rig.json or load a recording. Export a review to share with the same URDF.']]
function showStep(){
 $('tour').hidden=step>=tour.length
 for(let [id] of tour)$(id).style.outline=''
 if($('tour').hidden)return
 let [id,msg]=tour[step];$(id).style.outline='2px solid var(--mint)'
 text('step',(step+1)+' / '+tour.length);text('tip',msg);text('next',step===tour.length-1?'Done':'Next')
 $(id).scrollIntoView({block:'nearest'})
}
button('guide',()=>{step=0;showStep()})
button('next',()=>{step++;showStep()})
button('finish',()=>{step=tour.length;showStep()})
attempt(sample)

function readCsv(s){
   let lines=s.split(/\r?\n/);check(lines.length<=20001,'Use at most 20,000 samples.')
   let head=lines.shift().split(',').map(x=>x.trim())
   check(head.shift()==='time_s'&&!head.includes('time_s'),'First column must be time_s. Download the template for this model.')
   return validated(head,lines.map(line=>{let [t,...q]=line.split(',');return {t,q}}))
}
openFile('measure','measureFile',async ([file])=>{
 resetTracking()
 let id=traceVersion
 check(frames.length>=2,'Load or teach a planned path with two or more poses first.')
 check(file.size<32000000,'Use a measured CSV under 32 MB.')
 let bytes=await file.arrayBuffer(),fingerprint=await crypto.subtle.digest('SHA-256',bytes)
 if(id!==traceVersion)return
 let actual=readCsv(new TextDecoder().decode(bytes).trim())
 check(actual.length>=2&&Math.abs(actual.at(-1).t-end())<1e-6,'Durations differ. Synchronize and trim both recordings to the same time interval.')
 const stats=model.drivers.map(d=>({joint:d.name,unit:d.type==='prismatic'?'mm':'deg',max_abs:0,rmse:0,time_s:0}))
 let k=1
 for(let a of actual){
   while(k<frames.length-1&&frames[k].t<a.t)k++
   let p=frames[k-1],n=frames[k],u=Math.min(1,(a.t-p.t)/(n.t-p.t))
   for(let [i,s] of stats.entries()){
     let estimate=p.q[i]+(n.q[i]-p.q[i])*u
     let error=Math.abs(a.q[i]-estimate)*(s.unit==='mm'?1000:180/Math.PI)
     s.rmse+=error*error
     if(error>s.max_abs){s.max_abs=error;s.time_s=a.t}
   }
 }
 for(let d of stats)d.rmse=Math.sqrt(d.rmse/actual.length)
 tracking={sha256:Array.from(new Uint8Array(fingerprint),x=>x.toString(16).padStart(2,'0')).join(''),samples:actual.length,alignment:'elapsed time from first sample, linear interpolation of planned positions',independent_joints:stats,source_verified:false}
 let rows=$('deviation')
 rows.replaceChildren()
 for(let d of stats){
   let jump=document.createElement('button');jump.className='link'
   jump.textContent=d.joint+' · peak '+d.max_abs.toFixed(3)+' '+d.unit+' at '+d.time_s.toFixed(3)+' s · RMS '+d.rmse.toFixed(3)+' '+d.unit
   jump.onclick=()=>{pause();seek(d.time_s);$('scene').scrollIntoView({block:'center'})}
   rows.append(jump)
 }
})
button('savePath',()=>{
 check(frames.length>=2,'Save at least two poses or load a recording.')
 check(names().every(x=>!/^[-+=@]/.test(x)&&x!=='time_s'),'Unsupported joint name for CSV.')
 download('motion.csv',['time_s',...names()].join(',')+'\n'+frames.map(f=>[f.t,...f.q].join(',')).join('\n')+'\n')
})
$('viewTrace').onclick=()=>{$('measuredSection').open=true}
button('saveProfile',()=>{
 check(model&&model.drivers.length,'Open a robot with independent joints.')
 check(model.active.every(j=>j.speed!==null),'Supply velocity limits for each moving joint in the URDF.')
 const asset=($('asset').value||prompt('Station or robot ID')||'').trim()
 check(asset,'Enter the equipment ID.')
 const gap=Number(prompt('Maximum allowed time between controller samples, in ms'))
 check(Number.isFinite(gap)&&gap>0,'Enter a positive sample gap.')
 $('asset').value=asset
 const joints=model.drivers.map(d=>{
   const coupled=model.active.filter(j=>j.driver===d&&j.mul!==0)
   const speed=Math.min(...coupled.map(j=>j.speed/Math.abs(j.mul)))
   return {name:d.name,unit:d.type==='prismatic'?'m':'rad',max_speed:speed,
     ...Number.isFinite(d.min)?{min:d.min,max:d.max}:{continuous:true}}
 })
 download('profile.json',JSON.stringify({schema:'rigboop.feedback.1',asset,min_samples:2,max_gap_ms:gap,joints},null,2))
 text('feedback','Draft exported. Check limits, units and sample count before use.')
})
