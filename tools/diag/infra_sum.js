// infra_sum.js <infra.json> [--depth 2]: per process, the memory-infra allocators' sizes (MB), top-level and one level down
const fs=require('fs');const f=process.argv[2];const D=+(process.argv[process.argv.indexOf('--depth')+1]||2)||2;
let j=JSON.parse(fs.readFileSync(f,'utf8'));const ev=Array.isArray(j)?j:j.traceEvents;
const pname={};for(const e of ev)if(e.ph==='M'&&e.name==='process_name')pname[e.pid]=e.args.name;
const dumps=ev.filter(e=>e.ph==='v'&&e.args&&e.args.dumps);
for(const e of dumps){const a=e.args.dumps.allocators||{};const tot=e.args.dumps.process_totals||{};
 const pmf=tot.private_footprint_bytes?parseInt(tot.private_footprint_bytes,16)/1048576:null;
 console.log(`\n== pid ${e.pid} ${pname[e.pid]||''}  private_footprint ${pmf?pmf.toFixed(0):'?'} MB`);
 const rows=[];for(const[k,v]of Object.entries(a)){const d=k.split('/').length;if(d>D)continue;const s=v.attrs&&v.attrs.size?parseInt(v.attrs.size.value,16)/1048576:0;
  const eff=v.attrs&&v.attrs.effective_size?parseInt(v.attrs.effective_size.value,16)/1048576:null;if(s<1&&!(eff>=1))continue;rows.push([k,s,eff]);}
 rows.sort((x,y)=>x[0]<y[0]?-1:1);for(const[k,s,eff]of rows)console.log('  '+k.padEnd(60)+s.toFixed(1).padStart(9)+(eff!=null?('  eff '+eff.toFixed(1)):''));}
