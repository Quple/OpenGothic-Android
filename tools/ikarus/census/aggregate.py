# The census of the Ikarus/LeGo needs of the Polish mods: for every GOTHIC.DAT under dat/<id>/ (the newest volume of the
# project wins) the static audit of tools/ikarus/analyze.py, the members of oCNpc and oCItem that the code touches and that the
# layer does not bind ("illegal access of unbound member"), then one table: what is missing -> in how many mods.
import csv, json, os, re, struct, subprocess, sys, glob
from collections import defaultdict

# the data (lists, DATs, audits, the table) lie in build-ikarus/census of the repository, which git ignores
here = os.path.join(os.path.dirname(os.path.abspath(__file__)), '..', '..', '..', 'build-ikarus', 'census')
os.makedirs(here, exist_ok=True)
repo = os.path.abspath(os.path.join(os.path.dirname(os.path.abspath(__file__)), '..', '..', '..'))
sys.path.insert(0, os.path.join(repo, 'tools', 'ikarus'))
from disasm import Dat

IKARUS = ('IKARUS_VERSION', 'MEM_INITALL', 'MEM_READINT', 'MEM_WRITEINT', '_@', '_^')

def bound_members():
    out = set()
    for f in glob.glob(os.path.join(repo, 'common', 'game', 'compatibility', '*.cpp')):
        for m in re.finditer(r'(?:reg|register_member)\("((?:OCNPC|OCITEM|ZCVOB)\.[A-Z_0-9]+)"', open(f, encoding='utf-8', errors='replace').read()):
            out.add(m.group(1))
    return out

def scan(dat):
    d = Dat(dat)
    names = {s['name'].upper() for s in d.symbols}
    ikarus = all(n in names for n in IKARUS)
    lego = 'LEGO_VERSION' in names
    # GOTHIC_BASE_VERSION of Ikarus: a constant of the scripts, 1 for a mod of Gothic 1
    base = next((s['value'][0] for s in d.symbols if s['name'].upper() == 'GOTHIC_BASE_VERSION' and s['type'] == 2 and s['value']), 2)
    from audit import dead_ranges
    dead = dead_ranges(d)
    used = defaultdict(lambda: defaultdict(int))   # member -> function -> uses
    import bisect
    starts = d.functions()
    keys = [a for a, _ in starts]
    code = d.code; pc = 0; n = len(code)
    while pc < n:
        op = code[pc]
        size = 6 if op == 245 else 5 if op in (61, 62, 64, 65, 67, 75, 76, 80) else 1
        if op in (65, 245) and pc + 5 <= n:
            i = struct.unpack_from('<I', code, pc + 1)[0]
            if 0 <= i < len(d.symbols):
                nm = d.symbols[i]['name'].upper()
                if (nm.startswith('OCNPC.') or nm.startswith('OCITEM.')) and not any(a <= pc < b for a, b in dead):
                    k = bisect.bisect_right(keys, pc) - 1
                    fn = d.symbols[starts[k][1]]['name'].upper() if k >= 0 else '?'
                    used[nm][fn] += 1
        pc += size
    return ikarus, lego, used, base

def pick_dat(pdir):
    meta = json.load(open(os.path.join(pdir, 'meta.json'), encoding='utf-8'))
    best = None
    for v in meta['volumes']:
        for fn in v.get('out', []):
            if best is None or v.get('stamp', 0) >= best[0]:
                best = (v.get('stamp', 0), os.path.join(pdir, fn))
    return meta, (best[1] if best else None)

