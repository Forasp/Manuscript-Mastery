# point-in-convex-hull for scene colliders with shape 3000 (hull from project/assets/<mesh>.colliders.json by COL name)
import sys, importlib.util, math, json, glob, os
spec = importlib.util.spec_from_file_location('ov', sys.argv[1]); ov = importlib.util.module_from_spec(spec)
scene=sys.argv[2]; pts=[tuple(map(float,p.split(','))) for p in sys.argv[3:]]
sys.argv=[sys.argv[1],scene]; spec.loader.exec_module(ov)
hulls={}
for f in glob.glob('project/assets/*.colliders.json'):
    try: d=json.load(open(f))
    except Exception: continue
    for c in d.get('list',[]):
        if c.get('hull'):
            vs,fs=c['hull'].split('|'); v=list(map(int,vs.split())); V=[(v[i]/1e6,v[i+1]/1e6,v[i+2]/1e6) for i in range(0,len(v),3)]
            hulls[c['name']]=V
import xml.etree.ElementTree as ET
def planes(V):
    # brute-force convex hull planes from vertices (small hulls)
    P=[]
    n=len(V)
    for i in range(n):
        for j in range(i+1,n):
            for k in range(j+1,n):
                a,b,c=V[i],V[j],V[k]
                u=[b[t]-a[t] for t in range(3)]; w=[c[t]-a[t] for t in range(3)]
                N=ov.cross(u,w); L=math.sqrt(ov.dot(N,N))
                if L<1e-9: continue
                N=[x/L for x in N]; d=ov.dot(N,a)
                s=[ov.dot(N,p)-d for p in V]
                if all(x<=1e-6 for x in s): P.append((N,d))
                elif all(x>=-1e-6 for x in s): P.append(([-x for x in N],-d))
    return P
def walk(el,pos,rot,scale,path):
    for o in el.findall('o'):
        p=[float(v)/1000 for v in o.get('pos','0 0 0').split()]
        r=[float(v)/1000 for v in o.get('rot','0 0 0 1000').split()]
        nn=(sum(c*c for c in r))**0.5 or 1; r=[c/nn for c in r]
        s=float(o.get('scale','1000'))/1000
        lp=ov.qrot(rot,(p[0]*scale,p[1]*scale,p[2]*scale)); wp=(pos[0]+lp[0],pos[1]+lp[1],pos[2]+lp[2])
        wr=ov.qmul(rot,r); ws=scale*s; name=o.get('name','?')
        for c in o.findall("c[@n='Collider']"):
            if c.get('shape')=='3000' and name in hulls:
                for P in pts:
                    if math.dist(P,wp)>2: continue
                    inv=(-wr[0],-wr[1],-wr[2],wr[3]); d=[(P[t]-wp[t])/ws for t in range(3)]; loc=ov.qrot(inv,d)
                    pl=planes(hulls[name]); depth=min(d_-ov.dot(N,loc) for N,d_ in pl)
                    if depth>-0.03: print(P, path+'/'+name, 'inside by %.1f mm'%(depth*1000*ws) if depth>0 else 'outside by %.1f mm'%(-depth*1000*ws))
        walk(o,wp,wr,ws,path+'/'+name)
walk(ET.parse(scene).getroot(),(0,0,0),(0,0,0,1),1.0,'')
