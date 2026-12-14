#!/usr/bin/env python3
"""Bliss — generate the SERIALIZATION TABLES of component states (engine/scene/serialize.h).

Runs as part of the build (engine/CMakeLists.txt, bliss_serial_tables): whenever a state struct
or a registration changes, the tables are regenerated, so they cannot go stale.

Reads, from a SPEC (a JSON file; paths relative to it):
  {"out": "name.cpp",                      the generated file's name (in the build directory)
   "register": ["fe_*.cpp"],              sources with the registrations
                                          (`x.name = "Ship"; ... x.state_size = sizeof(ShipState);`)
   "structs": ["fe_types.h"],             where the structs are
   "include": ["fe_types.h"],             what the generated file includes (absolute paths emitted)
   "namespace": "fe", "func": "fe_describe_serial", "static": false,
   "config": "fe_serial_versions.json"}   per type: {"Ship": {"version": 2, "migrate": "ship_migrate"}}

and writes C++ defining `void <func>(bliss::ComponentSystem&)` describing every registered type:
every member in order (the description covers every byte, and a static_assert fails the build if
it does not), the members marked SERIALIZED / SERIALIZED_REF / SERIALIZED_STR flagged, with their
SERIALIZED_WAS names. The compiler, not this script, works out every offset and size.

  python engine/tools/gen_serial_tables.py --spec game/serial.json --outdir build/serial [--deps]
"""
import argparse, glob, json, os, re, sys

MARK = re.compile(r'^\s*((?:(?:SERIALIZED_WAS\s*\([^)]*\)|SERIALIZED_REF|SERIALIZED_STR|SERIALIZED)\s*)+)')

def strip_comments(s):
    s = re.sub(r'/\*.*?\*/', '', s, flags=re.S)
    return re.sub(r'//[^\n]*', '', s)

def split_top(s, sep):
    out, depth, cur = [], 0, ''
    for ch in s:
        if ch in '{([': depth += 1
        elif ch in '})]': depth -= 1
        if ch == sep and depth == 0: out.append(cur); cur = ''
        else: cur += ch
    if cur.strip(): out.append(cur)
    return out

def parse_members(body, where):
    """[(type, name, dims, pointer, flags, was)] in declaration order."""
    members = []
    for decl in split_top(strip_comments(body), ';'):
        d = ' '.join(decl.split())
        flags, was = 0, []
        m = MARK.match(d)
        if m:
            marks = m.group(1)
            d = d[m.end():].strip()
            flags |= 1
            if 'SERIALIZED_REF' in marks: flags |= 2
            if 'SERIALIZED_STR' in marks: flags |= 4
            for w in re.findall(r'SERIALIZED_WAS\s*\(([^)]*)\)', marks):
                was += [x.strip() for x in w.split(',') if x.strip()]
        if not d or re.match(r'^(static|constexpr|using|enum|struct|friend|template|typedef)\b', d) or '(' in d.split('=')[0]:
            if flags: raise SystemExit(f'{where}: a SERIALIZED marker on something that is not a data member: {decl.strip()!r}')
            continue
        parts = split_top(d, ',')
        first = parts[0].split('=')[0].strip()
        mm = re.match(r'^(.*?)([\s\*]+)(\w+)\s*((?:\[[^\]]*\])*)$', first)
        if not mm: raise SystemExit(f'{where}: cannot parse member: {d!r}')
        base = mm.group(1).strip() + mm.group(2).replace(' ', '').replace('*', '')
        star = '*' in mm.group(2)
        decls = [(mm.group(3), mm.group(4), star)]
        for p in parts[1:]:
            p = p.split('=')[0].strip()
            pm = re.match(r'^(\**)\s*(\w+)\s*((?:\[[^\]]*\])*)$', p)
            if not pm: raise SystemExit(f'{where}: cannot parse declarator {p!r} in {d!r}')
            decls.append((pm.group(2), pm.group(3), star or bool(pm.group(1))))
        for (nm, dims, ptr) in decls:
            if flags and ptr: raise SystemExit(f'{where}: {nm} is a pointer and cannot be SERIALIZED (it means nothing in another session)')
            if flags & 6 and base.split('::')[-1] not in ('i32', 'int32_t', 'int'):
                raise SystemExit(f'{where}: {nm}: SERIALIZED_REF / SERIALIZED_STR mark an i32 (an object id or a string-table index), not a {base}')
            members.append((base, nm, dims, ptr, flags, was))
    return members

def namespace_at(text, pos):
    stack = []
    for m in re.finditer(r'namespace\s+(\w+)\s*\{|\{|\}', strip_comments(text[:pos])):
        if m.group(1): stack.append(m.group(1))
        elif m.group(0) == '{': stack.append(None)
        elif stack: stack.pop()
    return '::'.join(n for n in stack if n)

