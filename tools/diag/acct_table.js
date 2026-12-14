// acct_table.js <file.acct>: start/peak/end per category, plus site and cache growth
const fs=require('fs');
const L=fs.readFileSync(process.argv[2],'utf8').trim().split('\n').map(l=>JSON.parse(l)).filter(x=>x.mem&&x.mem.wasm);
const cats={};
const put=(k,t,v)=>{if(v==null||isNaN(v))return;(cats[k]=cats[k]||[]).push([t,+v]);};
for(const r of L){const t=r.t/1000,m=r.mem,p=r.proc;
 put('proc renderer private',t,p.renderer_mb);put('proc renderer ws',t,p.renderer_ws_mb);put('proc gpu private',t,p.gpu_mb);put('proc gpu ws',t,p.gpu_ws_mb);put('proc browser private',t,p.browser_mb);
 put('wasm reserved',t,m.wasm.reserved_mb);put('wasm arena',t,m.wasm.arena_mb);put('wasm outside arena',t,m.wasm.outside_arena_mb);put('wasm physics',t,m.wasm.physics_mb);
 for(const h of m.wasm.heaps)put('heap '+h[0]+' used',t,h[1]);
 if(m.wasm.malloc)put('malloc '+JSON.stringify(Object.keys(m.wasm.malloc)),t,0);
 put('js used',t,m.js.used_mb);put('js total',t,m.js.total_mb);
 for(const[k,v]of Object.entries(m.live)){put('live '+k+' MB',t,v.mb);put('live '+k+' n',t,v.n);put('live '+k+' made',t,v.made);}
 const g=m.gpu;put('gpu textures MB',t,g.textures.mb);put('gpu textures d3d',t,g.textures.d3d_mb);put('gpu textures n',t,g.textures.n);
 put('gpu buffers MB',t,g.buffers.mb);put('gpu buffers d3d',t,g.buffers.d3d_mb);put('gpu buffers n',t,g.buffers.n);put('gpu mapped MB',t,g.mapped.mb);
 put('gpu collected_undestroyed n',t,g.collected_undestroyed.n);put('gpu collected_undestroyed MB',t,g.collected_undestroyed.mb);
 for(const[k,v]of Object.entries(g.upload))put('upload '+k,t,v);
 for(const[k,v]of Object.entries(g.made))put('made '+k,t,v);
 for(const s of g.sites){put('site '+s[0]+' MB',t,s[2]);put('site '+s[0]+' n',t,s[1]);put('site '+s[0]+' made',t,s[4]);put('site '+s[0]+' collected',t,s[6]);}
 for(const[k,v]of Object.entries(m.canvases||{})){put('canvas '+k+' MB',t,v.mb);put('canvas '+k+' n',t,v.n);}
 put('workers',t,m.workers);
 for(const[k,v]of Object.entries(m.caches)){put('cache '+k+' n',t,v.n);const b=['js','abuf','audio','pixels','img','gpu'].reduce((a,x)=>a+(v[x]||0),0);put('cache '+k+' MB',t,b);}
 if(m.texture){for(const[k,v]of Object.entries(m.texture))if(typeof v==='number')put('texture '+k,t,v);}
 for(const[k,v]of Object.entries(m.sum))put('sum '+k,t,v);
 for(const[k,v]of Object.entries(r.unaccounted))put('UNACCOUNTED '+k,t,v);
}
const f=x=>(Math.abs(x)>=100?x.toFixed(0):x.toFixed(1));
console.log('samples',L.length,'t',L[0].t/1000,'..',L[L.length-1].t/1000,'s');
for(const[k,a]of Object.entries(cats)){const s=a[0],e=a[a.length-1];let pk=a[0];for(const x of a)if(x[1]>pk[1])pk=x;
 if(process.argv[3]!=='all'&&s[1]===0&&pk[1]===0)continue;
 console.log(k.padEnd(52),f(s[1]).padStart(9),f(pk[1]).padStart(9),('@'+pk[0].toFixed(0)).padStart(6),f(e[1]).padStart(9));}
