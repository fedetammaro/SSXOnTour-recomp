"""tools/apt.py: reading and editing EA menu movies, on a small hand-made movie and, with the game's files (game/),
on three real menu screens."""
import os
import struct
import sys

sys.path.insert(0, os.path.join(os.path.dirname(__file__), '..', 'tools'))
import apt

fails = 0


def check(ok, what):
    global fails
    if not ok:
        print('FAIL', what)
        fails += 1


def refused(what, why, f, *args):
    """f(*args) raises ValueError and the message says why."""
    try:
        f(*args)
        check(False, what)
    except ValueError as e:
        check(why in str(e), '%s: %s' % (what, e))


def make(script, share=False):
    """A movie with one text and one sprite; `script` gets the address of a constant list and returns frame 0's code.
    share: the sprite's two frames use one list of items."""
    d = bytearray(b'Apt Data'.ljust(16, b'\0'))

    def put(b):
        d.extend(b'\0' * (-len(d) % 4))
        d.extend(b)
        return len(d) - len(b)

    def words(*v):
        return put(struct.pack('<%dI' % len(v), *v))

    root = put(b'\0' * 60)
    consts = words(0, 1)
    code = put(script(consts))
    click = put(bytes([0x5A, 0x17, 0]))
    events = words(1, words(0x40000, 0, click))
    place = put(struct.pack('<IIii6f6I', 3, 0x26, 4, 1, 1, 0, 0, 1, 10, 20, 0, 0, 0, put(b'row\0'), 0, events))
    items = words(place, words(1, code))
    frames = words(2, items, *((2, items) if share else (0, 0)))
    text = put(struct.pack('<15I', 2, *[0] * 12, put(b'mymenu label\0'), 0))
    sprite = words(5, 0, 2, frames, 0)
    top = words(1, words(words(5, 0xFF)))
    struct.pack_into('<15I', d, root, 9, 0x09876543, 1, top, 0, 3, words(root, text, sprite), 640, 480, 0, 0, 0, 0, 0, 0)
    c = b'Apt constant file\x1a\0\0' + struct.pack('<III', root, 2, 32) + struct.pack('<IIII', 1, 48, 1, 55)
    return bytes(d), c + b'mymenu\0play\0'


def push(at, *lists):
    """A script at address `at` (4-aligned): one push of the two constants at each of `lists`, then the end."""
    return b''.join(b'\x96\0\0\0' + struct.pack('<II', 2, p) for p in lists) + b'\0'


plain = make(lambda l: push(0, l))

# --- constants and names ---
m = apt.Movie(*plain)
check(m.save() == plain, 'saving an unchanged movie gives the same bytes')
check(m.add_const('play') == 1, 'a known constant keeps its index')
i = m.add_const('GfxStep')
check((i, m.add_const('GfxStep')) == (2, 2), 'a new constant is added once')
check(apt.const_names(m.save()[1]) == ['mymenu', 'play', 'GfxStep'], 'the new constant is read back')
check(m.save() == m.save(), 'saving twice gives the same bytes')

refused('a rename to another length is refused', 'length', m.rename, 'optionsmenu', 'graphic')
m.rename('mymenu', 'gfmenu')
a, c = m.save()
check(apt.const_names(c)[0] == 'gfmenu' and b'gfmenu label' in a and b'mymenu' not in a + c, 'rename reaches both files')

# --- scripts ---
m = apt.Movie(*plain)
slots = dict(m.scripts())
check(set(slots) == {('frame', 2, 0), ('event', 2, 0, 'row')}, 'every script is listed: %s' % list(slots))
code = slots['frame', 2, 0]
check(m.script(code) == [(0x96, (0, 1)), (0x00, ())], 'a push reads as its constants')

ops = [
    (0x88, (1, 0)),
    'L0:',
    (0xB5, 3), (0xB6, 0x1234), (0xB4, 0.5), (0xB7, -7),    # these numbers follow the opcode without padding
    (0xA1, 'fe/options/graphics'),
    (0x9D, 'L2'),
    (0x9B, ('', ('a', 'b'), 'L1')), (0xA2, 1), (0x3E, ()),
    'L1:',
    (0x8E, (None, 0x2A, ((1, 'self'),), 'L2')), (0x96, (0,)), (0x17, ()),
    'L2:',
    (0x87, 2), (0x99, 'L0'), (0x00, ()),
]
m.set_script(code, ops)
check(m.script(code) == ops, 'a script is read back as written: %s' % m.script(code))
check(apt.Movie(*m.save()).script(code) == ops, 'and after saving')
m.check()
raw = m.save()[0]
at = raw.index(b'\xb5\x03\xb6\x34\x12\xb4')
check(raw[at + 6:at + 15] == struct.pack('<f', 0.5) + b'\xb7' + struct.pack('<i', -7), 'numbers are not aligned')

