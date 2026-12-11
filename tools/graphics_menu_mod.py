#!/usr/bin/env python3
"""Make the "graphics-menu" asset mod from your own copy of the game.

    tools/graphics_menu_mod.py GAME_DIR MODS_DIR

With the mod on, the game's Options menu has one more entry, GRAPHICS. It opens a page with the port's graphics
settings, and that page's EFFECTS opens a second one. Off (not in the launcher's mod list), the game plays as shipped.

The screens are EA APT movies (tools/apt.py) in data/fe/screens/screens.viv; the game opens `screens.viv|<member>` as
a loose file before the archive, and the mod's files have `@` for the `|` (docs/MODS.md). Both pages are copies of the
Options screen with their own class name, because a screen deletes its class when it closes. Their rows hold no
settings: they show the text of `Options.GfxState` and send the buttons to `Options.GfxStep` and `Options.GfxSave`,
which the port adds to the game (src/gfx_menu.c, src/gfx_rows.c).
"""
import hashlib
import os
import shutil
import struct
import sys

from apt import PLACE, Movie, big_read, big_write, const_names, refpack_pack, refpack_unpack

VIV = 'data/fe/screens/screens.viv'
DIR = 'data/fe/screens/ssx/fe/options/'
SCREEN = 'optionsmenu'
# The code of the one Options screen this was written for: the numbers below are its characters and frames.
SHA256 = 'e2264d5b9d64d75f0b0008bf816463056f36adf56666fdc7a048284962e34595'

MENU, TITLE, CLASS = 151, 84, 195                  # sprites: the list, the title, the one whose init makes the class
ROW, GREY, BLACK, BUTTON = 147, 145, 146, 150       # the last entry's sprite and its two texts; a button
BLACK_FRAME = 14                                    # where an entry's text turns from grey (disabled) to black

# (page number for the port, class, title, distance between rows and from a label to its value, rows), in the order of
# src/gfx_rows.c
PAGES = {
    'graphics': (0, 'graphicmenu', 'Graphics', 30, 205, ('RESOLUTION', 'ASPECT RATIO', 'FULLSCREEN', 'HUD AT EDGES',
                                                         'ANTI-ALIASING', 'TEXTURE FILTER', 'EFFECTS')),
    'effects': (1, 'effectsmenu', 'Effects', 37, 160, ('CRT', 'INK & COLOR', 'COLOR', 'SHARPEN', 'LINES')),
}
PARENT = {'graphics': 'fe/options/optionsmenu', 'effects': 'fe/options/graphics'}


# --- scripts: each function returns instructions for Movie.set_script -------------------------------

def text(s):
    return [(0xA1, s)]


def number(n):
    return [(0xB5, n)]


def get(path):
    """The value of a name or of a member: 'gFM', 'menu.mScreen.text'."""
    first, *rest = path.split('.')
    return text(first) + [(0x1C, ())] + [op for m in rest for op in text(m) + [(0x4E, ())]]


def put(path, value):
    obj, name = path.rsplit('.', 1)
    return get(obj) + text(name) + value + [(0x4F, ())]


def args(values):
    return [op for v in reversed(values) for op in v] + number(len(values))


def value_of(path, *values):
    """The result of a method call."""
    obj, name = path.rsplit('.', 1)
    return args(values) + get(obj) + text(name) + [(0x52, ())]


def call(path, *values):
    return value_of(path, *values) + [(0x17, ())]


def play_sound(n):
    return args([number(n)]) + text('playSound') + [(0x3D, ()), (0x17, ())]


class Labels:
    """Functions and ifs need labels, one name per script."""
    n = 0

    def new(self):
        self.n += 1
        return 'new%d' % self.n

    def func(self, body, params=()):
        end = self.new()
        return [(0x9B, ('', params, end)), *body, end + ':']

    def when(self, condition, body):
        end = self.new()
        return [*condition, (0x12, ()), (0x9D, end), *body, end + ':']


def key_is(key):
    return get('keyCode') + get('INPUTCODE.' + key) + [(0x49, ())]


def transition(dest, rev):
    """How to move to another screen: the parent slides up and away, and the child comes in from below."""
    fields = {'dest': dest, 'file': 'trans/generic4_rev' if rev else 'trans/generic4_fwd',
              'outro': 'outroExtras' if rev else 'outroGame', 'intro': 'introGame' if rev else 'introExtras',
              'depthSwap': 'overOver'}
    return [op for k, v in fields.items() for op in text(k) + text(v)] + number(len(fields)) + [(0x43, ())]


def open_page(menu, button, page):
    return (play_sound(1) + call('%s.%s.trigger' % (menu, button)) +
            call('gTransMan.gotoScreen', text('fe/options/' + page), transition('fe/options/' + page, False)))


# --- the movie --------------------------------------------------------------------------------------

def slot_of(m, where):
    return next(s for w, s in m.scripts() if w == where)


def pooled(m, ops):
    """Finds a name in the script's constant pool, for the instructions that take a place in it."""
    names = const_names(m.save()[1])
    return [names[i] for i in ops[0][1]].index


