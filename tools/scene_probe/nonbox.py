import sys, importlib.util, math
spec = importlib.util.spec_from_file_location('ov', sys.argv[1]); ov = importlib.util.module_from_spec(spec)
scene=sys.argv[2]; pts=[tuple(map(float,p.split(','))) for p in sys.argv[3:]]
sys.argv=[sys.argv[1],scene]; spec.loader.exec_module(ov)
import xml.etree.ElementTree as ET
found=[]
def walk(el,pos,rot,scale,path):
    for o in el.findall('o'):
        p=[float(v)/1000 for v in o.get('pos','0 0 0').split()]
        r=[float(v)/1000 for v in o.get('rot','0 0 0 1000').split()]
        n=(sum(c*c for c in r))**0.5 or 1; r=[c/n for c in r]
        s=float(o.get('scale','1000'))/1000
        lp=ov.qrot(rot,(p[0]*scale,p[1]*scale,p[2]*scale)); wp=(pos[0]+lp[0],pos[1]+lp[1],pos[2]+lp[2])
        wr=ov.qmul(rot,r); ws=scale*s; name=path+'/'+o.get('name','?')
        for c in o.findall("c[@n='Collider']"):
            for P in pts:
                if math.dist(P,wp)<2.0: found.append((P,name,dict(c.attrib),wp))
        walk(o,wp,wr,ws,name)
walk(ET.parse(scene).getroot(),(0,0,0),(0,0,0,1),1.0,'')
for P,name,a,wp in found:
    if a.get('shape') not in (None,'1000'): print(P,name[-60:],a,'at %.2f %.2f %.2f'%wp)
