#!/usr/bin/env python3
"""Extract an Xbox disc image (XDVDFS, .iso) with the standard library only.

    python3 -I tools/xiso_extract.py <image.iso> <out dir>

Exit 0 and the disc's tree in <out dir>; exit 1 and a message on stderr otherwise. The image is read by seeking, never
loaded whole. Redump rips keep the game's volume after a video partition, so a few known offsets are tried."""
import os
import struct
import sys

SECTOR = 2048
MAGIC = b'MICROSOFT*XBOX*MEDIA'
# plain XDVDFS, then the XGD1, XGD2 and XGD3 layouts (volume start in bytes)
VOLUME_OFFSETS = (0, 0x18300000, 0x2080000, 0xFD90000)


def find_volume(f):
    """Byte offset of the XDVDFS volume in f; ValueError if there is none."""
    for off in VOLUME_OFFSETS:
        f.seek(off + 32 * SECTOR)
        if f.read(len(MAGIC)) == MAGIC:
            return off
    raise ValueError('no XDVDFS volume')


def _read(f, size, pos, what):
    f.seek(pos)
    data = f.read(size)
    if len(data) != size:
        raise ValueError('image truncated: %s' % what)
    return data


def _walk(f, vol, sector, size, rel, dirs):
    """Yield (path parts, sector, size, is_dir) for the directory at `sector`, depth first."""
    if size == 0:
        return
    if sector in dirs:  # also catches two entries sharing one directory
        raise ValueError('loop in directory ' + '/'.join(rel))
    dirs.add(sector)
    d = _read(f, size, vol + sector * SECTOR, 'directory ' + '/'.join(rel))
    seen = set()
    todo = [0]
    while todo:
        pos = todo.pop()
        if pos in seen:
            raise ValueError('loop in directory ' + '/'.join(rel))
        seen.add(pos)
        if pos + 14 > len(d):
            raise ValueError('bad directory entry in ' + '/'.join(rel))
        left, right, sec, fsize, attr, n = struct.unpack_from('<HHIIBB', d, pos)
        if left == 0xFFFF and right == 0xFFFF and sec == 0xFFFFFFFF:  # unused sector (0xFF fill)
            continue
        name = d[pos + 14:pos + 14 + n].decode('latin-1')
        if n == 0 or '/' in name or '\\' in name or '\0' in name or name in ('.', '..'):
            raise ValueError('bad name %r in %s' % (name, '/'.join(rel) or '/'))
        for nxt in (right, left):
            if nxt:
                todo.append(nxt * 4)
        if attr & 0x10:
            yield from _walk(f, vol, sec, fsize, rel + [name], dirs)
        else:
            yield rel + [name], sec, fsize


def extract(iso_path, out_dir):
    """Write the disc's files under out_dir; returns how many. ValueError for a bad or truncated image."""
    count = 0
    with open(iso_path, 'rb') as f:
        vol = find_volume(f)
        f.seek(vol + 32 * SECTOR + len(MAGIC))
        root, rsize = struct.unpack('<II', f.read(8))
        total = os.fstat(f.fileno()).st_size
        files = list(_walk(f, vol, root, rsize, [], set()))
        for parts, sec, size in files:  # check everything before writing anything
            if vol + sec * SECTOR + size > total:
                raise ValueError('image truncated: %s' % '/'.join(parts))
        for parts, sec, size in files:
            dest = os.path.join(out_dir, *parts)
            os.makedirs(os.path.dirname(dest), exist_ok=True)
            f.seek(vol + sec * SECTOR)
            with open(dest, 'wb') as o:
                left = size
                while left:
                    chunk = f.read(min(left, 1 << 20))
                    o.write(chunk)
                    left -= len(chunk)
            count += 1
    return count


def main(argv):
    if len(argv) != 3:
        print('usage: xiso_extract.py <image.iso> <out dir>', file=sys.stderr)
        return 2
    try:
        n = extract(argv[1], argv[2])
    except OSError as e:
        print('%s: %s' % (argv[1], e), file=sys.stderr)
        return 1
    except ValueError as e:
        print('not an Xbox disc image: %s' % argv[1] if str(e) == 'no XDVDFS volume' else '%s: %s' % (argv[1], e),
              file=sys.stderr)
        return 1
    print('%d files extracted to %s' % (n, argv[2]))
    return 0


if __name__ == '__main__':
    sys.exit(main(sys.argv))
