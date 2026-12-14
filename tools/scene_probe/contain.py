import sys, importlib.util, math
spec = importlib.util.spec_from_file_location('ov', sys.argv[1]); ov = importlib.util.module_from_spec(spec)
scene=sys.argv[2]; pts=[tuple(map(float,p.split(','))) for p in sys.argv[3:]]
sys.argv=[sys.argv[1],scene]; spec.loader.exec_module(ov)
for P in pts:
    print('==',P)
    for B in ov.boxes:
        if B[5]: continue
        d=[P[k]-B[0][k] for k in range(3)]
        loc=[sum(d[k]*B[1][i][k] for k in range(3)) for i in range(3)]
        out=[max(0,abs(loc[i])-B[2][i]) for i in range(3)]
        dist=math.sqrt(sum(o*o for o in out))
        if dist<0.03: print('   %.3f %s c=(%.3f %.3f %.3f) half=%s'%(dist,(B[4] or B[3])[-60:],*B[0],tuple(round(h,3) for h in B[2])))
