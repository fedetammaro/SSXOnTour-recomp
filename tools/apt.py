"""Read and edit the game's menu screens: EA archives (BIGF), RefPack, and APT movies (Flash-like bytecode).

The menu loader rewrites a movie in place. It walks every frame, item, event and script, adds the load address to
each pointer, and turns each constant number in a list into a pointer (sub_0026A8F0, sub_0025CE94 and the
instruction table at 0x003908D0). Two users of one such record corrupt it, so `Movie` gives every copy its own
records, and `Movie.check()` looks for shared ones. Only strings may be shared.
"""
import struct

# --- archives -------------------------------------------------------------------------------------

def big_read(d):
    """BIGF archive -> [(name, bytes)]."""
    n = struct.unpack('>I', d[8:12])[0]
    p, out = 16, []
    for _ in range(n):
        off, size = struct.unpack('>II', d[p:p + 8])
        if off + size > len(d):
            raise ValueError('member past the end of the archive')
        p += 8
        e = d.index(b'\0', p)
        out.append((d[p:e].decode('latin1'), d[off:off + size]))
        p = e + 1
    return out


def big_write(ents):
    """[(name, bytes)] -> BIGF archive, entries 128-byte aligned like the game's."""
    hdr = 16 + sum(8 + len(nm) + 1 for nm, _ in ents)
    first = (hdr + 127) & ~127
    body, offs = bytearray(), []
    for _, data in ents:
        offs.append(first + len(body))
        body += data + b'\0' * (-len(data) % 128)
    h = bytearray(b'BIGF') + struct.pack('<I', first + len(body)) + struct.pack('>II', len(ents), hdr)
    for (nm, data), o in zip(ents, offs):
        h += struct.pack('>II', o, len(data)) + nm.encode('latin1') + b'\0'
    return bytes(h + b'\0' * (first - len(h)) + body)


def refpack_unpack(d):
    assert d[1] == 0xFB, 'not RefPack'
    p = 2 + (3 if d[0] & 0x01 else 0)
    n = 4 if d[0] & 0x80 else 3
    size = int.from_bytes(d[p:p + n], 'big')
    p += n
    out = bytearray()
    while p < len(d):
        b0 = d[p]
        if b0 < 0x80:
            b1 = d[p + 1]; p += 2
            lit = b0 & 3; ln = ((b0 >> 2) & 7) + 3; off = ((b0 & 0x60) << 3) + b1 + 1
        elif b0 < 0xC0:
            b1, b2 = d[p + 1], d[p + 2]; p += 3
            lit = b1 >> 6; ln = (b0 & 0x3F) + 4; off = ((b1 & 0x3F) << 8) + b2 + 1
        elif b0 < 0xE0:
            b1, b2, b3 = d[p + 1], d[p + 2], d[p + 3]; p += 4
            lit = b0 & 3; ln = ((b0 & 0x0C) << 6) + b3 + 5; off = ((b0 & 0x10) << 12) + (b1 << 8) + b2 + 1
        elif b0 < 0xFC:
            lit = ((b0 & 0x1F) << 2) + 4; p += 1
            out += d[p:p + lit]; p += lit
            continue
        else:
            lit = b0 & 3; p += 1
            out += d[p:p + lit]
            break
        out += d[p:p + lit]; p += lit
        s = len(out) - off
        for i in range(ln):
            out.append(out[s + i])
    assert len(out) == size, (len(out), size)
    return bytes(out)


