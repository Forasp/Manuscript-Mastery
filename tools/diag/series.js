const fs=require('fs');
const L=fs.readFileSync(process.argv[2],'utf8').trim().split('\n').map(l=>JSON.parse(l)).filter(x=>x.mem&&x.mem.wasm);
console.log('t      rPriv rWS  wasm jsTot audio fetchAB sumR  unR | gPriv gWS  texD3D bufD3D sumG unG | meshTex matTex(459) wB/s cE/s');
let prev=null;
L.forEach((r,i)=>{ if(i%8&&i!==L.length-1)return; const m=r.mem,g=m.gpu,s=x=>(g.sites.find(z=>z[0]===x)||[0,0,0])[2];
 const up=prev?[(g.upload.writeBuffer_mb-prev.w)/((r.t-prev.t)/1000),(g.upload.copyExternal_mb-prev.c)/((r.t-prev.t)/1000)]:[0,0];
 prev={t:r.t,w:g.upload.writeBuffer_mb,c:g.upload.copyExternal_mb};
 console.log([ (r.t/1000).toFixed(0).padStart(5), r.proc.renderer_mb,r.proc.renderer_ws_mb,m.wasm.reserved_mb,m.js.total_mb,m.live.audiobuffer.mb,m.live['fetch arraybuffer'].mb,m.sum.renderer_mb,r.unaccounted.renderer_mb,'|',r.proc.gpu_mb,r.proc.gpu_ws_mb,g.textures.d3d_mb,g.buffers.d3d_mb,m.sum.gpu_mb,r.unaccounted.gpu_mb,'|',s('texture rhi_webgpu.js:417'),s('texture rhi_webgpu.js:459'),up[0].toFixed(1),up[1].toFixed(1)].map(x=>String(typeof x==='number'?Math.round(x):x).padStart(5)).join(' '));});
