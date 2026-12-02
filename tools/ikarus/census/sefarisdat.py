# GOTHIC.DAT of the Sefaris mods that Spine has not (sefaris-only.json): the archive on MEGA or Google Drive is read with
# ranges: the central directory of the ZIP from its end, then every .mod/.vdf entry inflated while it downloads, only until
# its VDF catalog shows no GOTHIC.DAT or until the end of GOTHIC.DAT. Other archives (RAR, 7z, an installer) are listed in
# meta.json as skipped. Output as spinedat.py: dat/sef-<id>/. Data only: nothing of the mods is run.
import base64, json, os, re, struct, subprocess, sys, zlib
from concurrent.futures import ThreadPoolExecutor
from cryptography.hazmat.primitives.ciphers import Cipher, algorithms, modes

# the data (lists, DATs, audits, the table) lie in build-ikarus/census of the repository, which git ignores
here = os.path.join(os.path.dirname(os.path.abspath(__file__)), '..', '..', '..', 'build-ikarus', 'census')
os.makedirs(here, exist_ok=True)

def b64(s):
    s = s.replace('-', '+').replace('_', '/'); s += '=' * (-len(s) % 4); return base64.b64decode(s)

def curl(args, data=None):
    return subprocess.run(['curl', '-s', '-L', '-m', '120', '-A', 'Mozilla/5.0'] + args, input=data, capture_output=True).stdout

def mega_api(cmd, folder=None):
    url = 'https://g.api.mega.co.nz/cs?id=1' + ('&n=' + folder if folder else '')
    return json.loads(curl(['-H', 'Content-Type: application/json', '--data-binary', '@-', url], json.dumps([cmd]).encode()))[0]

def aes_ecb_dec(key, data):
    d = Cipher(algorithms.AES(key), modes.ECB()).decryptor(); return d.update(data) + d.finalize()

def aes_cbc_dec(key, data):
    d = Cipher(algorithms.AES(key), modes.CBC(b'\0' * 16)).decryptor(); return d.update(data) + d.finalize()

def mega_key(key32):
    a = struct.unpack('>8I', key32)
    return struct.pack('>4I', a[0] ^ a[4], a[1] ^ a[5], a[2] ^ a[6], a[3] ^ a[7]), key32[16:24]

ADDON = ('dubbing', 'speech', 'voice', 'skrypty', 'scripts')

class Remote:
    """A file of the net that is read by ranges; MEGA files are decrypted (AES-CTR)."""
    def __init__(self, url, size, name, key=None, nonce=None):
        self.url, self.size, self.name, self.key, self.nonce = url, size, name, key, nonce

    def stream(self, start):
        p = subprocess.Popen(['curl', '-s', '-L', '-m', '7200', '-A', 'Mozilla/5.0', '-r', '%d-' % start, self.url],
                             stdout=subprocess.PIPE)
        dec = None
        skip = 0
        if self.key is not None:
            block = start // 16
            dec = Cipher(algorithms.AES(self.key), modes.CTR(self.nonce + struct.pack('>Q', block))).decryptor()
            skip = start - block * 16
        return p, dec, skip

    def read(self, start, size):
        p, dec, skip = self.stream(start - (start % 16 if self.key else 0)) if self.key else self.stream(start)
        out = bytearray()
        want = size + (start % 16 if self.key else 0)
        while len(out) < want:
            c = p.stdout.read(min(1 << 20, want - len(out)))
            if not c:
                break
            out += c
        p.kill()
        if dec is not None:
            out = dec.update(bytes(out))
            out = out[start % 16:]
        return bytes(out[:size])