def refpack_pack(raw):
    """RefPack with literal blocks only: what the game's decoder reads, without a compressor."""
    out = bytearray([0x10, 0xFB]) + len(raw).to_bytes(3, 'big')
    p = 0
    while len(raw) - p >= 4:
        n = min(112, (len(raw) - p) & ~3)
        out.append(0xE0 + n // 4 - 1)
        out += raw[p:p + n]
        p += n
    out.append(0xFC + len(raw) - p)
    out += raw[p:]
    return bytes(out)


# --- menu movies ----------------------------------------------------------------------------------

def const_names(c):
    """Apt constant file -> names (None for non-strings: registers, numbers)."""
    n, start = struct.unpack('<II', c[0x18:0x20])
    names = []
    for i in range(n):
        t, v = struct.unpack('<II', c[start + 8 * i:start + 8 * i + 8])
        names.append(c[v:c.index(b'\0', v)].decode('latin1') if t == 1 else None)
    return names


# Arguments after each opcode, as the loader skips them and the instruction's own code reads them:
#   I number, J jump, S string pointer (4 bytes, after padding to 4)     L count + constant list (8, padded)
#   F, G function headers (24 and 28, padded)                            B H f i 1, 2, 4, 4 bytes, no padding
ARGS = dict.fromkeys((0x81, 0x87, 0x9F), 'I')
ARGS.update(dict.fromkeys((0x99, 0x9D, 0xB8), 'J'))
ARGS.update(dict.fromkeys((0x8B, 0x8C, 0xA1, 0xA4, 0xA5, 0xA6, 0xA7), 'S'))
ARGS.update(dict.fromkeys((0x88, 0x96), 'L'))
ARGS.update(dict.fromkeys((0xA2, 0xAE, 0xAF, 0xB0, 0xB1, 0xB2, 0xB3, 0xB5), 'B'))
ARGS.update({0x9B: 'F', 0x8E: 'G', 0xA3: 'H', 0xB6: 'H', 0xB4: 'f', 0xB7: 'i'})
# No arguments: every other opcode the game has code for.
ARGS.update(dict.fromkeys(bytes.fromhex(
    '00 0405060708090a0b0c0d0e0f 101112131415 1718 1c1d 202122232425262728292a2b2c 3031323334353637 3a3b3c3d3e3f'
    '404142434445464748494a4b4c4d4e4f 50515253545556 58595a5b5c5d5e 6061626364656667 69 70717273747576 8a 9a 9e'), ''))
# What the game stores in a function header at run time; the file holds these.
FUNC_TAIL = (0x98765432, 0x12345678)

MOVIE, SPRITE = 9, 5
CHAR_SIZE = {1: 28, 2: 60, 3: 20, 5: 20, 7: 12, 9: 60}    # shape, text, font, sprite, image, movie
SCRIPT, PLACE, INIT = 1, 3, 8
ITEM_SIZE = {1: 8, 2: 16, 3: 64, 4: 8, 5: 8, 8: 12}       # script, label, placement, removal, colour, class initialiser


class Movie:
    """A menu movie: its `.apt` (characters, frames, scripts) and `.const` (the scripts' constants) files.

    Edits add to the end of the file and change pointers; nothing moves, so addresses and slots stay valid.
    Anything the code does not know raises ValueError.
    """

    def __init__(self, apt, const):
        if not const.startswith(b'Apt constant file'):
            raise ValueError('not an Apt constant file')
        self.d, self.c = bytearray(apt), bytearray(const)
        self.root, n, at = struct.unpack_from('<3I', const, 0x14)
        if at + 8 * n > len(const):
            raise ValueError('constants past the end of the file')
        self.consts = [struct.unpack_from('<2I', const, at + 8 * i) for i in range(n)]
        self.file_consts = n
        if self.u32(self.root) != MOVIE:
            raise ValueError('no movie at 0x%x' % self.root)

    def save(self):
        c = bytearray(self.c)
        if len(self.consts) > self.file_consts:
            c += b'\0' * (-len(c) % 4)
            struct.pack_into('<2I', c, 0x18, len(self.consts), len(c))
            c += b''.join(struct.pack('<2I', *e) for e in self.consts)
        return bytes(self.d), bytes(c)

    # --- raw data ---

    def words(self, at, n):
        if at + 4 * n > len(self.d):
            raise ValueError('0x%x is past the end of the movie' % at)
        return struct.unpack_from('<%dI' % n, self.d, at)

    def u32(self, at):
        return self.words(at, 1)[0]

    def set_u32(self, at, v):
        struct.pack_into('<I', self.d, at, v)

    def string(self, at):
        """The text at an address, None for a null pointer."""
        if not at:
            return None
        end = self.d.find(b'\0', at)
        if end < 0:
            raise ValueError('0x%x is past the end of the movie' % at)
        return self.d[at:end].decode('latin1')

    def put(self, b):
        """Add bytes at the end, 4-aligned; returns their address."""
        self.d += b'\0' * (-len(self.d) % 4)
        self.d += b
        return len(self.d) - len(b)

    def put_words(self, *v):
        return self.put(struct.pack('<%dI' % len(v), *v))

    def put_string(self, text):
        return 0 if text is None else self.put(text.encode('latin1') + b'\0')

    # --- constants and names ---

    def add_const(self, text):
        names = const_names(self.save()[1])
        if text in names:
            return names.index(text)
        self.consts.append((1, len(self.c)))
        self.c += text.encode('latin1') + b'\0'
        return len(self.consts) - 1

    def rename(self, old, new):
        if len(old) != len(new):
            raise ValueError('%r and %r differ in length' % (old, new))
        # shortcut: replaces bytes, not only strings; a name of a few letters could match numbers or code.
        if len(old) < 6:
            raise ValueError('%r is too short to rename safely' % old)
        for b in (self.d, self.c):
            b[:] = b.replace(old.encode('latin1'), new.encode('latin1'))

    # --- characters, frames, items ---

    def chars(self):
        n, at = self.words(self.root + 20, 2)
        return list(self.words(at, n))

    def frames(self, char):
        """The frames of a sprite (or of the movie, character 0): the address of each frame's count and item list."""
        chars = self.chars()
        if not 0 <= char < len(chars) or not chars[char] or self.u32(chars[char]) not in (SPRITE, MOVIE):
            raise ValueError('character %d is not a sprite' % char)
        n, at = self.words(chars[char] + 8, 2)
        return [at + 8 * i for i in range(n)]

    def items(self, frame):
        n, at = self.words(frame, 2)
        return list(self.words(at, n))

    def set_items(self, frame, items):
        at = self.put_words(*items)
        self.set_u32(frame, len(items))
        self.set_u32(frame + 4, at)

    def item_kind(self, item):
        kind = self.u32(item)
        if kind not in ITEM_SIZE:
            raise ValueError('unknown kind %d of frame item at 0x%x' % (kind, item))
        return kind

    def item_slots(self, item):
        """The addresses of the pointers to an item's scripts."""
        kind = self.item_kind(item)
        if kind == SCRIPT:
            slots = [item + 4]
        elif kind == INIT:
            slots = [item + 8]
        elif kind == PLACE and self.u32(item + 60):
            n, at = self.words(self.u32(item + 60), 2)
            slots = [at + 12 * i + 8 for i in range(n)]
        else:
            slots = []
        return [s for s in slots if self.u32(s)]

    def sprites(self):
        return [i for i, c in enumerate(self.chars()) if c and self.u32(c) in (SPRITE, MOVIE)]

    def scripts(self):
        """Every script as (where, slot). where: ('frame', sprite, frame), ('init', sprite whose class it makes) or
        ('event', sprite, frame, placement's name); slot: what script() and set_script() take."""
        out = []
        for s in self.sprites():
            for f, frame in enumerate(self.frames(s)):
                for it in self.items(frame):
                    for slot in self.item_slots(it):
                        kind = self.u32(it)
                        out.append((('init', self.u32(it + 4)) if kind == INIT else
                                    ('frame', s, f) if kind == SCRIPT else
                                    ('event', s, f, self.string(self.u32(it + 52))), slot))
        return out

    def clone_item(self, item):
        new = self.put(self.d[item:item + ITEM_SIZE[self.item_kind(item)]])
        if self.u32(item) == PLACE and self.u32(item + 60):
            n, at = self.words(self.u32(item + 60), 2)
            self.set_u32(new + 60, self.put_words(n, self.put(self.d[at:at + 12 * n])))
        for a, b in zip(self.item_slots(item), self.item_slots(new)):
            self.set_script(b, self.script(a))
        return new

    def clone_char(self, index):
        """A copy of a text or a sprite, with its own frames, items and scripts; what it places stays the same."""
        chars = self.chars()
        if not 0 <= index < len(chars) or not chars[index]:
            raise ValueError('no character %d' % index)
        kind = self.u32(chars[index])
        if kind not in (2, SPRITE):
            raise ValueError('cannot copy a character of kind %d' % kind)
        new = self.put(self.d[chars[index]:chars[index] + CHAR_SIZE[kind]])
        if kind == SPRITE:
            old = self.frames(index)
            at = self.put(b''.join(self.d[f:f + 8] for f in old))
            self.set_u32(new + 12, at)
            for i, f in enumerate(old):
                self.set_items(at + 8 * i, [self.clone_item(it) for it in self.items(f)])
        chars.append(new)
        at = self.put_words(*chars)
        self.set_u32(self.root + 20, len(chars))
        self.set_u32(self.root + 24, at)
        return len(chars) - 1

    def place(self, sprite, frame, like, name, char, dx, dy, depth):
        """Place a character in a frame: a copy of the placement called `like`, moved by dx, dy, right after it."""
        frames = self.frames(sprite)
        if not 0 <= frame < len(frames):
            raise ValueError('sprite %d has no frame %d' % (sprite, frame))
        items = self.items(frames[frame])
        placed = [it for it in items if self.item_kind(it) == PLACE]
        if depth in [self.u32(it + 8) for it in placed]:
            raise ValueError('depth %d is in use' % depth)
        model = next((it for it in placed if self.string(self.u32(it + 52)) == like), None)
        if model is None:
            raise ValueError('nothing is called %r in frame %d of sprite %d' % (like, frame, sprite))
        chars = self.chars()
        # A character from another movie has no address here; the model's own is known to be one.
        if not 0 <= char < len(chars) or not chars[char] and char != self.u32(model + 12):
            raise ValueError('no character %d' % char)
        new = self.clone_item(model)
        struct.pack_into('<2I', self.d, new + 8, depth, char)
        x, y = struct.unpack_from('<2f', self.d, new + 32)
        struct.pack_into('<2f', self.d, new + 32, x + dx, y + dy)
        self.set_u32(new + 52, self.put_string(name))
        items.insert(items.index(model) + 1, new)
        self.set_items(frames[frame], items)

    # --- scripts ---

    def _code(self, start):
        """Read a script: [(address, opcode, argument address, next address)] up to its end, as the loader walks it."""
        out, p = [], start
        while True:
            if p >= len(self.d):
                raise ValueError('script at 0x%x runs past the end of the movie' % start)
            op, a = self.d[p], p + 1
            if op not in ARGS:
                raise ValueError('unknown instruction 0x%02x at 0x%x' % (op, p))
            if ARGS[op] in tuple('IJSLFG'):
                a = (a + 3) & ~3
            end = a + {'': 0, 'B': 1, 'H': 2, 'L': 8, 'F': 24, 'G': 28}.get(ARGS[op], 4)
            if end > len(self.d):
                raise ValueError('0x%x is past the end of the movie' % end)
            out.append((p, op, a, end))
            if op == 0:
                return out
            p = end

    def _target(self, op, a, end):
        """Where a jump goes, or where a function's body ends; None for other instructions."""
        kind = ARGS[op]
        if kind == 'J':
            return end + struct.unpack_from('<i', self.d, a)[0]
        return end + self.u32(a + {'F': 12, 'G': 16}[kind]) if kind in ('F', 'G') else None

    def script(self, slot):
        """The script a slot points to: (opcode, arguments) items, with 'L0:' strings where jumps and functions end.

        A number, a string or a label is the argument itself; constant lists are tuples of constant numbers;
        a function is (name, parameters, end) for 0x9B and (name, flags, ((register, name), ...), end) for 0x8E.
        """
        code = self._code(self.u32(slot))
        starts = {p for p, *_ in code}
        targets = sorted({t for _, op, a, end in code for t in [self._target(op, a, end)] if t is not None})
        for t in targets:
            if t not in starts:
                raise ValueError('a jump to 0x%x, which is not an instruction of this script' % t)
        label = {t: 'L%d' % i for i, t in enumerate(targets)}
        out = []
        for p, op, a, end in code:
            if p in label:
                out.append(label[p] + ':')
            kind, to = ARGS[op], label.get(self._target(op, a, end))
            if kind == '':
                arg = ()
            elif kind == 'J':
                arg = to
            elif kind == 'S':
                arg = self.string(self.u32(a))
            elif kind == 'L':
                n, at = self.words(a, 2)
                arg = self.words(at, n)
            elif kind == 'F':
                name, n, at = self.words(a, 3)
                arg = (self.string(name), tuple(self.string(s) for s in self.words(at, n)), to)
            elif kind == 'G':
                name, n, flags, at = self.words(a, 4)
                w = self.words(at, 2 * n)
                arg = (self.string(name), flags, tuple((w[2 * i], self.string(w[2 * i + 1])) for i in range(n)), to)
            else:
                arg = struct.unpack_from('<' + kind, self.d, a)[0]
            out.append((op, arg))
        return out

    def set_script(self, slot, ops):
        """Write a script (see script()) at the end of the file, with its own strings and lists, and point slot to it."""
        mark = len(self.d)
        try:
            self._set_script(slot, ops)
        except BaseException:
            del self.d[mark:]
            raise

    def _set_script(self, slot, ops):
        codes = [o[0] for o in ops if not isinstance(o, str)]
        if codes.count(0) != 1 or ops[-1] != (0, ()):
            raise ValueError('a script needs one end, its last instruction')
        # First the strings and lists. Then each instruction is a size and a function that makes its bytes.
        prog = []
        for o in ops:
            if isinstance(o, str):
                prog.append(o[:-1])
                continue
            op, arg = o
            if op not in ARGS:
                raise ValueError('unknown instruction 0x%02x' % op)
            kind = ARGS[op]
            if kind == 'S':
                kind, arg = 'I', self.put_string(arg)
            elif kind == 'L':
                kind, arg = '2I', (len(arg), self.put_words(*arg))
            elif kind == 'F':
                name, params, to = arg
                at = self.put_words(*[self.put_string(s) for s in params])
                arg = (self.put_string(name), len(params), at, to, *FUNC_TAIL)
            elif kind == 'G':
                name, flags, params, to = arg
                at = self.put_words(*[v for r, s in params for v in (r, self.put_string(s))])
                arg = (self.put_string(name), len(params), flags, at, to, *FUNC_TAIL)
            prog.append((op, kind, arg if isinstance(arg, tuple) else (arg,)))
        start = self.put(b'')
        labels = {}
        for last in (False, True):                      # the first pass finds the labels
            out = bytearray()
            for o in prog:
                if isinstance(o, str):
                    labels[o] = start + len(out)
                    continue
                op, kind, arg = o
                out.append(op)
                if kind in ('I', 'J', '2I', 'F', 'G'):
                    out += b'\0' * (-len(out) % 4)
                form = {'J': 'i', 'F': '6I', 'G': '7I'}.get(kind, kind)
                end = start + len(out) + struct.calcsize('<' + form)
                if kind in ('J', 'F', 'G'):
                    if last and not set(labels).issuperset(a for a in arg if isinstance(a, str)):
                        raise ValueError('no label %s in this script' % [a for a in arg if isinstance(a, str)])
                    arg = [labels.get(a, end) - end if isinstance(a, str) else a for a in arg]
                try:
                    out += struct.pack('<' + form, *arg)
                except struct.error as e:
                    raise ValueError('instruction 0x%02x: %s' % (op, e))
        self.put(out)
        self.set_u32(slot, start)

    # --- check ---

    def check(self):
        """ValueError when two users share anything the loader rewrites, or a script uses a constant that is not there."""
        used = []

        def use(at, size, who):
            if size:
                used.append((at, at + size, who))

        chars = self.chars()
        use(self.u32(self.root + 24), 4 * len(chars), 'the character table')
        for i, c in enumerate(chars):
            if c:
                kind = self.u32(c)
                if kind not in CHAR_SIZE:
                    raise ValueError('unknown kind %d of character %d' % (kind, i))
                use(c, CHAR_SIZE[kind], 'character %d' % i)
        for s in self.sprites():
            frames = self.frames(s)
            for f, frame in enumerate(frames):
                who = 'sprite %d frame %d' % (s, f)
                use(frame, 8, who)
                items = self.items(frame)
                use(self.u32(frame + 4), 4 * len(items), who + ' item list')
                for it in items:
                    who_it = '%s item 0x%x' % (who, it)
                    use(it, ITEM_SIZE[self.item_kind(it)], who_it)
                    if self.u32(it) == PLACE and self.u32(it + 60):
                        n, at = self.words(self.u32(it + 60), 2)
                        use(self.u32(it + 60), 8, who_it + ' events')
                        use(at, 12 * n, who_it + ' event list')
                    for slot in self.item_slots(it):
                        self._check_script(self.u32(slot), who_it + ' script', use)
        used.sort()
        for (a, end, who), (b, _, other) in zip(used, used[1:]):
            if b < end:
                raise ValueError('%s and %s share 0x%x' % (who, other, b))

    def _check_script(self, start, who, use):
        code = self._code(start)
        use(start, code[-1][3] - start, who)
        for p, op, a, _ in code:
            what = '%s, instruction at 0x%x' % (who, p)
            if ARGS[op] == 'L':
                n, at = self.words(a, 2)
                use(at, 4 * n, what)
                if any(i >= len(self.consts) for i in self.words(at, n)):
                    raise ValueError(what + ': no such constant')
            elif ARGS[op] == 'F':
                use(self.u32(a + 8), 4 * self.u32(a + 4), what)
            elif ARGS[op] == 'G':
                use(self.u32(a + 12), 8 * self.u32(a + 4), what)
