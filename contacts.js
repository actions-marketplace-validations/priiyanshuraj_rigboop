import * as T from './three.js'
import {MeshBVH} from './bvh.js'
import {obstacle} from './robot-view.js'
const V=T.Vector3,M=T.Matrix4,dir=new V(1,.353741,.571831).normalize()
const toLocal=new M(),inverse=new M(),point=new V(),ray=new T.Ray()
function contains(a,b,matrix){
 // Test a vertex of the other solid. Odd parity assumes closed, non-self-intersecting surfaces.
 point.fromBufferAttribute(b.attributes.position,0).applyMatrix4(matrix)
 if(!a.boundingBox.containsPoint(point))return false
 ray.set(point,dir)
 const hits=a.boundsTree.raycast(ray,T.DoubleSide).map(h=>h.distance).sort((x,y)=>x-y)
 return hits.filter((v,i)=>!i||v-hits[i-1]>1e-9).length%2===1
}
function hit(a,b){
 const A=a.mesh.geometry,B=b.mesh.geometry
 A.boundsTree??=new MeshBVH(A);B.boundsTree??=new MeshBVH(B)
 toLocal.copy(a.mesh.matrixWorld).invert().multiply(b.mesh.matrixWorld)
 return A.boundsTree.intersectsGeometry(B,toLocal)||contains(A,B,toLocal)||contains(B,A,inverse.copy(toLocal).invert())
}
export function detector(m,spec,includeNeighbors){
 let fixture=obstacle(spec),shapes=m.shapes.slice(),pairs=[],skipped=0,neighbors=new Map()
 for(let j of m.joints.values())neighbors.set(j.c,j.p)
 if(fixture)shapes.push({mesh:fixture,link:{name:'[Workcell box]'},box:new T.Box3()})
 for(let [i,a] of shapes.entries()){
   if(!a.mesh.geometry.boundingBox)a.mesh.geometry.computeBoundingBox()
   for(let k=0;k<i;k++){
     let b=shapes[k]
     if(a.link===b.link)continue
     if(!includeNeighbors&&(neighbors.get(a.link)===b.link||neighbors.get(b.link)===a.link)){skipped++;continue}
     if(pairs.length===50000)return {error:'Too many geometry pairs. Simplify the model before scanning.'}
     pairs.push([a,b])
   }
 }
 const scope={box_m:spec,geometry_pairs:pairs.length,excluded_adjacent_pairs:skipped,include_adjacent:includeNeighbors,coverage:m.coverage}
 function test(highlight=false){
   for(let o of shapes)o.box.copy(o.mesh.geometry.boundingBox).applyMatrix4(o.mesh.matrixWorld)
   let found=new Map(),links=new Set()
   for(let [a,b] of pairs){
     if(!a.box.intersectsBox(b.box))continue
     const names=[a.link.name,b.link.name],key=JSON.stringify(names)
     if(found.has(key))continue
     if(hit(a,b)){found.set(key,names);links.add(a.link);links.add(b.link)}
   }
   if(highlight){
     for(let l of m.links.values())for(let mesh of l.children)if(mesh.isMesh)mesh.material.emissive.setHex(links.has(l)?0xb72a0e:0)
     if(fixture)fixture.material.emissive.setHex(links.size?0x712000:0)
   }
   return Array.from(found.values())
 }
 return {test,scope}
}
export function* samples(m,frames){
 if(!frames.length)return
 yield frames[0]
 for(let i=1;i<frames.length;i++){
   let a=frames[i-1],b=frames[i],count=1
   for(let j of m.active){
     let k=j.driver.index,delta=Math.abs(j.mul*(b.q[k]-a.q[k]))
     count=Math.max(count,Math.ceil(delta/(j.type==='prismatic'?.002:Math.PI/90)))
   }
   for(let s=1;s<=count;s++){
     let u=s/count
     yield {t:a.t+(b.t-a.t)*u,q:a.q.map((x,k)=>x+(b.q[k]-x)*u)}
   }
 }
}