def mega_target(url):
    m = re.search(r'mega(?:\.co)?\.nz/(file|folder)/([A-Za-z0-9_-]{8})#([A-Za-z0-9_-]+)', url)
    if not m:
        m2 = re.search(r'mega(?:\.co)?\.nz/#(F?)!([A-Za-z0-9_-]{8})!([A-Za-z0-9_-]+)', url)
        if not m2:
            return None
        kind, fid, k = ('folder' if m2.group(1) else 'file'), m2.group(2), m2.group(3)
    else:
        kind, fid, k = m.group(1), m.group(2), m.group(3)
    raw = b64(k)
    if kind == 'file':
        g = mega_api({'a': 'g', 'g': 1, 'ssl': 1, 'p': fid})
        if not isinstance(g, dict) or 'g' not in g:
            return None
        key, nonce = mega_key(raw)
        attr = json.loads(aes_cbc_dec(key, b64(g['at'])).rstrip(b'\0').decode('utf-8', 'replace')[4:])
        return Remote(g['g'], g['s'], attr.get('n', '?'), key, nonce)
    listing = mega_api({'a': 'f', 'c': 1, 'r': 1}, fid)
    best = None
    for n in listing.get('f', []):
        if n.get('t') != 0:
            continue
        key = None
        for part in n.get('k', '').split('/'):
            if ':' in part:
                key = aes_ecb_dec(raw[:16], b64(part.split(':', 1)[1])); break
        if key is None or len(key) < 32:
            continue
        fk, nonce = mega_key(key)
        try:
            name = json.loads(aes_cbc_dec(fk, b64(n['a'])).rstrip(b'\0').decode('utf-8', 'replace')[4:])['n']
        except Exception:
            continue
        low = name.lower()
        archive = low.endswith(('.zip', '.rar', '.7z'))
        rank = (4 if archive else 0) + (0 if any(w in low for w in ADDON) else 2)
        if best is None or (rank, n.get('s', 0)) > best[0]:
            best = ((rank, n.get('s', 0)), n['h'], fk, nonce, name, n.get('s', 0))
    if best is None:
        return None
    g = mega_api({'a': 'g', 'g': 1, 'ssl': 1, 'n': best[1]}, fid)
    return Remote(g['g'], best[5], best[4], best[2], best[3])

def gdrive_target(url):
    m = re.search(r'/file/d/([A-Za-z0-9_-]+)', url) or re.search(r'[?&]id=([A-Za-z0-9_-]+)', url)
    if not m or '/folders/' in url:
        return None
    u = 'https://drive.usercontent.google.com/download?id=%s&export=download&confirm=t' % m.group(1)
    head = subprocess.run(['curl', '-s', '-L', '-m', '60', '-A', 'Mozilla/5.0', '-r', '0-0', '-D', '-', '-o', os.devnull, u],
                          capture_output=True, text=True, errors='replace').stdout
    size = re.findall(r'content-range: bytes 0-0/(\d+)', head, re.I)
    name = re.findall(r'filename="([^"]+)"', head)
    if not size:
        return None
    return Remote(u, int(size[-1]), name[-1] if name else '?')

def zip_entries(r):
    tail = r.read(max(0, r.size - 65558), min(r.size, 65558))
    i = tail.rfind(b'PK\x05\x06')
    if i < 0:
        raise ValueError('not a ZIP')
    cnt, cdsize, cdoff = struct.unpack('<HII', tail[i + 10:i + 20])
    if cdoff == 0xffffffff or cnt == 0xffff:
        j = tail.rfind(b'PK\x06\x06')
        cnt, cdsize, cdoff = struct.unpack('<QQQ', tail[j + 32:j + 56])
    cd = r.read(cdoff, cdsize)
    out = []; p = 0
    while p + 46 <= len(cd) and cd[p:p + 4] == b'PK\x01\x02':
        flags, method = struct.unpack('<HH', cd[p + 8:p + 12])
        csize, usize = struct.unpack('<II', cd[p + 20:p + 28])
        nl, el, cl = struct.unpack('<HHH', cd[p + 28:p + 34])
        off = struct.unpack('<I', cd[p + 42:p + 46])[0]
        name = cd[p + 46:p + 46 + nl].decode('utf-8' if flags & 0x800 else 'cp437', 'replace')
        ex = cd[p + 46 + nl:p + 46 + nl + el]; q = 0
        while q + 4 <= len(ex):
            hid, hl = struct.unpack('<HH', ex[q:q + 4]); body = ex[q + 4:q + 4 + hl]; k = 0
            if hid == 1:
                if usize == 0xffffffff: usize = struct.unpack('<Q', body[k:k + 8])[0]; k += 8
                if csize == 0xffffffff: csize = struct.unpack('<Q', body[k:k + 8])[0]; k += 8
                if off == 0xffffffff: off = struct.unpack('<Q', body[k:k + 8])[0]; k += 8
            q += 4 + hl
        out.append({'name': name, 'method': method, 'csize': csize, 'usize': usize, 'off': off, 'flags': flags})
        p += 46 + nl + el + cl
    return out

