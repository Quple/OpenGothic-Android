# GOTHIC.DAT of every Polish Spine project: each volume (.mod.z, .vdf.z: a zlib stream of a VDF) is inflated while it
# downloads, only until its catalog shows no GOTHIC.DAT, or until the end of GOTHIC.DAT. Output: dat/<id>/<volume>.DAT and
# dat/<id>/meta.json (the volume, its timestamp, the bytes read). Data only: nothing of the mods is run.
import json, os, sys, struct, zlib, subprocess, threading, time
from concurrent.futures import ThreadPoolExecutor

# the data (lists, DATs, audits, the table) lie in build-ikarus/census of the repository, which git ignores
here = os.path.join(os.path.dirname(os.path.abspath(__file__)), '..', '..', '..', 'build-ikarus', 'census')
os.makedirs(here, exist_ok=True)
SERVER = 'https://clockwork-origins.de/Gothic/downloads/mods/'
rows = json.load(open(os.path.join(here, 'rows.json')))
lock = threading.Lock()

def quote(path):
    from urllib.parse import quote as q
    return q(path, safe='/')

class Stream:
    """The inflated bytes of a file of the server, read on demand."""
    def __init__(self, url, compressed):
        self.p = subprocess.Popen(['curl', '-s', '-f', '-L', '-m', '3600', '-A', 'OpenGothic', url], stdout=subprocess.PIPE)
        self.z = zlib.decompressobj() if compressed else None
        self.buf = bytearray()
        self.pos = 0          # the offset of buf[0] in the inflated file
        self.raw = 0          # the bytes downloaded
        self.eof = False

    def _more(self):
        chunk = self.p.stdout.read(1 << 18)
        if not chunk:
            if self.z is not None:
                self.buf += self.z.flush()
            self.eof = True
            return
        self.raw += len(chunk)
        self.buf += self.z.decompress(chunk) if self.z is not None else chunk

    def read_at(self, offset, size):
        if offset < self.pos:
            raise ValueError('backwards read')
        while self.pos + len(self.buf) < offset + size and not self.eof:
            self._more()
            # keep the memory small: drop what lies before the offset that is wanted
            drop = min(len(self.buf), offset - self.pos)
            if drop > (1 << 24):
                del self.buf[:drop]
                self.pos += drop
        start = offset - self.pos
        data = bytes(self.buf[start:start + size])
        if len(data) < size:
            raise EOFError('short file')
        return data

    def close(self):
        try:
            self.p.kill()
        except Exception:
            pass

def catalog(s):
    head = s.read_at(0, 296)
    if not head[256:272].startswith(b'PSVDSC_V'):
        raise ValueError('not a VDF')
    count, numfiles, stamp, size, cat, flags = struct.unpack_from('<6I', head, 272)
    cat = cat or 296
    ent = s.read_at(cat, count * 80)
    dats = []
    for i in range(count):
        e = ent[i * 80:(i + 1) * 80]
        name = e[:64].rstrip(b' \0').upper()
        off, sz, kind, attr = struct.unpack_from('<4I', e, 64)
        if name == b'GOTHIC.DAT' and not kind & 0x80000000:
            dats.append((off, sz))
    return stamp, flags, dats

def zipped_read(s, off, size):
    """A file of a Union volume (flags 0xA0): ZippedStream header, then blocks of zlib."""
    length, blocksize, blocks = struct.unpack('<3I', s.read_at(off, 12))
    p = off + 12
    hdr = []
    for b in range(blocks):
        src, comp, bs = struct.unpack('<3I', s.read_at(p, 12)); p += 12
        hdr.append((src, comp))
    out = bytearray()
    for src, comp in hdr:
        out += zlib.decompress(s.read_at(p, comp)); p += comp
    return bytes(out[:length])

def project(row):
    pid, name, game, modtype, dsize, nvol, ndat = row
    outdir = os.path.join(here, 'dat', pid)
    meta_path = os.path.join(outdir, 'meta.json')
    if os.path.exists(meta_path):
        return
    os.makedirs(outdir, exist_ok=True)
    files = [x['File'] for x in json.load(open(os.path.join(here, 'files', pid + '.json'), encoding='utf-8')).get('Files', [])]
    vols = [f for f in files if f.lower().endswith(('.mod.z', '.vdf.z', '.mod', '.vdf'))]
    meta = {'id': pid, 'name': name, 'game': game, 'modtype': modtype, 'volumes': [], 'raw': 0}
    for v in vols:
        info = {'file': v}
        s = Stream(SERVER + pid + '/' + quote(v), v.lower().endswith('.z'))
        try:
            stamp, flags, dats = catalog(s)
            info.update(stamp=stamp, flags=flags, dats=len(dats))
            for k, (off, sz) in enumerate(dats):
                data = zipped_read(s, off, sz) if flags & 0x20 and flags != 0x50 else s.read_at(off, sz)
                fn = os.path.basename(v).split('.')[0] + ('' if k == 0 else '_%d' % k) + '.DAT'
                open(os.path.join(outdir, fn), 'wb').write(data)
                info.setdefault('out', []).append(fn)
        except Exception as e:
            info['error'] = str(e)[:200]
        finally:
            info['raw'] = s.raw
            meta['raw'] += s.raw
            s.close()
        meta['volumes'].append(info)
    json.dump(meta, open(meta_path, 'w', encoding='utf-8'), ensure_ascii=False, indent=1)
    with lock:
        got = sum(len(x.get('out', [])) for x in meta['volumes'])
        print('%s %-40s dats %d raw %.0f MB' % (pid, name[:40], got, meta['raw'] / 1e6), flush=True)

if __name__ == '__main__':
    only = set(sys.argv[1:])
    todo = [r for r in rows if (r[5] or r[6]) and (not only or r[0] in only)]
    with ThreadPoolExecutor(6) as ex:
        list(ex.map(project, todo))
    print('done', flush=True)
