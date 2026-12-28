import {detector,samples} from './contacts.js'
import {requireOK as check} from './urdf.js'
const $=id=>document.getElementById(id),write=(id,s)=>$(id).textContent=s
const motorNames=['shoulder_pan','shoulder_lift','elbow_flex','wrist_flex','wrist_roll','gripper']
const fields=['id','range_min','range_max','homing_offset']
const evidenceFields=['Application risk assessment','Cell layout and safeguarding','Safety functions and stop tests','Operating modes and isolation','Training and operating procedures','Independent assessment or certificate']
async function hash(bytes){return Array.from(new Uint8Array(await crypto.subtle.digest('SHA-256',bytes)),b=>b.toString(16).padStart(2,'0')).join('')}
function validateMotors(obj,baseline){
 check(obj&&Object.keys(obj).length===6,'Expected exactly six SO-101 motors.')
 for(let [i,name] of motorNames.entries()){
   let d=obj[name]
   check(d&&fields.every(k=>Number.isInteger(d[k]))&&d.id===i+1&&d.range_min>=0&&d.range_max<=4095&&d.range_min<d.range_max&&Math.abs(d.homing_offset)<=2047&&(baseline?[0,1].includes(d.drive_mode):d.model===777),'Invalid '+name+' register values, ID or model.')
 }
 return Object.fromEntries(motorNames.map(n=>[n,Object.fromEntries([...fields,baseline?'drive_mode':'model'].map(k=>[k,obj[n][k]]))]))
}
export function inspection({state,pause,seek,download,attempt,openFile}){
 let model,det,box,scan,now,job=0,gen=0,hardware,base,comparison,hardwareProblem='',docs=[],sampleModel=false
 function updateHardware(){
   comparison=null
   let s=[],error=false
   if(hardwareProblem){s.push(hardwareProblem);error=true}
   if(hardware){
     s.push('Imported serial report · '+hardware.status+' · source unverified.')
     if(hardware.status!=='PASS'){s.push(hardware.issues.join(', '));error=true}
     let names=model.drivers.map(j=>j.name)
     if(names.length!==6||!motorNames.every(n=>names.includes(n))){s.push('Joint names differ from this model.');error=true}
     else s.push(sampleModel?'Sample model only. No physical identity established.':'Joint names match. Device identity unverified.')
     write('registers','Motor · ID · min / max · offset (ticks)\n'+motorNames.map(n=>{
       let d=hardware.motors[n];return n+' · '+d.id+' · '+d.range_min+' / '+d.range_max+' · '+d.homing_offset
     }).join('\n'))
   }else{write('registers','No readings.');s.push('No serial report loaded.')}
   if(hardware&&base){
     comparison=[]
     for(let n of motorNames)for(let k of fields){
       let expected=base.motors[n][k],actual=hardware.motors[n][k]
       if(expected!==actual)comparison.push({joint:n,field:k,expected,actual})
     }
     s.push(comparison.length?comparison.map(o=>o.joint+'.'+o.field+' · '+o.expected+' → '+o.actual).join('\n'):'Six IDs, position limits and offsets match the supplied file.')
     if(comparison.length)error=true
   }else s.push(base?'Calibration loaded. Waiting for readings.':'Add a reviewed SO-101 calibration for independent comparison.')
   write('deviceStatus',s.join('\n'));$('deviceStatus').classList.toggle('warn',error)
   $('removeEvidence').hidden=!hardware&&!base&&!hardwareProblem
 }
 let evidenceJob=0
 async function serial(file,isBaseline){
   let current=++evidenceJob
   if(isBaseline)base=null;else hardware=null
   hardwareProblem='Reading locally…';updateHardware()
   try{
     check(file.size<4000000,'Use a JSON file under 4 MB.')
     let bytes=await file.arrayBuffer(),data=JSON.parse(new TextDecoder().decode(bytes)),sha256=await hash(bytes)
     if(current!==evidenceJob)return
     if(isBaseline)base={sha256,motors:validateMotors(data,true)}
     else{
       check(data?.bus?.source==='serial'&&!data.checks?.includes('virtual_calibration'),'Expected serial readings. Demo and offline reports are excluded.')
       check(data.schema_version===1&&Array.isArray(data.checks)&&data.checks.includes('live_calibration')&&data.issues&&typeof data.issues==='object'&&!Array.isArray(data.issues),'Incomplete serial check. No comparison made. '+Object.keys(data.issues||{}).join(', '))
       let issues=Object.keys(data.issues)
       check((data.status==='PASS'&&data.exit_code===0&&!issues.length)||(data.status==='FAIL'&&data.exit_code===1&&issues.length),'Inconsistent CLI report.')
       hardware={sha256,status:data.status,issues,motors:validateMotors(data.bus.motors,false),source:'user-supplied serial JSON, unauthenticated'}
     }
     hardwareProblem=''
   }catch(e){if(current===evidenceJob)hardwareProblem='File rejected · '+e.message}
   finally{if(current===evidenceJob)updateHardware()}
 }
 openFile('deviceRead','deviceInput',([f])=>serial(f,false))
 openFile('baseline','baselineInput',([f])=>serial(f,true))
 function clearHardware(){evidenceJob++;hardware=base=null;hardwareProblem='';updateHardware()}
 $('removeEvidence').onclick=clearHardware
 function resetDocs(){
   $('evidenceList').replaceChildren()
   for(let id of ['owner','asset','revision','actionsOpen'])$(id).value=''
   docs=evidenceFields.map(title=>{
     let row=document.createElement('div'),name=document.createElement('span'),status=document.createElement('select'),info=document.createElement('small'),button=document.createElement('button'),file=document.createElement('input')
     row.className='evidenceItem';name.textContent=title;status.setAttribute('aria-label',title)
     for(let s of ['Unreviewed','Open issue','Reviewed','Out of scope'])status.add(new Option(s,s))
     info.textContent='No file';button.className='link';button.textContent='Attach';button.setAttribute('aria-label','Attach '+title)
     file.type='file';file.hidden=true
     let record={title,status:'Unreviewed',attachment:null}
     status.onchange=()=>{record.status=status.value;count()}
     button.onclick=()=>{
       if(!record.attachment){file.click();return}
       record.attachment=null;info.textContent='No file';button.textContent='Attach';status.value=record.status='Unreviewed';count()
     }
     file.onchange=()=>attempt(async()=>{
       let f=file.files[0];file.value='';if(!f)return
       check(f.size>0&&f.size<=64e6,'Use a non-empty evidence file up to 64 MB.')
       button.disabled=true;info.textContent='Fingerprinting…'
       try{
         record.attachment={name:f.name,bytes:f.size,sha256:await hash(await f.arrayBuffer())}
         info.textContent=f.name;button.textContent='Remove';count()
       }finally{button.disabled=false}
     })
     row.append(name,status,info,button,file);$('evidenceList').append(row);return record
   })
   count()
 }
 function count(){
   write('evidenceStatus',docs.filter(d=>d.attachment).length+' / '+docs.length+' files referenced · '+docs.filter(d=>d.status==='Open issue'||d.status==='Unreviewed').length+' open or unreviewed. Self-reported. No approval issued.')
 }
 function invalidate(){
   job++;scan=null
   write('pathText','Motion scan pending. Save poses or load a recording, then scan.')
   $('jumpContact').hidden=true;write('scanPath','Scan motion')
 }
 function rebuild(){
   invalidate()
   det=detector(model,box,$('near').checked)
   let c=model.coverage
   write('coverage',det.error||[det.scope.geometry_pairs+' geometry pairs tested per pose · '+det.scope.excluded_adjacent_pairs+' adjacent pairs excluded.',
     ...Object.entries(c).map(([k,v])=>k+' ('+v.length+') · '+(v.join(', ')||'none'))].join('\n'))
   $('scanPath').disabled=!!det.error||!det.scope.geometry_pairs
 }
 function current(){
   let disabled=det.error||(!det.scope.geometry_pairs?'No comparable geometry pairs. Add shapes, include adjacent links or define a fixture.':'')
   try{
     now=disabled?null:det.test(true)
   }catch(e){now=null;disabled='Cannot evaluate this geometry.';det.error=disabled;invalidate()}
   const n=now?.length,partial=model.coverage.partial.length||model.coverage.unmodelled.length
   let msg=disabled||(n?now.slice(0,5).map(p=>p.join(' ↔ ')).join('\n'):'No contact detected in this pose.')
   if(partial)msg+=sampleModel?'\nThe tool reference frame has no solid.':'\nIncomplete geometry. See coverage.'
   write('contactText',msg);write('contactBadge',disabled?'No check':n?n+' contact'+(n===1?'':'s'):partial&&!sampleModel?'Partial view':'No contact')
   for(let id of ['contactText','contactBadge'])$(id).classList.toggle('warn',!!(disabled||n||(partial&&!sampleModel)))
 }
 function reapply(){pause();rebuild();state().draw()}
 $('near').onchange=reapply
 function applyBox(){
   let values=[...$('boxForm').querySelectorAll('input')].map(el=>el.valueAsNumber/1000)
   check(values.every(n=>Number.isFinite(n)&&Math.abs(n)<1000)&&values.slice(3).every(n=>n>0),'Box size must be positive. Enter all six fields in mm.')
   box={center:values.slice(0,3),size:values.slice(3)};reapply()
 }
 $('fixture').onchange=()=>{
   $('boxForm').hidden=!$('fixture').checked
   if($('fixture').checked)attempt(applyBox)
   else{box=null;reapply()}
 }
 for(let el of $('boxForm').querySelectorAll('input'))el.oninput=()=>{
   box=null;reapply();write('pathText','Edited box is excluded until you click Apply box.')
 }
 $('setBox').onclick=()=>attempt(applyBox)
 $('scanPath').onclick=()=>attempt(async()=>{
   if($('scanPath').textContent==='Cancel'){invalidate();return}
   pause();let frames=state().frames
   check(frames.length,'Save a pose or open a recording first.')
   check(!$('fixture').checked||box,'Apply the workcell box first.')
   invalidate();let token=job
   let count=0,hits=0,first=null,start=performance.now(),complete=true
   write('scanPath','Cancel')
   try{
     for(let sample of samples(model,frames)){
       if(count>=25000){complete=false;break}
       model.apply(sample.q);let contacts=det.test();count++
       if(contacts.length){hits++;first??={time_s:sample.t,pairs:contacts}}
       if(performance.now()-start>18){
         model.apply(state().q);write('pathText',count+' samples checked…')
         await new Promise(resolve=>requestAnimationFrame(resolve))
         if(job!==token)return
         start=performance.now()
       }
     }
     scan={complete,samples:count,samples_with_contacts:hits,first,max_step_degrees:2,max_step_mm:2}
     write('pathText',(complete?'':'Incomplete · sample cap reached. ')+hits+' / '+count+' sampled poses with contact.'+(first?' First at '+first.time_s.toFixed(3)+' s · '+first.pairs[0].join(' ↔ '):''))
     $('jumpContact').hidden=!first
   }finally{if(job===token){model.apply(state().q);write('scanPath','Scan motion')}}
 })
 $('jumpContact').onclick=()=>{if(scan?.first){pause();seek(scan.first.time_s);$('scene').scrollIntoView({block:'center'})}}
 function record(){
   return {model_source:sampleModel?'sample':'local',stl_files:model.assetHashes,collision:{geometry:det.scope||null,reason_unavailable:det.error||null,box_pending:$('fixture').checked&&!box,current_contacts:now,scan,limitations:'Sampled triangle geometry only. Gaps and false detections possible.'},readback:{serial:hardware,calibration:base,differences:comparison,notice:hardwareProblem,source_verified:false}}
 }
 $('pack').onclick=()=>attempt(()=>{
   check(model,'Open a model first.')
   check(![...$('evidenceList').querySelectorAll('button')].some(b=>b.disabled),'Wait for file fingerprints.')
   let s=state()
   download('rigboop-evidence.json',JSON.stringify({
    schema:'rigboop.evidence.1',created_utc:new Date().toISOString(),status:'UNVERIFIED REVIEW RECORD · NO CERTIFICATION OR OPERATING APPROVAL',
    asset:$('asset').value,configuration:$('revision').value,owner:$('owner').value,open_actions:$('actionsOpen').value,
    self_reported:docs,review:s.review(),missing_files:docs.filter(d=>!d.attachment).map(d=>d.title),
    limitations:'No assessment of safety functions, physical installation or regulatory compliance. Attach original records separately.'
   },null,2))
 })
 return {current,invalidate,record,init(m,isSample){
   model=m;sampleModel=isSample;box=null;$('boxForm').hidden=true;$('fixture').checked=$('near').checked=false
   clearHardware();resetDocs();rebuild()
 }}
}
