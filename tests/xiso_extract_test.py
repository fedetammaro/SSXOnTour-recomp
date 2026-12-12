"""tools/xiso_extract.py: reading Xbox disc images (XDVDFS), on tiny images built here (no game data)."""
import os
import struct
import subprocess
import sys
import tempfile

TOOLS = os.path.join(os.path.dirname(os.path.abspath(__file__)), '..', 'tools')
sys.path.insert(0, TOOLS)  # python -I does not add the script's folder; the test imports the module itself
import xiso_extract

SECTOR = 2048
MAGIC = b'MICROSOFT*XBOX*MEDIA'
fails = 0


def check(ok, what):
    global fails
    if not ok:
        print('FAIL', what)
        fails += 1


def entry(left, right, sector, size, attr, name):
    b = struct.pack('<HHIIBB', left, right, sector, size, attr, len(name)) + name
    return b + b'\xff' * (-len(b) % 4)


def build_dir(items):
    """items: [(name bytes, sector, size, attr)] sorted by name, laid out as a balanced tree; returns the sectors."""
    def tree(lo, hi, out):  # returns dword offset of the subtree root
        if lo >= hi:
            return 0
        mid = (lo + hi) // 2
        name, sec, size, attr = items[mid]
        pos = len(out)
        out.extend(b'\0' * 14)  # placeholder, patched below
        out.extend(name + b'\xff' * (-(14 + len(name)) % 4))
        left, right = tree(lo, mid, out), tree(mid + 1, hi, out)
        out[pos:pos + 14] = struct.pack('<HHIIBB', left // 4, right // 4, sec, size, attr, len(name))
        return pos
    out = bytearray()
    if not items:
        return b'\xff' * SECTOR
    root = tree(0, len(items), out)
    assert root == 0
    return bytes(out) + b'\xff' * (-len(out) % SECTOR)


def image(files, base=0, dirs=None):
    """files: {path: bytes}; returns a sparse-friendly bytearray-free write function target: (path -> written)."""
    # layout: volume at `base`, descriptor at +0x10000 (sector 32), root dir at sector 33, then dirs and data
    tree = {}
    for p, data in files.items():
        parts = p.split('/')
        d = tree
        for part in parts[:-1]:
            d = d.setdefault(part, {})
        d[parts[-1]] = data
    chunks = []  # (sector, bytes), sector relative to the volume
    nxt = [33]

    def put(data):
        s = nxt[0]
        chunks.append((s, data))
        nxt[0] += max(1, -(-len(data) // SECTOR))
        return s

    def make(d):
        # directory sectors must be known before the entries: reserve, fill after children
        items = []
        for name in sorted(d, key=lambda n: n.upper().encode()):
            v = d[name]
            if isinstance(v, dict):
                s, size = make(v)
                items.append((name.encode(), s, size, 0x10))
            else:
                items.append((name.encode(), put(v) if v else 0, len(v), 0x20))
        raw = build_dir(items)
        return put(raw), len(raw)
    rs, rsize = make(tree)
    return base, rs, rsize, chunks


def write_image(path, files, base=0):
    base, rs, rsize, chunks = image(files, base)
    with open(path, 'wb') as f:
        hdr = MAGIC + struct.pack('<II', rs, rsize) + b'\0' * (0x7EC - 28) + MAGIC
        f.seek(base + 32 * SECTOR)
        f.write(hdr)
        for s, data in chunks:
            f.seek(base + s * SECTOR)
            f.write(data)
        end = base + (max(s + max(1, -(-len(d) // SECTOR)) for s, d in chunks)) * SECTOR
        f.truncate(end)


def run(*args):
    return subprocess.run([sys.executable, '-I', os.path.join(TOOLS, 'xiso_extract.py'), *args],
                          capture_output=True, text=True)


def tree_of(root):
    out = {}
    for dp, _, fs in os.walk(root):
        for n in fs:
            p = os.path.join(dp, n)
            out[os.path.relpath(p, root)] = open(p, 'rb').read()
    return out


def roundtrip(what, files, base=0):
    with tempfile.TemporaryDirectory() as t:
        iso, out = os.path.join(t, 'a b.iso'), os.path.join(t, "o 'x' dir")
        write_image(iso, files, base)
        r = run(iso, out)
        check(r.returncode == 0, '%s: exit %d %s' % (what, r.returncode, r.stderr))
        check(tree_of(out) == files, '%s: tree differs' % what)
        return r


def test_flat_at_offset_0():
    roundtrip('flat', {'default.xbe': b'XBEH' + bytes(range(256)) * 20, 'b.txt': b'hello'})


def test_nested_dirs_and_spaces():
    roundtrip('nested', {'data/fe/a b.big': b'x' * 5000, 'data/z.bin': b'zz', 'default.xbe': b'q'})


def test_volume_after_video_partition():
    for base in (0x18300000, 0x2080000, 0xFD90000):
        roundtrip('base %X' % base, {'default.xbe': b'abc' * 1000, 'd/e': b'1'}, base)
        with tempfile.TemporaryDirectory() as t:
            write_image(os.path.join(t, 'v.iso'), {'a': b'1'}, base)
            with open(os.path.join(t, 'v.iso'), 'rb') as f:
                check(xiso_extract.find_volume(f) == base, 'find_volume at %X' % base)


def test_not_xbox():
    with tempfile.TemporaryDirectory() as t:
        iso = os.path.join(t, 'r.iso')
        open(iso, 'wb').write(os.urandom(0x20000))
        r = run(iso, os.path.join(t, 'o'))
        check(r.returncode == 1 and r.stderr.strip() == 'not an Xbox disc image: ' + iso, 'not xbox: %r' % r.stderr)
        check(not os.path.exists(os.path.join(t, 'o')), 'not xbox: nothing created')


def test_empty_file():
    roundtrip('empty', {'e.bin': b'', 'f': b'1'})


def test_truncated_and_bad_names():
    with tempfile.TemporaryDirectory() as t:
        iso, out = os.path.join(t, 'a.iso'), os.path.join(t, 'o')
        _, rs, _, _ = image({'big': b'x' * 10000})
        write_image(iso, {'big': b'x' * 10000})
        with open(iso, 'r+b') as f:  # the entry's size now runs past the end of the image
            f.seek(rs * SECTOR + 8)
            f.write(struct.pack('<I', 10000 + 8 * SECTOR))
        r = run(iso, out)
        check(r.returncode == 1 and r.stderr.strip().endswith('image truncated: big'), 'file past EOF: %r' % r.stderr)
        check(not os.path.exists(out), 'file past EOF: nothing written')
        write_image(iso, {'big': b'x' * 10000})
        with open(iso, 'r+b') as f:  # the root directory itself cut off
            f.truncate(rs * SECTOR)
        r = run(iso, out)
        check(r.returncode == 1 and 'image truncated: directory' in r.stderr, 'directory cut: %r' % r.stderr)
        for placeholder, bad in (('a.b', b'a/b'), ('xx', b'..')):
            write_image(iso, {placeholder: b'1'})
            data = open(iso, 'rb').read().replace(placeholder.encode(), bad)
            open(iso, 'wb').write(data)
            r = run(iso, out)
            check(r.returncode == 1 and 'bad name' in r.stderr, 'bad name %r: %r' % (bad, r.stderr))


def test_directory_loops():
    with tempfile.TemporaryDirectory() as t:
        iso, out = os.path.join(t, 'a.iso'), os.path.join(t, 'o')
        _, rs, _, _ = image({'d/f': b'1'})
        write_image(iso, {'d/f': b'1'})
        with open(iso, 'r+b') as f:  # the root's subdirectory entry points back at the root
            f.seek(rs * SECTOR + 4)
            f.write(struct.pack('<I', rs))
        r = run(iso, out)
        check(r.returncode == 1 and 'loop in directory' in r.stderr and 'Traceback' not in r.stderr,
              'cycle to root: %r' % r.stderr)
        files = {'a/f': b'1', 'b/f': b'2'}
        _, rs, _, _ = image(files)
        write_image(iso, files)
        with open(iso, 'r+b') as f:  # both subdirectory entries (at 0 and 16) share one directory sector
            f.seek(rs * SECTOR + 20)
            other = f.read(4)
            f.seek(rs * SECTOR + 4)
            f.write(other)
        r = run(iso, out)
        check(r.returncode == 1 and 'loop in directory' in r.stderr, 'shared directory: %r' % r.stderr)


for name, fn in list(globals().items()):
    if name.startswith('test_'):
        fn()
sys.exit(1 if fails else 0)