def function_at(ops, k, name):
    """Where the function stored under a name starts, and where its body ends."""
    i = next(i for i, o in enumerate(ops) if o == (0xA2, k(name)) and ops[i + 1][0] in (0x8E, 0x9B)) + 1
    return i, ops.index(ops[i][1][-1] + ':')


def placed(m, frame, name):
    return next(it for it in m.items(frame) if m.u32(it) == PLACE and m.string(m.u32(it + 52)) == name)


def add_text(m, like, label):
    new = m.clone_char(like)
    m.set_u32(m.chars()[new] + 52, m.put_string(label))
    return new


def add_row(m, i, label, like, name, dx, dy, depth):
    """A row of the list, placed like another one: what it shows (`name`Clip) and its button (`name`Button)."""
    clip = m.clone_char(ROW)
    for f, char in ((0, GREY), (BLACK_FRAME, BLACK)):
        m.set_u32(placed(m, m.frames(clip)[f], 'text') + 12, add_text(m, char, label))
    m.place(MENU, 0, like + 'Clip', name + 'Clip', clip, dx, dy, depth)
    m.place(MENU, 0, like + 'Button', name + 'Button', BUTTON, dx, dy, depth + 85)
    slot = slot_of(m, ('event', MENU, 0, name + 'Button'))
    ops = m.script(slot)
    for var, op in (('mClipFile', (0xA6, name + 'Clip')), ('m_tabIndex', (0xB5, i)),
                    ('m_initiallySelected', (0x74 if i else 0x73, ()))):
        at = ops.index((0xA1, var)) + 1
        if ops[at][0] == 0x72:                      # "set to 0" is one instruction: the others need the set
            ops.insert(at + 1, (0x1D, ()))
        ops[at] = op
    m.set_script(slot, ops)


def add_values(m, name, chars, distance, depth):
    """The two texts for a row's value, black and grey; the page fills one of them. They are beside the row, not in
    it, because the game makes a row's texts again each time its look changes."""
    row = placed(m, m.frames(MENU)[0], name + 'Clip')
    label = placed(m, m.frames(m.u32(row + 12))[0], 'text')
    a, b, c, d = struct.unpack_from('<4f', m.d, row + 16)
    x, y = struct.unpack_from('<2f', m.d, label + 32)
    x += distance
    for i, (kind, char) in enumerate(zip(('Value', 'Grey'), chars)):
        m.place(MENU, 0, name + 'Clip', name + kind, char, a * x + c * y, b * x + d * y, depth + i)


def options(m):
    """The Options screen with the GRAPHICS entry."""
    add_row(m, 5, 'GRAPHICS', 'load', 'graphics', 0, 37, 2)
    slot = slot_of(m, ('init', CLASS))
    ops = m.script(slot)
    k, new, menu = pooled(m, ops), Labels(), SCREEN + '.mScreen.menu'
    start, end = function_at(ops, k, 'initGUI')
    demo = ops.index((0xAF, k('extern')), start, end) - 1       # the shipped code for the demo comes last
    ops[demo:demo] = (call('Options.GfxSave') +     # a change made right before leaving the page is ready now
                      call(menu + '.graphicsButton.setOnInput', get('INPUTCODE.CROSS'),
                           new.func(open_page(menu, 'graphicsButton', 'graphics'))))
    m.set_script(slot, ops)


def page_scripts(page, number_, cls, rows):
    """The functions of a page's class that differ from the Options screen's: {name: (parameters, body)}."""
    new, menu, state = Labels(), cls + '.mScreen.menu', cls + '.mState'
    this = cls + '.mThis.'
    show = put(state, value_of('Options.GfxState', number(number_)))
    init = [op for setter, handler in (('gSM.setOnExitScreen', 'onScreenExit'),
                                       ('gEH.setLocalEventHandler', 'localEventHandler'),
                                       ('gEH.setLocalSoundEventHandler', 'localSoundEventHandler'))
            for op in call(setter, get(this + handler))]
    for i, label in enumerate(rows):
        button = '%s.row%dButton' % (menu, i)
        shown = '%s.row%d' % (menu, i)
        value, grey = get('%s.t%d' % (state, i)), get('%s.d%d' % (state, i))
        enabled, no = value_of(button + '.isEnabled'), [(0x12, ())]
        show += new.when(grey, put(shown + 'Grey.text', value) + put(shown + 'Value.text', text('')) +
                         new.when(enabled, call(button + '.disable')))
        show += new.when(grey + no, put(shown + 'Value.text', value) + put(shown + 'Grey.text', text('')) +
                         new.when(enabled + no, call(button + '.enable')))
        if label == 'EFFECTS':
            init += call(button + '.setOnInput', get('INPUTCODE.CROSS'),
                         new.func(open_page(menu, 'row%dButton' % i, 'effects')))
            continue
        for how, key in enumerate(('LEFT', 'RIGHT', 'CROSS')):
            step = call('Options.GfxStep', number(number_), number(i), number(how)) + call(this + 'show')
            init += call(button + '.setOnInput', get('INPUTCODE.' + key),
                         new.func((play_sound(1) if key == 'CROSS' else []) + step))
    # The renderer takes a change a few frames later, or refuses it: until then the rows are read again each frame.
    show += put(menu + '.onEnterFrame', [(0x75, ())])
    show += new.when(get(state + '.w'), put(menu + '.onEnterFrame', get(this + 'show')))
    init = put(cls + '.mThis.show', new.func(show)) + init + put(menu + '.onEnterFrame', get(this + 'show'))
    back = (play_sound(6) + call('Options.GfxSave') + put(menu + '.onEnterFrame', [(0x75, ())]) +
            call('gTransMan.goBackScreen', transition(PARENT[page], True)))
    keys = new.when(key_is('TRIANGLE'), back)
    keys += new.when(key_is('TRIANGLE') + [(0x12, ())], call('gFM.handleDefaultInputs', get('keyCode')))
    sounds = [op for key in ('UP', 'DOWN', 'LEFT', 'RIGHT')
              for op in new.when(key_is(key), call('gEH.handleDefaultSoundEvent', get('keyCode'), get('controllerId')))]
    both = ('keyCode', 'controllerId')
    return {'initGUI': ((), init), 'localEventHandler': (both, keys), 'localSoundEventHandler': (both, sounds)}