def find_structs(text):
    out = {}
    for m in re.finditer(r'(?m)^\s*struct (\w+)\s*\{(.*?)\n\s*\};', text, re.S):
        out[m.group(1)] = (m.group(2), namespace_at(text, m.start()))
    return out

def registrations(paths):
    pairs = []
    for p in paths:
        s = strip_comments(open(p, encoding='utf-8').read())
        for m in re.finditer(r'(\w+)\.name\s*=\s*"(\w+)"\s*;', s):
            var, name = m.group(1), m.group(2)
            mm = re.compile(re.escape(var) + r'\.state_size\s*=\s*sizeof\((\w+)\)').search(s, m.end())
            if mm and mm.start() - m.end() < 1500: pairs.append((name, mm.group(1)))
    seen, out = set(), []
    for n, st in pairs:
        if n not in seen: seen.add(n); out.append((n, st))
    return out

def load_spec(path):
    spec = json.load(open(path, encoding='utf-8'))
    root = os.path.dirname(os.path.abspath(path))
    rel = lambda p: os.path.normpath(os.path.join(root, p))
    spec['register_files'] = sorted({os.path.normpath(f) for g in spec['register'] for f in glob.glob(rel(g))})
    spec['struct_files'] = [rel(f) for f in spec['structs']]
    spec['include_files'] = [rel(f) for f in spec.get('include', [])]
    spec['config_file'] = rel(spec['config']) if spec.get('config') else ''
    return spec

def main():
    ap = argparse.ArgumentParser()
    ap.add_argument('--spec', required=True)
    ap.add_argument('--outdir', required=True)
    ap.add_argument('--deps', action='store_true', help='print the files the tables are made from (for the build) and stop')
    a = ap.parse_args()
    spec = load_spec(a.spec)
    if a.deps:
        print(';'.join(spec['register_files'] + spec['struct_files'] + ([spec['config_file']] if spec['config_file'] else [])).replace('\\', '/'))
        return
    regs = registrations(spec['register_files'])
    structs = {}
    for f in spec['struct_files']: structs.update(find_structs(open(f, encoding='utf-8').read()))
    cfg = json.load(open(spec['config_file'], encoding='utf-8')) if spec['config_file'] else {}
    ns_out = spec.get('namespace', '')
    func = spec['func']

    L = ['// GENERATED at build time by engine/tools/gen_serial_tables.py from ' + os.path.basename(a.spec) + ' — do not edit.',
         '// What these tables are for: engine/scene/serialize.h. A member marked SERIALIZED is kept across',
         '// sessions; every other member is described too, so a struct that changes without this file',
         '// being regenerated fails the static_assert below.']
    for inc in spec['include_files']: L.append('#include "' + inc.replace('\\', '/') + '"')
    L += ['#include <cstddef>']
    if ns_out: L += [f'namespace {ns_out} {{']
    L += ['namespace {', '']
    kept_total = 0
    for name, st in regs:
        if st not in structs: raise SystemExit(f'{name}: struct {st} not found in {spec["structs"]}')
        body, ns = structs[st]
        qst = f'::{ns}::{st}' if ns and ns != ns_out else st
        mem = parse_members(body, f'{st}')
        rows = []
        for (_, nm, _, _, flags, was) in mem:
            w = '"' + ','.join(was) + '"' if was else 'nullptr'
            rows.append(f'BLISS_SERIAL_ROW({qst}, {nm}, {flags}, {w})')
            if flags: kept_total += 1
        L.append(f'constexpr ::bliss::SerialField F_{name}[] = {{')
        L += [f'    {r},' for r in rows]
        L.append('};')
        L.append(f'static_assert(BLISS_SERIAL_COVERS({qst}, F_{name}), "{st} has a member its serialization table lacks: the build regenerates it (engine/tools/gen_serial_tables.py)");')
        c = cfg.get(name, {})
        L.append(f'const ::bliss::SerialDescription D_{name} = {{ F_{name}, ::bliss::u32(sizeof(F_{name}) / sizeof(::bliss::SerialField)), '
                 f'{int(c.get("version", 1))}, {c.get("migrate", "nullptr")} }};')
    L += ['', '} // namespace', '']
    L.append(f'{"static " if spec.get("static") else ""}void {func}(::bliss::ComponentSystem& cs) {{')
    for name, _ in regs: L.append(f'    cs.describe_serial("{name}", &D_{name});')
    L.append('}')
    if ns_out: L.append(f'}} // namespace {ns_out}')
    os.makedirs(a.outdir, exist_ok=True)
    out = os.path.join(a.outdir, spec['out'])
    text = '\n'.join(L) + '\n'
    if not os.path.exists(out) or open(out, encoding='utf-8').read() != text:   # unchanged: leave it, nothing recompiles
        open(out, 'w', encoding='utf-8', newline='\n').write(text)
    print(f'{os.path.basename(out)}: {len(regs)} types, {kept_total} serialized members')

if __name__ == '__main__':
    main()
