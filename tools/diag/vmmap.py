# vmmap.py <pid> [<pid> ...]: a process's committed memory by kind, from VirtualQueryEx (fp-memory, 2026-12-11).
# What memory-infra cannot name in Edge's GPU process (D3D12 heaps, the driver's own) and renderer, sorted by what
# it is: PRIVATE (by the size of each allocation: a D3D12 heap, a 64 KB placed buffer, a big texture shadow ...),
# MAPPED (sections: shared memory, a driver's mapped GPU memory) and IMAGE (code). JSON on stdout, one object per pid.
# Reads only the address space's layout (PROCESS_QUERY_INFORMATION), never its contents. Windows only.
# THE CALLER PASSES ONLY ITS OWN TEST EDGE'S PIDS (remainder_probe.js: the Edge it spawned and that Edge's children).
import ctypes, ctypes.wintypes as W, json, sys

PROCESS_QUERY_INFORMATION = 0x0400   # the only right asked for: read-only, the layout (no PROCESS_VM_READ: no contents read)
MEM_COMMIT, MEM_PRIVATE, MEM_MAPPED, MEM_IMAGE = 0x1000, 0x20000, 0x40000, 0x1000000
PAGE_GUARD, PAGE_NOACCESS = 0x100, 0x01


class MBI(ctypes.Structure):
    _fields_ = [('BaseAddress', ctypes.c_void_p), ('AllocationBase', ctypes.c_void_p), ('AllocationProtect', W.DWORD),
                ('PartitionId', W.WORD), ('RegionSize', ctypes.c_size_t), ('State', W.DWORD), ('Protect', W.DWORD), ('Type', W.DWORD)]


k32 = ctypes.WinDLL('kernel32', use_last_error=True)
k32.OpenProcess.restype = W.HANDLE
k32.VirtualQueryEx.argtypes = [W.HANDLE, ctypes.c_void_p, ctypes.POINTER(MBI), ctypes.c_size_t]
k32.VirtualQueryEx.restype = ctypes.c_size_t
k32.CloseHandle.argtypes = [W.HANDLE]

# an allocation's committed size, bucketed (MB): what kind of thing tends to be that big
BUCKETS = [(0.0625, '<64K'), (0.0626, '64K'), (1, '64K-1M'), (4, '1M-4M'), (4.0001, '4M'), (16, '4M-16M'), (64, '16M-64M'), (1e9, '>=64M')]


def bucket(mb):
    for lim, name in BUCKETS:
        if mb < lim or (name in ('64K', '4M') and abs(mb - lim) < 1e-3):
            return name
    return '>=64M'


def scan(pid):
    h = k32.OpenProcess(PROCESS_QUERY_INFORMATION, False, pid)
    if not h:
        return {'pid': pid, 'err': 'OpenProcess %d' % ctypes.get_last_error()}
    allocs = {}                       # AllocationBase -> [type, committed bytes, protect of the first committed region]
    addr, mbi = 0, MBI()
    try:
        while k32.VirtualQueryEx(h, ctypes.c_void_p(addr), ctypes.byref(mbi), ctypes.sizeof(mbi)):
            size = mbi.RegionSize
            if mbi.State == MEM_COMMIT:
                a = allocs.setdefault(mbi.AllocationBase or 0, [mbi.Type, 0, mbi.Protect])
                a[1] += size
            addr = (mbi.BaseAddress or 0) + size
            if addr >= 1 << 47:
                break
    finally:
        k32.CloseHandle(h)
    mb = lambda b: round(b / 1048576, 1)
    out = {'pid': pid, 'private_mb': 0, 'mapped_mb': 0, 'image_mb': 0, 'private_by_size': {}, 'mapped_by_size': {},
           'private_by_protect': {}, 'top_private': [], 'top_mapped': []}
    priv, mapd = [], []
    for base, (typ, b, prot) in allocs.items():
        key = {MEM_PRIVATE: 'private', MEM_MAPPED: 'mapped', MEM_IMAGE: 'image'}.get(typ, 'other')
        out[key + '_mb'] = out.get(key + '_mb', 0) + b
        if typ in (MEM_PRIVATE, MEM_MAPPED):
            d = out['private_by_size' if typ == MEM_PRIVATE else 'mapped_by_size']
            bk = bucket(b / 1048576)
            n, t = d.get(bk, (0, 0))
            d[bk] = (n + 1, t + b)
            (priv if typ == MEM_PRIVATE else mapd).append((b, base, prot))
        if typ == MEM_PRIVATE:
            p = 'rw' if prot & 0x04 else 'rwx' if prot & 0x40 else 'ro' if prot & 0x02 else 'x' if prot & 0x20 else hex(prot)
            n, t = out['private_by_protect'].get(p, (0, 0))
            out['private_by_protect'][p] = (n + 1, t + b)
    for k in ('private_mb', 'mapped_mb', 'image_mb', 'other_mb'):
        if k in out:
            out[k] = mb(out[k])
    for k in ('private_by_size', 'mapped_by_size', 'private_by_protect'):
        out[k] = {b: {'n': n, 'mb': mb(t)} for b, (n, t) in sorted(out[k].items(), key=lambda x: -x[1][1])}
    out['top_private'] = [[mb(b), hex(base)] for b, base, _ in sorted(priv, reverse=True)[:12]]
    out['top_mapped'] = [[mb(b), hex(base)] for b, base, _ in sorted(mapd, reverse=True)[:12]]
    return out


if __name__ == '__main__':
    print(json.dumps([scan(int(p)) for p in sys.argv[1:]]))
