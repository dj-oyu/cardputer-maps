// Decode SHA256SUMS-pinned PLATEAU B3DM leaves using a locally supplied
// Three.js glTF draco_decoder.js (the CommonJS factory, not a URL).
// Usage: node decode_area.cjs /path/to/draco_decoder.js /path/to/inputs
const fs = require('fs'), path = require('path'), crypto = require('crypto')
const file = path.resolve(process.argv[2]), root = path.resolve(process.argv[3])
const factory = new (require('module'))(file)
factory.filename = file
factory._compile(fs.readFileSync(file, 'utf8'), file)

function decode(D, name, sha) {
    const src = path.join(root, name)
    const d = fs.readFileSync(src), u = i => d.readUInt32LE(i)
    if (crypto.createHash('sha256').update(d).digest('hex') !== sha ||
        d.toString('ascii',0,4) !== 'b3dm' || u(4) !== 1 || u(8) !== d.length)
        throw Error('B3DM mismatch: ' + name)
    const off = 28 + u(12) + u(16) + u(20) + u(24)
    const g = JSON.parse(d.subarray(off+20, off+20+u(off+12)))
    if (g.meshes.length !== 1 || g.meshes[0].primitives.length !== 1)
        throw Error('Expected one mesh and primitive: ' + name)
    const prim = g.meshes[0].primitives[0]
    const ext = prim.extensions.KHR_draco_mesh_compression
    const b = g.bufferViews[ext.bufferView], start = off+28+u(off+12)+(b.byteOffset||0)
    if (b.buffer !== 0 || start + b.byteLength > d.length) throw Error(name)
    const dec = new D.Decoder(), mesh = new D.Mesh(), buf = new D.DecoderBuffer()
    buf.Init(new Int8Array(d.buffer,d.byteOffset+start,b.byteLength),b.byteLength)
    const status = dec.DecodeBufferToMesh(buf,mesh)
    if (!status.ok()) throw Error(status.error_msg())
    function read(key) {
        const attr = dec.GetAttributeByUniqueId(mesh,ext.attributes[key])
        const arr = new D.DracoFloat32Array()
        if (!dec.GetAttributeFloatForAllPoints(mesh,attr,arr)) throw Error(key)
        const values = Array.from({length:arr.size()},(_,i)=>arr.GetValue(i))
        D.destroy(arr)
        return values
    }
    const xyz = read('POSITION'), id = read('_BATCHID')
    const faces = [], tri = new D.DracoInt32Array()
    for (let i=0; i<mesh.num_faces(); i++) {
        if (!dec.GetFaceFromMesh(mesh,i,tri)) throw Error('Invalid Draco face')
        faces.push([tri.GetValue(0),tri.GetValue(1),tri.GetValue(2)])
    }
    for (const o of [tri,buf,mesh,dec]) D.destroy(o)
    const center = g.extensions.CESIUM_RTC.center
    fs.writeFileSync(src+'.json', JSON.stringify({sha,center,xyz,id,faces}))
    console.log(name, id.length, faces.length)
}

factory.exports({}).then(D => {
    let count = 0
    for (const line of fs.readFileSync(path.join(root,'SHA256SUMS'),'utf8').split(/\r?\n/)) {
        if (!line.endsWith('.b3dm')) continue
        const m = /^([0-9a-f]{64})\s+\*?([a-zA-Z0-9._-]+\.b3dm)$/.exec(line)
        if (!m) throw Error('Invalid SHA256SUMS entry')
        decode(D,m[2],m[1])
        count++
    }
    if (!count) throw Error('No B3DM leaves in SHA256SUMS')
}).catch(err=>{console.error(err);process.exitCode=1})