refused('a jump to a missing label is refused', 'L9', m.set_script, code, [(0x99, 'L9'), (0x00, ())])
refused('a script without an end is refused', 'end', m.set_script, code, [(0x17, ())])
refused('code after the end is refused', 'end', m.set_script, code, [(0x00, ()), (0x17, ()), (0x00, ())])
refused('writing an unknown instruction is refused', '0xff', m.set_script, code, [(0xFF, ()), (0x00, ())])
refused('a byte argument past 255 is refused', '0xb5', m.set_script, code, [(0xB5, 256), (0x00, ())])
check(m.script(code) == ops, 'a refused script changes nothing')

bad = apt.Movie(*make(lambda l: bytes([0x17, 0xFF, 0])))
slot = dict(bad.scripts())['frame', 2, 0]
where = struct.unpack_from('<I', bad.save()[0], slot)[0] + 1
refused('an unknown instruction is refused with its offset', hex(where), bad.script, slot)
# 0x99 at 0, its argument at 4: a jump one byte into itself
bad = apt.Movie(*make(lambda l: b'\x99\0\0\0' + struct.pack('<i', -7) + b'\0'))
refused('a jump into an instruction is refused', 'jump', bad.script, dict(bad.scripts())['frame', 2, 0])

# --- characters and placements ---
m = apt.Movie(*plain)
new = m.clone_char(2)
check(new == 3, 'a copied character goes at the end of the table')
m.check()
slots = dict(m.scripts())
check(slots['event', 3, 0, 'row'] != slots['event', 2, 0, 'row'], 'the copy has its own scripts')
m.set_script(slots['event', 3, 0, 'row'], [(0x00, ())])
check(len(m.script(slots['event', 2, 0, 'row'])) == 3, 'changing the copy leaves the original')
refused('copying a character that is not there is refused', '99', m.clone_char, 99)
refused('copying an unknown kind of character is refused', 'kind 9', m.clone_char, 0)

m.place(2, 0, 'row', 'row2', new, 5, 37, 8)
m.check()
m = apt.Movie(*m.save())
a = m.save()[0]
p = a.index(struct.pack('<iiff', 8, new, 1, 0)) - 8
check(struct.unpack_from('<2f', a, p + 32) == (15, 57), 'a placement is moved from the one it copies')
check(('event', 2, 0, 'row2') in dict(m.scripts()), 'and has its name and its own events')
refused('a placement like one that is not there is refused', 'nope', m.place, 2, 0, 'nope', 'x', new, 0, 0, 9)
refused('a depth in use is refused', 'depth', m.place, 2, 0, 'row', 'x', new, 0, 0, 8)
refused('a character that is not there is refused', '99', m.place, 2, 0, 'row', 'x', 99, 0, 0, 9)
refused('a frame that is not there is refused', 'frame', m.place, 2, 7, 'row', 'x', new, 0, 0, 9)

m = apt.Movie(*plain)
m.set_u32(m.u32(m.root + 24) + 4, 0)                    # what `row` places now comes from another movie
m.place(2, 0, 'row', 'row2', 1, 0, 0, 8)
check(('event', 2, 0, 'row2') in dict(m.scripts()), 'an imported character can be placed again')

# --- shared records ---
refused('two pushes with one constant list', 'share', apt.Movie(*make(lambda l: push(0, l, l))).check)
refused('two frames with one item list', 'share', apt.Movie(*make(lambda l: push(0, l), share=True)).check)

# --- damaged files ---
refused('a file that is not a constant file', 'constant file', apt.Movie, plain[0], b'x' * 64)
refused('a cut movie', 'past the end', apt.Movie(plain[0][:200], plain[1]).check)

# --- the game's own screens ---
viv = os.path.join(os.path.dirname(__file__), '..', 'game', 'data/fe/screens/screens.viv')
if os.path.exists(viv):
    members = dict(apt.big_read(open(viv, 'rb').read()))
    for stem in ('optionsmenu', 'extras', 'hudoption'):
        files = dict(apt.big_read(next(d for n, d in members.items() if n.endswith('/%s.big' % stem))))
        pair = [apt.refpack_unpack(files[stem + e]) for e in ('.apt', '.const')]
        m = apt.Movie(*pair)
        m.check()
        check(m.save() == tuple(pair), stem + ': unchanged')
        before = [(s, m.script(s)) for _, s in m.scripts()]
        check(len(before) > 30, '%s: only %d scripts found' % (stem, len(before)))
        for s, ops in before:
            m.set_script(s, ops)
        m = apt.Movie(*m.save())
        check([(s, m.script(s)) for _, s in m.scripts()] == before, stem + ': every script survives being rewritten')
        m.check()
        if stem == 'optionsmenu':
            clip = m.clone_char(147)
            m.check()
            names = [k[3] for k, _ in m.scripts() if k[0] == 'event']
            owner = next(k for k, _ in m.scripts() if k[0] == 'event')
            m.place(owner[1], owner[2], names[0], 'gfxButton', clip, 0, 37, 999)
            m.check()
            check(('event', owner[1], owner[2], 'gfxButton') in dict(m.scripts()), 'Options: a button is added')
else:
    print('no game/: the real screens are not checked')

print('apt_test:', 'FAIL' if fails else 'ok')
sys.exit(1 if fails else 0)