class Inflated:
    """The bytes of a ZIP entry while it downloads, inflated (method 8) or stored (0)."""
    def __init__(self, r, entry):
        lh = r.read(entry['off'], 30)
        nl, el = struct.unpack('<HH', lh[26:30])
        start = entry['off'] + 30 + nl + el
        self.p, self.dec, self.skip = r.stream(start - (start % 16) if r.key else start)
        self.head = start % 16 if r.key else 0
        self.z = zlib.decompressobj(-15) if entry['method'] == 8 else None
        self.buf = bytearray(); self.pos = 0; self.eof = False; self.raw = 0
        if entry['flags'] & 1 or entry['method'] not in (0, 8):
            raise ValueError('encrypted or unknown method %d' % entry['method'])

    def _more(self):
        c = self.p.stdout.read(1 << 18)
        if not c:
            self.eof = True; return
        self.raw += len(c)
        if self.dec is not None:
            c = self.dec.update(c)
            if self.head:
                c = c[self.head:]; self.head = 0
        self.buf += self.z.decompress(c) if self.z is not None else c

    def read_at(self, offset, size):
        while self.pos + len(self.buf) < offset + size and not self.eof:
            self._more()
            drop = min(len(self.buf), offset - self.pos)
            if drop > (1 << 24):
                del self.buf[:drop]; self.pos += drop
        s = offset - self.pos
        data = bytes(self.buf[s:s + size])
        if len(data) < size:
            raise EOFError('short entry')
        return data

    def close(self):
        try: self.p.kill()
        except Exception: pass

sys.path.insert(0, os.path.dirname(os.path.abspath(__file__)))
from spinedat import catalog, zipped_read

def mod(m):
    pid = 'sef-%d' % m['id']
    outdir = os.path.join(here, 'dat', pid)
    if os.path.exists(os.path.join(outdir, 'meta.json')):
        return
    os.makedirs(outdir, exist_ok=True)
    meta = {'id': pid, 'name': m['name'], 'game': 0 if m['game'] == 0 else 1, 'source': 'sefaris', 'volumes': [], 'raw': 0}
    target = None
    for l in m['links']:
        try:
            target = mega_target(l) if 'mega' in l else gdrive_target(l) if 'drive.google' in l else None
        except Exception as e:
            meta.setdefault('errors', []).append('%s: %s' % (l[:60], str(e)[:120]))
        if target is not None:
            break
    if target is None:
        meta['skipped'] = 'no readable link'
    else:
        meta['archive'] = target.name; meta['size'] = target.size
        try:
            entries = zip_entries(target)
            for e in entries:
                low = e['name'].lower()
                if not low.endswith(('.mod', '.vdf')) or e['usize'] < 296:
                    continue
                info = {'file': e['name']}
                s = Inflated(target, e)
                try:
                    stamp, flags, dats = catalog(s)
                    info.update(stamp=stamp, flags=flags, dats=len(dats))
                    for k, (off, sz) in enumerate(dats):
                        data = zipped_read(s, off, sz) if flags & 0x20 and flags != 0x50 else s.read_at(off, sz)
                        fn = re.sub(r'[^A-Za-z0-9_]', '_', os.path.basename(e['name']).split('.')[0]) + ('' if k == 0 else '_%d' % k) + '.DAT'
                        open(os.path.join(outdir, fn), 'wb').write(data)
                        info.setdefault('out', []).append(fn)
                except Exception as ex:
                    info['error'] = str(ex)[:200]
                finally:
                    info['raw'] = s.raw; meta['raw'] += s.raw; s.close()
                meta['volumes'].append(info)
        except Exception as ex:
            meta['skipped'] = 'archive: %s' % str(ex)[:150]
    json.dump(meta, open(os.path.join(outdir, 'meta.json'), 'w', encoding='utf-8'), ensure_ascii=False, indent=1)
    got = sum(len(v.get('out', [])) for v in meta['volumes'])
    print('%s %-36s %-40s dats %d raw %.0f MB %s' % (pid, m['name'][:36], meta.get('archive', '')[:40], got, meta['raw'] / 1e6,
                                                    meta.get('skipped', '')), flush=True)

if __name__ == '__main__':
    only = set(sys.argv[1:])
    todo = [m for m in json.load(open(os.path.join(here, 'sefaris-only.json'), encoding='utf-8'))
            if m['game'] in (0, 1) and (not only or m['ext'] in only)]
    with ThreadPoolExecutor(4) as ex:
        list(ex.map(mod, todo))
    print('done', flush=True)
