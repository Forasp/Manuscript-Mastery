import sys, importlib.util, collections, math
spec = importlib.util.spec_from_file_location('ov', sys.argv[1]); ov = importlib.util.module_from_spec(spec)
sys.argv = [sys.argv[1], sys.argv[2]]
spec.loader.exec_module(ov)
dyn = [b for b in ov.boxes if b[5]]
st = [b for b in ov.boxes if not b[5]]
grid = collections.defaultdict(list)
for b in st:
    r = math.sqrt(sum(h*h for h in b[2]))
    for gx in range(math.floor(b[0][0]-r), math.floor(b[0][0]+r)+1):
        for gz in range(math.floor(b[0][2]-r), math.floor(b[0][2]+r)+1):
            grid[(gx, gz)].append(b)
def top(B): return B[0][1] + sum(B[2][i]*abs(B[1][i][1]) for i in range(3))
def bot(B): return B[0][1] - sum(B[2][i]*abs(B[1][i][1]) for i in range(3))
for A in dyn:
    seen=set()
    for B in grid.get((math.floor(A[0][0]), math.floor(A[0][2])), ()):
        if id(B) in seen: continue
        seen.add(id(B))
        if sum((A[0][k]-B[0][k])**2 for k in range(3)) > (sum(A[2]) + sum(B[2]))**2: continue
        d = ov.depth(A, B)
        if d > 0.015:
            c=A[0]; s=B[0]
            print('%4.0f %-40s c(%.2f %.2f %.2f) h(%.2f %.2f %.2f) | %-45s c(%.2f %.2f %.2f) h(%.2f %.2f %.2f) y %.2f..%.2f' % (d*1000, A[4], c[0],c[1],c[2], *A[2], B[3][-45:], s[0],s[1],s[2], *B[2], bot(B), top(B)))