def main():
    bound = bound_members()
    mods = []
    for pdir in sorted(glob.glob(os.path.join(here, 'dat', '*'))):
        if not os.path.exists(os.path.join(pdir, 'meta.json')):
            continue
        meta, dat = pick_dat(pdir)
        if dat is None:
            continue
        try:
            ikarus, lego, used, base = scan(dat)
        except Exception as e:
            print('bad DAT', dat, e)
            continue
        mod = {'id': meta['id'], 'name': meta['name'], 'game': meta.get('game'), 'source': meta.get('source', 'spine'),
               'ikarus': ikarus, 'lego': lego, 'base': base, 'dat': dat}
        if ikarus:
            out = os.path.join(here, 'audit', meta['id'])
            if not os.path.exists(os.path.join(out, 'addresses.csv')):
                subprocess.run([sys.executable, os.path.join(repo, 'tools', 'ikarus', 'analyze.py'), '--dat', dat,
                                '--repo', repo, '--out', out], capture_output=True)
            mod['addresses'] = {}
            if os.path.exists(os.path.join(out, 'addresses.csv')):
                for r in csv.DictReader(open(os.path.join(out, 'addresses.csv'), encoding='utf-8')):
                    mod['addresses'][r['address']] = (r['status'], int(r['static_call_sites'] or 0), r['callers'])
            mod['externals'] = {}
            if os.path.exists(os.path.join(out, 'missing-functions.csv')):
                for r in csv.DictReader(open(os.path.join(out, 'missing-functions.csv'), encoding='utf-8')):
                    mod['externals'][r['function']] = int(r['static_call_sites'] or 0)
            # a member used only in functions that OpenGothic overrides (natively) is never read through the VM
            overridden = set()
            if os.path.exists(os.path.join(out, 'functions.csv')):
                for r in csv.DictReader(open(os.path.join(out, 'functions.csv'), encoding='utf-8')):
                    if r['status'].startswith('overridden') or r['status'] == 'external_bound':
                        overridden.add(r['function'].upper())
            mod['members'] = {}
            for m, fns in used.items():
                live = {f: c for f, c in fns.items() if f not in overridden}
                if m not in bound and live:
                    mod['members'][m] = (sum(live.values()), sorted(live))
        mods.append(mod)
        print('%-8s %-40s ikarus %d lego %d' % (mod['id'], mod['name'][:40], ikarus, lego), flush=True)
    json.dump(mods, open(os.path.join(here, 'census.json'), 'w', encoding='utf-8'), ensure_ascii=False)
    report(mods)

# the libraries that many mods carry: a gap of a library is fixed once for all of them
FAMILIES = [('Free Aim (GFA)', r'^(GFA_|FREEAIM|_GFA)'), ('Spine API', r'^SPINE'), ('G12', r'^G12_'),
            ('LeGo', r'^(LEGO|_LEGO|HOOK|_HOOK|FF_|_FF|FRAMEFUNC|BUFF|_BUFF|BAR_|_BAR|PRINT|_PRINT|VIEW_|_VIEW|ANIM8|_ANIM8|HT_|_HT|PM_|_PM|'
                     r'_BR_|_BW_|SAVE|_SAVE|TAL_|TALENT|TRIALOG|_TRIA|RANDOM|R_|CURSOR|_CURSOR|BLOODSPLAT|BUTTON|_BUTTON|LIST_|_LIST|'
                     r'INTERFACE|SPRITEMAP|CONSOLE|CC_|ZCRENDERER_|ZRND_D3D|_DRAWALL|DRAW3D|_AI_|AI_FUNCTION|GAMESTATE|EVENT|_EVENT|'
                     r'NPC_GETSLOTITEM|ITEMHELPER|DMG_|_DMG|NAMES)'),
            ('Ikarus', r'^(MEM_|MEMINT_|CALL_|CALLINT_|ASM_|ASMINT_|STR_|_@|_\^|IKARUS|STRINT_|REPEAT|WHILE|LOCALS)')]

def family(callers):
    fs = set()
    for c in callers:
        f = 'mod'
        for name, rx in FAMILIES:
            if re.match(rx, c):
                f = name; break
        fs.add(f)
    if not fs:
        return 'no caller'
    if fs != {'mod'}:
        fs.discard('mod')
    return sorted(fs)[0]

def enginedb_names(addrs):
    """The names of the addresses from the engine database (enginedb.py lookup), in one call."""
    names = {}
    if not addrs:
        return names
    r = subprocess.run([sys.executable, os.path.join(repo, 'tools', 'ikarus', 'enginedb.py'), 'lookup'] + sorted(addrs),
                       capture_output=True, text=True, encoding='utf-8', errors='replace')
    for line in r.stdout.splitlines():
        m = re.match(r'\s*(0x[0-9a-fA-F]+)\s+(.*)', line)
        if m:
            names[hex(int(m.group(1), 16))] = m.group(2).strip()[:110]
    return names

