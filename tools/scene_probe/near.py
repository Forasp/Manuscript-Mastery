import sys, importlib.util, math
spec = importlib.util.spec_from_file_location('ov', sys.argv[1]); ov = importlib.util.module_from_spec(spec)
scene=sys.argv[2]; want=sys.argv[3:]
sys.argv = [sys.argv[1], scene]
spec.loader.exec_module(ov)
for w in want:
    A=[b for b in ov.boxes if b[4]==w and b[5]][0]
    print('==',w,'c=(%.3f %.3f %.3f) half=%s'%(A[0][0],A[0][1],A[0][2],tuple(round(h,3) for h in A[2])), 'up-axis', [round(a[1],2) for a in A[1]])
    for B in ov.boxes:
        if B is A: continue
        if math.hypot(B[0][0]-A[0][0],B[0][2]-A[0][2])<0.35 and B[0][1]<A[0][1]+0.3:
            print('   %s %s c=(%.3f %.3f %.3f) half=%s d=%.1fmm'%('dyn' if B[5] else 'STATIC',(B[4] or B[3])[-50:],B[0][0],B[0][1],B[0][2],tuple(round(h,3) for h in B[2]),ov.depth(A,B)*1000))
