import * as T from './three.js'
const $=s=>document.getElementById(s),canvas=$('model'),V=T.Vector3
let renderer,ctx,model,focus,show=false,yaw=-1.15,tilt=.39,radius=1,zoom=1,w,h
const scene=new T.Scene(),camera=new T.OrthographicCamera(-1,1,1,-1,.001,100)
const center=new V(),sceneLight=new T.DirectionalLight(0xfafffa,2.6),rim=new T.DirectionalLight(0x97ffdc,2)
sceneLight.position.set(.6,-2,3);rim.position.set(-2,2,1)
scene.add(new T.HemisphereLight(0xeefbff,0x93afb2,1.75),sceneLight,rim)
const gl=canvas.getContext('webgl2',{antialias:true,alpha:true})
if(gl)renderer=new T.WebGLRenderer({canvas,context:gl,alpha:true,antialias:true})
else ctx=canvas.getContext('2d')
let grid,bones=new T.Group()
scene.add(bones)
function dispose(o){if(!o)return;o.removeFromParent();o.traverse(n=>{n.geometry?.dispose();n.material?.dispose()})}
function world(link){return new V().setFromMatrixPosition(link.matrixWorld)}
function project(v){let p=v.clone().project(camera);return {x:w*(1+p.x)/2,y:h*(1-p.y)/2}}
function target(){return world(focus)}
function draw(){
 if(!model||!focus)return
 let p=target(),{x,y}=project(p)
 $('handle').style.left=x+'px';$('handle').style.top=y+'px'
 $('xyz').textContent='XYZ  '+p.toArray().map(x=>(x*1000).toFixed(1)).join('  ')+' mm'
 if(renderer){
   bones.visible=show
   if(show)for(let o of bones.children){
     const j=o.userData.joint
     if(o.isLine){o.geometry.setFromPoints([world(j.p),world(j.c)]);o.frustumCulled=false}
     else o.position.copy(world(j.c))
   }
   renderer.render(scene,camera)
 }else{
   ctx.clearRect(0,0,w,h)
   for(let j of model.joints.values()){
     let a=project(world(j.p)),b=project(world(j.c))
     ctx.beginPath();ctx.moveTo(a.x,a.y);ctx.lineTo(b.x,b.y)
     ctx.lineWidth=9;ctx.strokeStyle='#c7d6db';ctx.stroke()
   }
   for(let l of model.links.values()){
     let a=project(world(l));ctx.beginPath();ctx.arc(a.x,a.y,7,0,Math.PI*2)
     ctx.strokeStyle='#10191a';ctx.lineWidth=3;ctx.fillStyle='#60efc1';ctx.fill();ctx.stroke()
   }
 }
}
function frame(){
 if(!model)return
 w=canvas.clientWidth;h=canvas.clientHeight;if(!w||!h)return
 let res=Math.min(2,devicePixelRatio||1)
 if(renderer){renderer.setPixelRatio(res);renderer.setSize(w,h,false)}
 else{canvas.width=w*res;canvas.height=h*res;ctx.setTransform(res,0,0,res,0,0)}
 let ext=radius*1.12/zoom,dx=ext*Math.max(1,w/h),dy=ext*Math.max(1,h/w)
 Object.assign(camera,{left:-dx,right:dx,top:dy,bottom:-dy,near:radius*.001,far:radius*30})
 camera.position.set(Math.cos(yaw)*Math.cos(tilt),Math.sin(yaw)*Math.cos(tilt),Math.sin(tilt)).multiplyScalar(radius*8).add(center)
 camera.up.set(0,0,1);camera.lookAt(center);camera.updateProjectionMatrix();camera.updateMatrixWorld();draw()
}
function fit(){
 let box=new T.Box3().setFromObject(model.root)
 for(let l of model.links.values())box.expandByPoint(world(l))
 box.getCenter(center);radius=Math.max(.025,box.getSize(new V()).length()/2)
 zoom=1
 dispose(grid)
 grid=new T.GridHelper(radius*8,32,0x759d96,0x62807d);grid.rotation.x=Math.PI/2
 grid.material.transparent=true;grid.material.opacity=.22
 grid.position.set(center.x,center.y,box.min.z-.001*radius);scene.add(grid)
 frame()
}
function toggle(){
 $('bones').setAttribute('aria-pressed',String(show));$('bones').disabled=!renderer||!model.visuals
 model.root.traverse(o=>{if(o.isMesh)o.visible=!show&&!o.userData.hiddenShape})
 draw()
}
export function setup(m,sample){
 dispose(model?.root);dispose(bones);bones=new T.Group()
 model=m;scene.add(m.root);yaw=-1.15;tilt=.39
 $('link').replaceChildren()
 let leaves=new Set(m.links.values())
 for(let j of m.joints.values())leaves.delete(j.p)
 const links=[...leaves,...[...m.links.values()].filter(l=>!leaves.has(l))]
 for(let l of links)$('link').add(new Option(l.name,l.name))
 focus=links.find(l=>/^(tool|tool0|tcp|ee_link)$/i.test(l.name))||links[0]
 $('link').value=focus.name
 $('mode').textContent=(sample?'Sample':'Local URDF')+' · '+(!renderer?'Joint view':m.visuals?'3D':'Skeleton')
 show=!renderer||!m.visuals||m.notes.some(n=>/Omitted|Unsupported/.test(n))&&!m.notes.some(n=>n.startsWith('Using collision'))
 fit()
 scene.add(bones)
 for(let j of m.joints.values()){
   let line=new T.Line(new T.BufferGeometry(),new T.LineBasicMaterial({color:0xe8fcfc}))
   let dot=new T.Mesh(new T.SphereGeometry(radius*.027,12,10),new T.MeshBasicMaterial({color:j.type==='fixed'?0x91a3a3:0x60efc1}))
   dot.userData.joint=line.userData.joint=j;bones.add(dot,line)
 }
 toggle()
}
function drag(el,move){
 let last
 el.onpointerdown=e=>{if(!model||!e.isPrimary)return;last=e;el.setPointerCapture(e.pointerId)}
 el.onpointermove=e=>{if(last&&el.hasPointerCapture(e.pointerId)){move(e,last);last=e}}
 el.onlostpointercapture=()=>last=null
}
export function controls(get,change){
 drag(canvas,(e,p)=>{yaw-=(e.clientX-p.clientX)*.012;tilt=T.MathUtils.clamp(tilt+(e.clientY-p.clientY)*.01,-1.51,1.51);frame()})
 drag($('handle'),e=>{
   const rect=canvas.getBoundingClientRect(),x=e.clientX-rect.left,y=e.clientY-rect.top
   let q=get().slice(),best=Infinity,answer=q.slice()
   // Project the Jacobian into screen coordinates. Constrain each update to the coupled bounds.
   for(let i=0;i<18;i++){
     model.apply(q)
     let t=target(),p=project(t),dx=x-p.x,dy=y-p.y,err=Math.hypot(dx,dy)
     if(err<best){answer=q.slice();best=err}
     if(err<1.5)break
     let jac=q.map(()=>[0,0])
     for(let j of model.active){
       let ancestor=focus;while(ancestor&&ancestor!==j.c)ancestor=ancestor.parent
       if(!ancestor)continue
       let axis=j.axis.clone().transformDirection(j.mount.matrixWorld)
       let v=j.type==='prismatic'?axis:axis.cross(t.clone().sub(world(j.mount)))
       let r=project(t.clone().addScaledVector(v,j.mul)),a=jac[j.driver.index]
       a[0]+=r.x-p.x;a[1]+=r.y-p.y
     }
     let a=20,b=0,c=20
     for(let [u,v] of jac){a+=u*u;b+=u*v;c+=v*v}
     let det=a*c-b*b
     for(let d of model.drivers){
       let [u,v]=jac[d.index],cap=d.type==='prismatic'?radius*.1:.15
       let delta=(u*(c*dx-b*dy)+v*(a*dy-b*dx))/det
       q[d.index]=T.MathUtils.clamp(q[d.index]+T.MathUtils.clamp(delta,-cap,cap),d.min,d.max)
     }
   }
   change(answer,best<6?'Link guided. Save this pose to keep it.':'Target out of reach in this view. Try another angle or link.')
 })
 $('link').onchange=()=>{focus=model.links.get($('link').value);draw()}
 $('bones').onclick=()=>{show=!show;toggle()}
 $('fit').onclick=()=>{if(model)fit()}
 for(let id of ['plus','minus'])$(id).onclick=()=>{zoom=T.MathUtils.clamp(zoom*(id==='plus'?1.25:.8),.15,10);frame()}
 new ResizeObserver(frame).observe(canvas)
}
export function update(q){model.apply(q);draw()}

let fixture
export function obstacle(spec){
 dispose(fixture);fixture=null
 if(spec){
   fixture=new T.Mesh(new T.BoxGeometry(...spec.size),new T.MeshStandardMaterial({color:0xff995d,transparent:true,opacity:.36,depthWrite:false,side:T.DoubleSide}))
   fixture.position.fromArray(spec.center);scene.add(fixture);fixture.updateMatrixWorld()
 }
 return fixture
}
