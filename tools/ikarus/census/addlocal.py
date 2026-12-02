# A mod from a local volume (.mod/.vdf) into the census: addlocal.py <id> <name> <game 0|1> <source> <volume>...
# The GOTHIC.DAT of every volume goes to dat/<id>/, meta.json as spinedat.py writes it.
import json, os, struct, sys, zlib
# the data (lists, DATs, audits, the table) lie in build-ikarus/census of the repository, which git ignores
here = os.path.join(os.path.dirname(os.path.abspath(__file__)), '..', '..', '..', 'build-ikarus', 'census')
os.makedirs(here, exist_ok=True)

def dats(path):
    with open(path, 'rb') as f:
        head = f.read(296)
        if not head[256:272].startswith(b'PSVDSC_V'):
            return 0, 0, []
        count, _, stamp, _, cat, flags = struct.unpack_from('<6I', head, 272)
        f.seek(cat or 296)
        ent = f.read(count * 80)
        out = []
        for i in range(count):
            e = ent[i * 80:(i + 1) * 80]
            off, sz, kind, _ = struct.unpack_from('<4I', e, 64)
            if e[:64].rstrip(b' \0').upper() == b'GOTHIC.DAT' and not kind & 0x80000000:
                f.seek(off)
                if flags & 0x20:
                    length, _, blocks = struct.unpack('<3I', f.read(12))
                    hdr = [struct.unpack('<3I', f.read(12)) for _ in range(blocks)]
                    data = b''.join(zlib.decompress(f.read(c)) for _, c, _ in hdr)[:length]
                else:
                    data = f.read(sz)
                out.append(data)
        return stamp, flags, out

pid, name, game, source = sys.argv[1:5]
outdir = os.path.join(here, 'dat', pid)
os.makedirs(outdir, exist_ok=True)
meta = {'id': pid, 'name': name, 'game': int(game), 'source': source, 'volumes': [], 'raw': 0}
for v in sys.argv[5:]:
    stamp, flags, found = dats(v)
    info = {'file': os.path.basename(v), 'stamp': stamp, 'flags': flags, 'dats': len(found)}
    for k, data in enumerate(found):
        fn = os.path.basename(v).split('.')[0] + ('' if k == 0 else '_%d' % k) + '.DAT'
        open(os.path.join(outdir, fn), 'wb').write(data)
        info.setdefault('out', []).append(fn)
    meta['volumes'].append(info)
json.dump(meta, open(os.path.join(outdir, 'meta.json'), 'w', encoding='utf-8'), ensure_ascii=False, indent=1)
print(pid, name, [v.get('out') for v in meta['volumes']])