def make_page(m, page):
    """Turns the Options screen into one of the pages."""
    number_, cls, title, down, right, rows = PAGES[page]
    m.rename(SCREEN, cls)

    frame = m.frames(MENU)[0]
    shipped = m.items(frame)
    values = add_text(m, BLACK, ''), add_text(m, GREY, '')
    like = 'game'
    for i, label in enumerate(rows):
        add_row(m, i, label, like, 'row%d' % i, 0, down if i else 0, 2 + 2 * i)
        add_values(m, 'row%d' % i, values, right, 60 + 2 * i)
        like = 'row%d' % i
    m.set_items(frame, [it for it in m.items(frame) if it not in shipped])

    slot = next(s for w, s in m.scripts() if w[:2] == ('event', TITLE))
    ops = m.script(slot)
    ops[ops.index((0xA2, pooled(m, ops)('mTitleString'))) + 1] = (0xA1, title)
    m.set_script(slot, ops)

    slot = slot_of(m, ('init', CLASS))
    ops = m.script(slot)
    k = pooled(m, ops)
    for name, (params, body) in page_scripts(page, number_, cls, rows).items():
        start, end = function_at(ops, k, name)
        ops[start:end] = [(0x9B, ('', params, ops[end][:-1])), *body]
    m.set_script(slot, ops)


def make(viv):
    """{member: data} for the three screens."""
    big = dict(big_read(viv)).get(DIR + SCREEN + '.big')
    if big is None:
        raise ValueError('%s has no %s.big' % (VIV, SCREEN))
    parts = dict(big_read(big))
    apt, const = parts.get(SCREEN + '.apt', b''), parts.get(SCREEN + '.const', b'')
    if hashlib.sha256(apt + const).hexdigest() != SHA256:
        raise ValueError('the Options screen (%s.big) is not the one this was written for' % SCREEN)
    out = {}
    for name in (SCREEN, *PAGES):
        m = Movie(refpack_unpack(apt), refpack_unpack(const))
        if name == SCREEN:
            options(m)
        else:
            make_page(m, name)
        m.check()
        new = dict(zip((SCREEN + '.apt', SCREEN + '.const'), map(refpack_pack, m.save())))
        # Inside a screen's archive the files have the screen's name.
        out[DIR + name + '.big'] = big_write([(n.replace(SCREEN, name), new.get(n, d)) for n, d in parts.items()])
    return out


def main():
    if len(sys.argv) != 3:
        sys.exit(__doc__)
    game, mods = sys.argv[1:]
    out = os.path.join(mods, 'graphics-menu')
    # Made next to the old one and swapped in whole; on any failure no mod is left (a stale one would serve screens
    # made from other game files).
    new, old = out + '.new', out + '.old'
    for d in (new, old):
        shutil.rmtree(d, ignore_errors=True)
    try:
        with open(os.path.join(game, VIV), 'rb') as f:
            screens = make(f.read())
        for member, data in screens.items():
            path = os.path.join(new, VIV + '@' + member)
            os.makedirs(os.path.dirname(path), exist_ok=True)
            with open(path, 'wb') as f:
                f.write(data)
        with open(os.path.join(new, 'mod.txt'), 'w') as f:
            f.write('Graphics settings in the Options menu\n'
                    'Options > GRAPHICS changes the port\'s graphics settings in the game. Made from your game files.\n')
    except BaseException as e:
        shutil.rmtree(new, ignore_errors=True)
        shutil.rmtree(out, ignore_errors=True)
        sys.exit('graphics-menu not made, and any old one removed: %s: %s' % (type(e).__name__, e))
    if os.path.exists(out):
        os.rename(out, old)
    os.rename(new, out)
    shutil.rmtree(old, ignore_errors=True)
    print('wrote %s; turn it on in the launcher\'s Asset mods list' % out)


if __name__ == '__main__':
    main()
