// node decode_landmarks.cjs path/to/three/examples/jsm/libs/draco/gltf/draco_decoder.js path/to/plateau output_dir
const fs=require('fs'),path=require('path'),crypto=require('crypto')
const file=path.resolve(process.argv[2]),folder=process.argv[3]
const out=process.argv[4]
fs.mkdirSync(out,{recursive:true})
const manifest=JSON.parse(fs.readFileSync(path.join(__dirname,'landmarks.json'),'utf8'))
// Three ships this CommonJS factory under a type:module package.
const m=new (require('module'))(file)
m.filename=file
m._compile(fs.readFileSync(file,'utf8'),file)
m.exports({}).then(D=>{
for(const {sha256:sha,file:name,feature_id} of Object.values(manifest)){
 const glb=name.endsWith('.glb')
 const d=fs.readFileSync(path.join(folder,name)),u=i=>d.readUInt32LE(i)
 if(crypto.createHash('sha256').update(d).digest('hex')!==sha)throw Error(name)
 let off=glb?0:28+u(12)+u(16)+u(20)+u(24),g=JSON.parse(d.subarray(off+20,off+20+u(off+12)))
 const tris=[]
 for (const [ix,prim] of g.meshes[0].primitives.entries()){
 const ext=prim.extensions.KHR_draco_mesh_compression,b=g.bufferViews[ext.bufferView]
 let start=off+28+u(off+12)+(b.byteOffset||0)
 const dec=new D.Decoder(),mesh=new D.Mesh(),buf=new D.DecoderBuffer()
 buf.Init(new Int8Array(d.buffer,d.byteOffset+start,b.byteLength),b.byteLength)
 let status=dec.DecodeBufferToMesh(buf,mesh)
 if(!status.ok())throw Error(status.error_msg())
 function read(k){
 let attr=dec.GetAttributeByUniqueId(mesh,ext.attributes[k]),arr=new D.DracoFloat32Array()
 if(!dec.GetAttributeFloatForAllPoints(mesh,attr,arr))throw Error(k)
 const a=Array.from({length:arr.size()},(_,i)=>arr.GetValue(i));D.destroy(arr);return a
 }
 const xyz=read('POSITION'),id=read(glb?'_FEATURE_ID_0':'_BATCHID'),faces=[],tri=new D.DracoInt32Array()
 for(let i=0;i<mesh.num_faces();i++){dec.GetFaceFromMesh(mesh,i,tri);faces.push([tri.GetValue(0),tri.GetValue(1),tri.GetValue(2)])}

 const center=glb?[g.nodes[0].translation[0],-g.nodes[0].translation[2],g.nodes[0].translation[1]]:g.extensions.CESIUM_RTC.center
 for(const t of faces) if(id[t[0]]===feature_id){
   if(!t.every(i=>id[i]===feature_id))throw Error('mixed feature')
   tris.push(t.map(i=>[center[0]+xyz[3*i],center[1]-xyz[3*i+2],center[2]+xyz[3*i+1]]))
 }
 for(const o of [tri,buf,mesh,dec])D.destroy(o)
 }
 if(!tris.length)throw Error(name)
 fs.writeFileSync(path.join(out,name+'.json'),JSON.stringify(tris))
 console.log(name,tris.length)
}
}).catch(err=>{console.error(err);process.exitCode=1})
