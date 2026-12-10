"""tools/graphics_menu_mod.py: a game it does not know leaves no mod; with the game's files (game/) the mod holds the
patched Options screen and the two pages, each one a movie the game's loader can take."""
import os
import shutil
import subprocess
import sys
import tempfile

ROOT = os.path.join(os.path.dirname(__file__), '..')
sys.path.insert(0, os.path.join(ROOT, 'tools'))
import apt

VIV = 'data/fe/screens/screens.viv'
DIR = 'data/fe/screens/ssx/fe/options/'
fails = 0


def check(ok, what):
    global fails
    if not ok:
        print('FAIL', what)
        fails += 1


def run(game, mods):
    return subprocess.run([sys.executable, os.path.join(ROOT, 'tools', 'graphics_menu_mod.py'), game, mods],
                          capture_output=True, text=True)


def refused(what, why, members):
    """A game folder with these screens is refused, says why, and an older mod is gone."""
    with tempfile.TemporaryDirectory() as tmp:
        game, mods = os.path.join(tmp, 'game'), os.path.join(tmp, 'mods')
        os.makedirs(os.path.join(game, os.path.dirname(VIV)))
        if members is not None:
            with open(os.path.join(game, VIV), 'wb') as f:
                f.write(apt.big_write(members))
        os.makedirs(os.path.join(mods, 'graphics-menu'))
        open(os.path.join(mods, 'graphics-menu', 'mod.txt'), 'w').close()
        r = run(game, mods)
        check(r.returncode != 0, what + ': the run fails')
        check(why in r.stderr and 'Traceback' not in r.stderr, '%s: says why (%s)' % (what, r.stderr))
        check(os.listdir(mods) == [], '%s: no mod is left (%s)' % (what, os.listdir(mods)))


def files(mods):
    top = os.path.join(mods, 'graphics-menu')
    return {os.path.relpath(os.path.join(d, n), top): open(os.path.join(d, n), 'rb').read()
            for d, _, names in os.walk(top) for n in names}


def movie(big, stem):
    f = dict(apt.big_read(big))
    return apt.Movie(apt.refpack_unpack(f[stem + '.apt']), apt.refpack_unpack(f[stem + '.const']))


def strings(m, script):
    """The texts a script holds in its own instructions."""
    return [a for op, a in (o for o in m.script(script) if not isinstance(o, str)) if op in (0xA1, 0xA6)]


def buttons(m):
    """{tab index: button} in the order they are placed."""
    out = {}
    for where, slot in m.scripts():
        if where[0] == 'event' and where[3] and where[3].endswith('Button'):
            ops = m.script(slot)
            i = ops.index((0xA1, 'm_tabIndex'))
            op, arg = ops[i + 1]
            out[{0x72: 0, 0x5A: 1}.get(op, arg)] = where[3]
    return out


def labels(m):
    """Every text the movie shows."""
    return {m.string(m.u32(c + 52)) for c in m.chars() if c and m.u32(c) == 2}


refused('no archive', 'screens.viv', None)
refused('no Options screen', 'optionsmenu.big', [('data/x.big', b'x')])

viv = os.path.join(ROOT, 'game', VIV)
if os.path.exists(viv):
    big = dict(apt.big_read(open(viv, 'rb').read()))[DIR + 'optionsmenu.big']
    parts = dict(apt.big_read(big))
    code = bytearray(apt.refpack_unpack(parts['optionsmenu.apt']))
    code[-1] ^= 1
    changed = [(n, apt.refpack_pack(bytes(code)) if n == 'optionsmenu.apt' else d) for n, d in parts.items()]
    refused('one byte of the screen changed', 'not the one', [(DIR + 'optionsmenu.big', apt.big_write(changed))])

    with tempfile.TemporaryDirectory() as tmp:
        made = []
        for mods in (os.path.join(tmp, 'a'), os.path.join(tmp, 'b')):
            r = run(os.path.join(ROOT, 'game'), mods)
            check(r.returncode == 0, 'the mod is made: %s' % r.stderr)
            check(os.listdir(mods) == ['graphics-menu'], 'nothing else is left: %s' % os.listdir(mods))
            made.append(files(mods))
        check(made[0] == made[1], 'two runs give the same bytes')
        names = {VIV + '|' + DIR + s + '.big': s for s in ('optionsmenu', 'graphics', 'effects')}
        check(set(made[0]) == {'mod.txt', *names}, 'the files of the mod: %s' % list(made[0]))
        m = {stem: movie(made[0][path], stem) for path, stem in names.items()}

    for stem, rows in (('optionsmenu', 6), ('graphics', 7), ('effects', 5)):
        m[stem].check()
        check(sorted(buttons(m[stem])) == list(range(rows)), '%s: %d buttons, each with its own place in the list: %s'
              % (stem, rows, buttons(m[stem])))
    check('GRAPHICS' in labels(m['optionsmenu']), 'Options has the new entry')
    check({'RESOLUTION', 'ASPECT RATIO', 'FULLSCREEN', 'HUD AT EDGES', 'ANTI-ALIASING', 'TEXTURE FILTER',
           'EFFECTS'} <= labels(m['graphics']), 'the rows of Graphics')
    check({'CRT', 'INK & COLOR', 'COLOR', 'SHARPEN', 'LINES'} <= labels(m['effects']), 'the rows of Effects')
    for stem, rows in (('graphics', 7), ('effects', 5)):
        # The game makes a row's texts again when its look changes: a value in there would be lost.
        names = {m[stem].string(m[stem].u32(it + 52)) for it in m[stem].items(m[stem].frames(151)[0])}
        check({'row%d%s' % (i, v) for i in range(rows) for v in ('Value', 'Grey')} <= names,
              stem + ': the values are outside the rows')
        # Two open screens with one class name would delete each other's scripts.
        check('optionsmenu' not in apt.const_names(m[stem].save()[1]), stem + ': has its own class name')

    # What the shipped screen does stays: every script of it is there, but for the two that make room for the entry.
    old, new = movie(big, 'optionsmenu'), m['optionsmenu']
    same = {w for w, s in old.scripts()} & {w for w, s in new.scripts()}
    check(same == {w for w, s in old.scripts()}, 'Options keeps its own scripts')
    before, after = dict(old.scripts()), dict(new.scripts())
    check([w for w in before if old.script(before[w]) != new.script(after[w])] == [('init', 195)],
          'only the screen\'s class changes')
else:
    print('no game/%s: the pages are not checked' % VIV)

print('graphics_menu_mod_test:', 'FAIL' if fails else 'ok')
sys.exit(1 if fails else 0)
