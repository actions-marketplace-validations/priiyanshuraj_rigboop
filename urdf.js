import * as T from './three.js'
export function requireOK(ok,s){if(!ok)throw Error(s)}
const kids=(e,k)=>Array.from(e.children).filter(x=>x.tagName===k)
const child=(e,k)=>kids(e,k)[0]
const attr=(e,k,d)=>e?.getAttribute(k)??d
function key(e,k='name'){let v=attr(e,k,'').trim();requireOK(v&&v.length<180&&!/[\r\n,"]/.test(v),'Missing or unsupported '+k+' on '+(e?.tagName||'joint'));return v}
export function num(v){
 requireOK((typeof v==='number'||(typeof v==='string'&&/^[+-]?(?:\d+\.?\d*|\.\d+)(?:e[+-]?\d+)?$/i.test(v.trim())))&&Number.isFinite(+v)&&Math.abs(+v)<1e8,'Expected a finite numeric value. Check limits, axes and units.')
 return +v
}
function vec(v,n=3){let a=v.trim().split(/\s+/).map(num);requireOK(a.length===n,'Expected '+n+' coordinates');return a}
function origin(node,e){
 let o=child(e,'origin')
 requireOK(!o?.hasAttribute('quat_xyzw'),'Quaternion origins are unsupported. Use xyz and rpy.')
 node.position.fromArray(vec(attr(o,'xyz','0 0 0')))
 node.rotation.set(...vec(attr(o,'rpy','0 0 0')),'ZYX')
}
function stl(buf,budget){
 let data=new DataView(buf),n=buf.byteLength>=84?data.getUint32(80,true):0,xyz
 if(n>0&&84+n*50===buf.byteLength){
   requireOK(n<=budget,'STL exceeds the triangle budget.')
   xyz=new Float32Array(n*9)
   for(let i=0;i<n;i++)for(let j=0;j<9;j++)xyz[i*9+j]=data.getFloat32(96+i*50+j*4,true)
 }else{
   requireOK(buf.byteLength<16000000,'Invalid or oversized text STL.')
   xyz=[]
   for(let m of new TextDecoder().decode(buf).matchAll(/^\s*vertex\s+(\S+)\s+(\S+)\s+(\S+)/gmi)){
     requireOK(xyz.length<budget*9,'STL exceeds the triangle budget.')
     xyz.push(num(m[1]),num(m[2]),num(m[3]))
   }
 }
 requireOK(xyz.length>0&&xyz.length%9===0&&xyz.every(v=>Number.isFinite(v)&&Math.abs(v)<1e8),'Invalid STL geometry.')
 const g=new T.BufferGeometry()
 g.setAttribute('position',new T.Float32BufferAttribute(xyz,3));g.computeVertexNormals()
 return g
}
export async function parseRobot(file,assets){
 requireOK(file.size<4e6,'Use a URDF under 4 MB.')
 let bytes=await file.arrayBuffer(),xml=new TextDecoder().decode(bytes)
 requireOK(!/<!DOCTYPE|<!ENTITY|<xacro:|\$\{/i.test(xml),'Open an expanded URDF with no Xacro, DTDs or entities.')
 let doc=new DOMParser().parseFromString(xml,'application/xml'),robot=doc.documentElement
 requireOK(robot.tagName==='robot'&&!doc.querySelector('parsererror'),'Expected a valid URDF robot element.')
 const digest=Array.from(new Uint8Array(await crypto.subtle.digest('SHA-256',bytes)),b=>b.toString(16).padStart(2,'0')).join('')
 const links=new Map(),joints=new Map(),drivers=[],notes=[],names=new Set(),root=new T.Group()
 let list=kids(robot,'link')
 requireOK(list.length&&list.length<=256&&kids(robot,'joint').length===list.length-1,'Expected a single robot tree with 1–256 links.')
 for(let e of list){
   let name=key(e);requireOK(!links.has(name),'Duplicate link '+name)
   let link=new T.Group();link.name=name;links.set(name,link)
 }
 for(let e of kids(robot,'joint')){
   let name=key(e),type=attr(e,'type'),p=links.get(key(child(e,'parent'),'link')),c=links.get(key(child(e,'child'),'link'))
   requireOK(!joints.has(name)&&p&&c&&!names.has(c)&&c!==p,'Duplicate joint, parent conflict or unknown link at '+name)
   requireOK(['fixed','continuous','prismatic','revolute'].includes(type),'Unsupported joint type at '+name+' · '+type)
   names.add(c)
   let mount=new T.Group();origin(mount,e)
   let j={name,type,p,c,mount}
   joints.set(name,j)
   if(type==='fixed')continue
   j.axis=new T.Vector3(...vec(attr(child(e,'axis'),'xyz','1 0 0')))
   requireOK(j.axis.length()>1e-9,'Zero axis at '+name);j.axis.normalize()
   let l=child(e,'limit'),m=child(e,'mimic')
   if(type!=='continuous')requireOK(l?.hasAttribute('lower')&&l.hasAttribute('upper'),'Missing position limits for '+name)
   j.lo=type==='continuous'?-Infinity:num(attr(l,'lower'))
   j.hi=type==='continuous'?Infinity:num(attr(l,'upper'))
   requireOK(j.hi>=j.lo,'Reversed bounds at '+name)
   j.speed=l?.hasAttribute('velocity')?num(attr(l,'velocity')):null
   requireOK(j.speed===null||j.speed>=0,'Negative velocity limit at '+name)
   if(m){j.ref=key(m,'joint');j.a=num(attr(m,'multiplier',1));j.b=num(attr(m,'offset',0))}
   else{j.index=drivers.length;drivers.push(j);j.min=j.lo;j.max=j.hi}
 }
 let roots=[...links.values()].filter(l=>!names.has(l))
 requireOK(roots.length===1,'Expected one root link.')
 let seen=new Set(roots)
 for(let l of seen)for(let j of joints.values())if(j.p===l){j.p.add(j.mount);j.mount.add(j.c);seen.add(j.c)}
 requireOK(seen.size===links.size,'Disconnected links or cycle in model.')
 root.add(roots[0])
 const active=[...joints.values()].filter(j=>j.type!=='fixed')
 for(let j of active){
   let d=j,mul=1,add=0,chain=new Set()
   while(d.ref){
     requireOK(!chain.has(d),'Circular mimic at '+j.name);chain.add(d)
     add+=mul*d.b;mul*=d.a;d=joints.get(d.ref)
     requireOK(d&&d.type!=='fixed'&&Number.isFinite(add)&&Number.isFinite(mul),'Invalid mimic source for '+j.name)
   }
   Object.assign(j,{driver:d,mul,add})
   if(mul===0)requireOK(add>=j.lo&&add<=j.hi,'Invalid locked mimic '+j.name)
   else {
     let x=(j.lo-add)/mul,y=(j.hi-add)/mul
     d.min=Math.max(d.min,Math.min(x,y));d.max=Math.min(d.max,Math.max(x,y))
     requireOK(d.min<=d.max,'Conflicting coupled limits for '+j.name)
   }
 }
 let colors=new Map(),files=new Map(),cache=new Map(),budget=800000,visuals=0,proxy=false
 for(let m of kids(robot,'material'))if(child(m,'color'))colors.set(attr(m,'name'),attr(child(m,'color'),'rgba'))
 for(let f of assets.filter(x=>/\.stl$/i.test(x.name))){
   requireOK(!files.has(f.name),'Choose one STL per filename · '+f.name)
   files.set(f.name,f)
 }
 let total=0
 const shapes=[],coverage={collision:[],visual:[],unmodelled:[],partial:[]},assetHashes=[]
 for(let e of list){
   let link=links.get(key(e)),display=[],solids=[]
   for(let kind of ['visual','collision']){

     for(let vis of kids(e,kind)){
       requireOK(++total<=1000,'Too many visual elements.')
       let shape=child(vis,'geometry')?.firstElementChild,g,scale=[1,1,1]
       if(!shape){notes.push('Missing geometry · '+link.name);continue}
       let size=k=>{let s=num(attr(shape,k));requireOK(s>0,'Invalid size on '+link.name);return s}
       if(shape.tagName==='box'){let a=vec(attr(shape,'size',''));requireOK(a.every(x=>x>0),'Invalid box');g=new T.BoxGeometry(...a)}
       if(shape.tagName==='sphere')g=new T.SphereGeometry(size('radius'),20,14)
       if(shape.tagName==='cylinder')g=new T.CylinderGeometry(size('radius'),size('radius'),size('length'),32).rotateX(Math.PI/2)
       if(shape.tagName==='mesh'){
         let base=attr(shape,'filename','').split(/[\\/]/).pop(),asset=files.get(base)
         if(!asset){notes.push('Omitted mesh · '+base);continue}
         if(!cache.has(base)){requireOK(asset.size<42e6,'Use smaller STL files.');let buf=await asset.arrayBuffer()
           cache.set(base,stl(buf,budget))
           assetHashes.push({file:base,sha256:Array.from(new Uint8Array(await crypto.subtle.digest('SHA-256',buf)),x=>x.toString(16).padStart(2,'0')).join('')})}
         g=cache.get(base);scale=vec(attr(shape,'scale','1 1 1'))
         requireOK(scale.every(v=>v!==0),'Zero mesh scale at '+link.name)
       }
       if(!g){notes.push('Unsupported geometry · '+shape.tagName);continue}
       budget-=(g.index?.count??g.attributes.position.count)/3;requireOK(budget>=0,'Use a model under 800,000 triangles.')
       let mat=child(vis,'material'),rgba=attr(childSafe(mat,'color'),'rgba',colors.get(attr(mat,'name')))
       let color=rgba?new T.Color(...vec(rgba,4).slice(0,3)):new T.Color(0x9cbdca)
       let mesh=new T.Mesh(g,new T.MeshStandardMaterial({color,metalness:.21,roughness:.47,side:T.DoubleSide}))
       origin(mesh,vis);mesh.scale.fromArray(scale);link.add(mesh)
       ;(kind==='collision'?solids:display).push(mesh)
     }
   }
   let shown=display.length?display:solids,used=solids.length?solids:display
   if(!display.length&&solids.length)proxy=true
   for(let mesh of solids)mesh.visible=!(mesh.userData.hiddenShape=!!display.length)
   for(let mesh of used)shapes.push({link,mesh,box:new T.Box3()})
   visuals+=shown.length
   coverage[solids.length?'collision':display.length?'visual':'unmodelled'].push(link.name)
   if(solids.length<kids(e,'collision').length||(!solids.length&&display.length<kids(e,'visual').length))coverage.partial.push(link.name)
 }
 if(proxy)notes.push('Using collision shapes for some links.')
 if(!visuals)notes.push('No usable shapes. Showing joint layout only.')
 const initial=drivers.map(d=>Math.min(d.max,Math.max(d.min,0)))
 function apply(q){
   for(let j of active){
     let v=q[j.driver.index]*j.mul+j.add
     if(j.type==='prismatic')j.c.position.copy(j.axis).multiplyScalar(v)
     else j.c.quaternion.setFromAxisAngle(j.axis,v)
   }
   root.updateMatrixWorld(true)
 }
 apply(initial)
 return {name:key(robot),digest,root,links,joints,drivers,initial,active,apply,visuals,coverage,shapes,assetHashes,notes:[...new Set(notes)]}
}
function childSafe(e,k){return e&&child(e,k)}