def report(mods):
    allik = [m for m in mods if m['ikarus']]
    # the layer knows only the addresses of Gothic 2: the mods of Gothic 1 are listed apart, their gaps are not comparable
    ik = [m for m in allik if m.get('base', 2) != 1]
    g1 = [m for m in allik if m.get('base', 2) == 1]
    lines = ['# Census of Ikarus/LeGo in the Polish mods', '',
             'Mods with a DAT: %d, with Ikarus: %d (with LeGo: %d), of them for Gothic 1: %d (apart, see the end).'
             % (len(mods), len(allik), sum(1 for m in allik if m['lego']), len(g1)),
             'Code under a condition of constants (GOTHIC_BASE_VERSION, the switches of the libraries) that is false is not counted.', '']
    gaps = defaultdict(lambda: {'mods': [], 'sites': 0, 'status': set(), 'callers': set()})
    for m in ik:
        for a, (st, sites, callers) in m['addresses'].items():
            # a hook that the layer declares (hook_declared_review_semantics) works in CoM: not a gap
            if st.startswith('missing'):
                g = gaps[('address', hex(int(a, 16)))]
                g['mods'].append(m['name']); g['sites'] += sites; g['status'].add(st)
                g['callers'].update(c for c in callers.split(';') if c)
        for f, sites in m['externals'].items():
            g = gaps[('external', f)]
            g['mods'].append(m['name']); g['sites'] += sites; g['status'].add('missing_external')
        for f, (sites, fns) in m['members'].items():
            g = gaps[('member', f)]
            g['mods'].append(m['name']); g['sites'] += sites; g['status'].add('unbound_member')
            g['callers'].update(fns)
    names = enginedb_names([k[1] for k in gaps if k[0] == 'address'])
    rows = sorted(gaps.items(), key=lambda kv: (-len(kv[1]['mods']), -kv[1]['sites']))
    with open(os.path.join(here, 'census.csv'), 'w', newline='', encoding='utf-8') as f:
        w = csv.writer(f)
        w.writerow(['kind', 'what', 'name', 'family', 'mods', 'sites', 'status', 'callers', 'mod_names'])
        for (kind, what), g in rows:
            w.writerow([kind, what, names.get(what, ''), family(g['callers']), len(g['mods']), g['sites'], ';'.join(sorted(g['status'])),
                        ';'.join(sorted(g['callers']))[:300], ';'.join(sorted(g['mods']))])
    cover = []
    total = sum(1 for _ in rows)
    lines += ['Gaps (addresses, externals, members): %d.' % total, '', '| family | gaps | in 10+ mods | in 2-9 | in 1 |',
              '|---|---|---|---|---|']
    fam = defaultdict(list)
    for key, g in rows:
        fam[family(g['callers'])].append(len(g['mods']))
    for f, ns in sorted(fam.items(), key=lambda kv: -len(kv[1])):
        lines.append('| %s | %d | %d | %d | %d |' % (f, len(ns), sum(1 for n in ns if n >= 10), sum(1 for n in ns if 2 <= n < 10),
                                                    sum(1 for n in ns if n == 1)))
    lines += ['', '| # | kind | what | name | family | mods | sites | callers |', '|---|---|---|---|---|---|---|---|']
    for i, ((kind, what), g) in enumerate(rows[:150], 1):
        lines.append('| %d | %s | %s | %s | %s | %d | %d | %s |' % (i, kind, what, names.get(what, ''), family(g['callers']),
                                                              len(g['mods']), g['sites'], ', '.join(sorted(g['callers']))[:90]))
    lines += ['', '## Mods', '', '| id | name | LeGo | missing addresses | externals | members |', '|---|---|---|---|---|---|']
    for m in sorted(ik, key=lambda m: m['name'].lower()):
        miss = sum(1 for st, _, _ in m['addresses'].values() if st.startswith('missing'))
        lines.append('| %s | %s | %s | %d | %d | %d |' % (m['id'], m['name'], 'yes' if m['lego'] else '', miss,
                                                          len(m['externals']), len(m['members'])))
    lines += ['', '## Mods of Gothic 1', '', 'The layer of OpenGothic has the addresses of Gothic 2 only (MEMINT_oGame_Pointer_Address '
              'and the others): Ikarus of a Gothic 1 mod needs the map of Gothic 1 first.', '',
              '| id | name | LeGo | missing addresses | externals | members |', '|---|---|---|---|---|---|']
    for m in sorted(g1, key=lambda m: m['name'].lower()):
        miss = sum(1 for st, _, _ in m['addresses'].values() if st.startswith('missing'))
        lines.append('| %s | %s | %s | %d | %d | %d |' % (m['id'], m['name'], 'yes' if m['lego'] else '', miss,
                                                          len(m['externals']), len(m['members'])))
    open(os.path.join(here, 'CENSUS.md'), 'w', encoding='utf-8').write('\n'.join(lines) + '\n')
    print('written', os.path.join(here, 'CENSUS.md'))

if __name__ == '__main__':
    main()
