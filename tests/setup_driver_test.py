"""tools/release/setup_in_container.sh: the setup driver, with a stub podman that runs the image's commands on
this machine (stub cmake/ninja, a fake toolkit Python) and a made-up XBE. No game data, no network."""
import fcntl
import hashlib
import json
import os
import shutil
import struct
import subprocess
import sys
import tempfile

REPO = os.path.normpath(os.path.join(os.path.dirname(os.path.abspath(__file__)), '..'))
IMG = 'registry.gitlab.steamos.cloud/steamrt/sniper/sdk:latest'
fails = 0
roots = []  # temp folders, removed at the end even when a test raised


def check(ok, what):
    global fails
    if not ok:
        print('FAIL', what)
        fails += 1


PODMAN_STUB = r'''#!PY
import json, os, shutil, subprocess, sys
here = os.path.dirname(os.path.realpath(__file__))
a = sys.argv[1:]
with open(os.path.join(here, 'podman.log'), 'a') as f:
    f.write(json.dumps(a) + '\n')
state = os.path.join(here, 'pulled')
if a[:2] == ['image', 'exists']:
    sys.exit(0 if os.path.exists(state) else 1)
if a[:1] == ['pull']:
    rc = int(os.environ.get('STUB_PULL_RC', '0'))
    if rc == 0:
        open(state, 'w').close()
        print('Copying blob sha256:0123')
    sys.exit(rc)
if a[:1] == ['run'] and os.environ.get('STUB_INIT_ERR'):
    sys.exit('Error: initializing source docker://x: reading manifest: unauthorized')  # not about the init helper
if a[:1] == ['run'] and os.environ.get('STUB_LINGER'):
    # a child that outlives the container's podman (conmon does), with every descriptor podman had
    p = subprocess.Popen(['sleep', '30'], close_fds=False, start_new_session=True,
                         stdout=subprocess.DEVNULL, stderr=subprocess.DEVNULL)
    open(os.path.join(here, 'lingering'), 'a').write('%d\n' % p.pid)
if a[:1] == ['run'] and '--init' in a and os.environ.get('STUB_NO_INIT'):
    sys.exit('Error: container create failed: could not find catatonit: no such file or directory')  # podman's words
if a[:1] == ['run']:
    i, cwd, env = 1, None, dict(os.environ)
    while a[i].startswith('-'):
        if a[i] in ('-v', '-w', '-e'):
            if a[i] == '-w':
                cwd = a[i + 1]
            elif a[i] == '-e':
                k, v = a[i + 1].split('=', 1)
                env[k] = v
            i += 2
        else:
            i += 1
    cmd = a[i + 1:]  # after the image
    env['PATH'] = here + os.pathsep + env['PATH']
    if any(c.endswith('collect_libs.sh') for c in cmd):
        # the real one needs the image's /usr/lib/x86_64-linux-gnu
        build, out = os.path.join(cwd, cmd[-2]), cmd[-1]
        os.makedirs(os.path.join(out, 'lib'), exist_ok=True)
        os.makedirs(os.path.join(out, 'bin'), exist_ok=True)
        for b in ('ssxot_recomp', 'launcher'):
            shutil.copy(os.path.join(build, b), os.path.join(out, 'bin', b))
        sys.exit(0)
    sys.exit(subprocess.call(cmd, cwd=cwd, env=env))
sys.exit('stub podman: unexpected ' + ' '.join(a))
'''

NINJA_STUB = r'''#!PY
import os, shutil, sys
here = os.path.dirname(os.path.realpath(__file__))
flag = os.path.join(here, 'fail-ninja-once')
if os.path.exists(flag):
    os.remove(flag)
    print('FAILED: stub')
    sys.exit(1)
d = sys.argv[sys.argv.index('-C') + 1]
os.makedirs(d, exist_ok=True)
for n, b in enumerate(('ssxot_recomp', 'launcher'), 1):
    print('[%d/2] Linking C executable %s' % (n, b))
    shutil.copy('/bin/true', os.path.join(d, b))  # a real ELF, for build_portable's objdump report
'''

CMAKE_STUB = '#!/bin/sh\nexit 0\n'

# The toolkit's .venv python: only the steps regen.sh and setup.sh run, writing what they would.
FAKE_PY = r'''#!PY
import os, sys
a = sys.argv[1:]
if '--json' in a:
    open(a[a.index('--json') + 1], 'w').write('{}')
if '--gen-dir' in a:
    g = a[a.index('--gen-dir') + 1]
    os.makedirs(g, exist_ok=True)
    open(os.path.join(g, 'recomp_funcs.h'), 'w').close()
    open(os.path.join(g, 'recomp_0000.c'), 'w').write('int x;\n')
'''


def write_exe(path, text):
    with open(path, 'w') as f:
        f.write(text.replace('#!PY', '#!' + sys.executable))
    os.chmod(path, 0o755)


def xbe(path, title_id, name):
    """Just enough of an XBE for tools/check_xbe.py: header, certificate, no sections."""
    base, cert = 0x10000, 0x200
    d = bytearray(0x400)
    d[0:4] = b'XBEH'
    struct.pack_into('<I', d, 0x104, base)
    struct.pack_into('<I', d, 0x118, base + cert)
    struct.pack_into('<II', d, 0x11C, 0, base + 0x300)
    struct.pack_into('<I', d, cert + 8, title_id)
    n = name.encode('utf-16-le')
    d[cert + 0xC:cert + 0xC + len(n)] = n
    with open(path, 'wb') as f:
        f.write(d)


class World:
    """A temp folder with a bundle, stubs, a game folder and an install folder, all with spaces and quotes."""

    def __init__(self):
        self.root = tempfile.mkdtemp(prefix="setup driver 'test' ")
        roots.append(self.root)
        j = lambda *p: os.path.join(self.root, *p)
        self.bundle, self.work, self.stubs = j("bundle 'b'"), j("work 'dir'"), j('stub tools')
        self.game, self.install = j("SSX On Tour (USA) 'rip'"), j('Games', "SSX On Tour 'x'")
        repo = os.path.join(self.bundle, 'ssxot-recomp')
        for d in ('scripts', 'tools', 'patches', os.path.join('src', 'vk', 'shaders')):
            shutil.copytree(os.path.join(REPO, d), os.path.join(repo, d),
                            ignore=shutil.ignore_patterns('__pycache__'))
        shutil.copy(os.path.join(REPO, 'keys.example.ini'), repo)
        tk = os.path.join(self.bundle, 'xboxrecomp-ssxot')
        os.makedirs(os.path.join(tk, '.venv', 'bin'))
        write_exe(os.path.join(tk, '.venv', 'bin', 'python'), FAKE_PY)
        patch = open(os.path.join(repo, 'patches', 'xboxrecomp-local.patch'), 'rb').read()
        with open(os.path.join(tk, '.ssxot-toolkit'), 'w') as f:
            f.write('193e299+%s\n' % hashlib.sha256(patch).hexdigest())
        spv = os.path.join(self.bundle, 'spv')
        os.makedirs(spv)
        open(os.path.join(spv, 'a.spv'), 'wb').close()
        with open(os.path.join(spv, 'sources.sha256'), 'w') as f:
            sh = os.path.join(repo, 'src', 'vk', 'shaders')
            for n in sorted(os.listdir(sh)):
                h = hashlib.sha256(open(os.path.join(sh, n), 'rb').read()).hexdigest()
                f.write('%s  src/vk/shaders/%s\n' % (h, n))
        os.makedirs(self.stubs)
        write_exe(os.path.join(self.stubs, 'podman'), PODMAN_STUB)
        write_exe(os.path.join(self.stubs, 'ninja'), NINJA_STUB)
        write_exe(os.path.join(self.stubs, 'cmake'), CMAKE_STUB)
        os.makedirs(os.path.join(self.game, 'data'))
        xbe(os.path.join(self.game, 'default.xbe'), 0x45410082, 'SSX On Tour')
        open(os.path.join(self.game, 'data', 'fe.big'), 'wb').write(b'big')

    def run(self, game=None, **env):
        # free space is checked only where a test asks for it (/tmp may be a small tmpfs)
        e = dict(os.environ, HOME=self.root, SSXOT_BUNDLE=self.bundle, SSXOT_WORK=self.work,
                 PODMAN=os.path.join(self.stubs, 'podman'), SSXOT_MIN_FREE_GB='0',
                 XDG_CONFIG_HOME=os.path.join(self.root, "config 'home'"))
        e.update(env)
        p = subprocess.run(['bash', os.path.join(self.bundle, 'ssxot-recomp', 'tools', 'release',
                                                 'setup_in_container.sh'), game or self.game, self.install],
                           env=e, capture_output=True, text=True, timeout=300)
        lines = p.stdout.splitlines()
        self.steps = [int(l.split()[1]) for l in lines if l.startswith('@@step ')]
        self.errors = [l for l in lines if l.startswith('@@error ')]
        self.out = p.stdout + p.stderr
        return p.returncode, lines

    def pulls(self):
        log = os.path.join(self.stubs, 'podman.log')
        return sum(json.loads(l)[0] == 'pull' for l in open(log)) if os.path.exists(log) else 0

def expect_error(w, rc, words, what):
    check(rc == 1, '%s: exit %d, not 1\n%s' % (what, rc, w.out))
    check(len(w.errors) == 1 and all(x in w.errors[0] for x in words), '%s: %s in %s' % (what, words, w.errors))


def test_no_podman():
    w = World()
    rc, _ = w.run(PODMAN=os.path.join(w.root, 'no such', 'podman'))
    expect_error(w, rc, ['apt', 'dnf', 'pacman', 'podman'], 'no podman')
    check(not os.path.exists(w.install), 'no podman: install folder made')
    left = os.listdir(w.work) if os.path.exists(w.work) else []
    check(sorted(left) in ([], ['lock'], ['lock', 'setup.log']), 'no podman: work folder holds %s' % left)


def test_low_disk():
    w = World()
    rc, _ = w.run(SSXOT_MIN_FREE_GB='999999')
    expect_error(w, rc, ['GB free', '999999 GB needed'], 'low disk')


def test_wrong_game():
    w = World()
    xbe(os.path.join(w.game, 'default.xbe'), 0x4D530004, 'Halo')
    rc, _ = w.run()
    expect_error(w, rc, ['this is Halo (title 4D530004), not SSX On Tour'], 'wrong game')


def test_not_xbox_iso():
    w = World()
    iso = os.path.join(w.root, "not a disc 'x'.iso")
    open(iso, 'wb').write(b'\x5a' * 0x40000)
    rc, _ = w.run(game=iso)
    expect_error(w, rc, ['not an Xbox disc image'], 'not xbox iso')


def test_pull_fails():
    w = World()
    rc, _ = w.run(STUB_PULL_RC='125')
    expect_error(w, rc, ['could not be downloaded', 'internet connection'], 'pull fails')


def test_happy_path():
    w = World()
    open(os.path.join(w.bundle, 'VERSION'), 'w').write('1.2.3\n')
    # a game folder from an earlier build holds regen's output: it must not be written through a link
    open(os.path.join(w.game, 'default_analysis.json'), 'w').write('orig')
    rc, lines = w.run()
    check(rc == 0, 'happy: exit %d\n%s' % (rc, w.out))
    check(w.steps == list(range(1, 10)), 'happy: steps %s' % w.steps)
    check(lines and lines[-1] == '@@done ' + w.install, 'happy: last line %r' % (lines[-1:],))
    check(any(l.startswith('@@progress ') for l in lines), 'happy: no progress')
    sv = os.path.join(w.install, 'bin', 'setup-version')
    check(os.path.isfile(sv) and open(sv).read() == '1.2.3\n', 'happy: setup-version')
    check(os.path.isfile(os.path.join(w.install, 'Play SSX On Tour.sh')), 'happy: no play script')
    check(open(os.path.join(w.install, 'game', 'data', 'fe.big'), 'rb').read() == b'big', 'happy: game data')
    check(not os.path.exists(w.install + '.new') and not os.path.exists(w.install + '.old'), 'happy: .new/.old left')
    wg = os.path.join(w.work, 'src', 'ssxot-recomp', 'game')
    check(not os.path.islink(os.path.join(wg, 'default.xbe')), 'happy: default.xbe is a link')
    check(sorted(os.listdir(w.game)) == ['data', 'default.xbe', 'default_analysis.json'],
          'happy: wrote into the game folder')
    check(open(os.path.join(w.game, 'default_analysis.json')).read() == 'orig', 'happy: analysis written through')
    check(os.path.isfile(os.path.join(w.work, 'setup.log')), 'happy: no setup.log')


def test_resume():
    w = World()
    open(os.path.join(w.stubs, 'fail-ninja-once'), 'w').close()
    rc, _ = w.run()
    expect_error(w, rc, ['Building the game failed'], 'resume, first run')
    check(w.steps == list(range(1, 8)), 'resume: first run steps %s' % w.steps)
    rc, _ = w.run()
    check(rc == 0, 'resume: second run exit %d\n%s' % (rc, w.out))
    # step 1's checks always run; the finished steps 2-6 do not
    check(w.steps == [1, 7, 8, 9], 'resume: second run steps %s' % w.steps)
    check(w.pulls() == 1, 'resume: %d pulls' % w.pulls())


def test_update_keeps_settings():
    w = World()
    os.makedirs(os.path.join(w.install, 'bin'))
    os.makedirs(os.path.join(w.install, 'mods', "my pack 'hd'"))
    os.makedirs(os.path.join(w.install, 'texdump'))
    open(os.path.join(w.install, 'Play SSX On Tour.sh'), 'w').write('old\n')
    open(os.path.join(w.install, 'bin', 'launcher.ini'), 'w').write('width=1280\ngame_dir=/x\n')
    open(os.path.join(w.install, 'mods', 'load-order.txt'), 'w').write("my pack 'hd'\n")
    open(os.path.join(w.install, 'texdump', 'a.bmp'), 'w').write('t')
    rc, _ = w.run()
    check(rc == 0, 'update: exit %d\n%s' % (rc, w.out))
    rd = lambda *p: open(os.path.join(w.install, *p)).read()
    check(rd('bin', 'launcher.ini') == 'width=1280\ngame_dir=/x\n', 'update: launcher.ini changed')
    check(rd('mods', 'load-order.txt') == "my pack 'hd'\n", 'update: load-order.txt changed')
    check(rd('texdump', 'a.bmp') == 't', 'update: texdump lost')
    check(os.path.isdir(os.path.join(w.install, 'mods', "my pack 'hd'")), 'update: own mod lost')
    check(rd('Play SSX On Tour.sh') != 'old\n', 'update: play script not replaced')


def test_interrupted_swap():
    # stopped between the two renames: only the old folder is left
    w = World()
    os.makedirs(w.work)
    open(os.path.join(w.work, 'swap-target'), 'w').write(w.install + '\n')
    os.makedirs(os.path.join(w.install + '.old', 'bin'))
    open(os.path.join(w.install + '.old', 'Play SSX On Tour.sh'), 'w').write('old\n')
    open(os.path.join(w.install + '.old', 'bin', 'launcher.ini'), 'w').write('width=640\n')
    rc, _ = w.run()
    check(rc == 0, 'swap, old only: exit %d\n%s' % (rc, w.out))
    check(open(os.path.join(w.install, 'bin', 'launcher.ini')).read() == 'width=640\n', 'swap, old only: settings lost')
    check(not os.path.exists(w.install + '.old'), 'swap, old only: .old left')
    # stopped after the swap, before the player's files moved over
    open(os.path.join(w.work, 'swap-target'), 'w').write(w.install + '\n')
    os.makedirs(os.path.join(w.install + '.old', 'texdump'))
    open(os.path.join(w.install + '.old', 'texdump', 'a.bmp'), 'w').write('t')
    rc, _ = w.run()
    check(rc == 0, 'swap, both: exit %d\n%s' % (rc, w.out))
    p = os.path.join(w.install, 'texdump', 'a.bmp')
    check(os.path.isfile(p) and open(p).read() == 't', 'swap, both: texdump lost')
    check(not os.path.exists(w.install + '.old'), 'swap, both: .old left')


def test_foreign_old_and_new():
    # a folder the player made with the name of ours, with no swap marker: refused, left alone
    for suffix in ('.old', '.new'):
        w = World()
        os.makedirs(w.install + suffix)
        open(os.path.join(w.install + suffix, 'mine.txt'), 'w').write('keep')
        rc, _ = w.run()
        expect_error(w, rc, [suffix, 'rename or remove it'], 'foreign ' + suffix)
        check(open(os.path.join(w.install + suffix, 'mine.txt')).read() == 'keep', 'foreign %s: touched' % suffix)
        check(not os.path.exists(w.install), 'foreign %s: install written' % suffix)


def test_swap_marker_of_another_install():
    w = World()
    os.makedirs(w.work)
    open(os.path.join(w.work, 'swap-target'), 'w').write('/somewhere/else\n')
    os.makedirs(w.install + '.old')
    rc, _ = w.run()
    expect_error(w, rc, ['.old', 'rename or remove it'], 'marker of another install')
    check(os.path.isdir(w.install + '.old'), 'marker of another install: .old removed')


def test_final_mv_fails_old_is_restored():
    w = World()
    assert w.run()[0] == 0
    open(os.path.join(w.install, 'bin', 'launcher.ini'), 'w').write('width=640\n')
    bad = os.path.join(w.root, 'bad mv')
    os.makedirs(bad)
    write_exe(os.path.join(bad, 'mv'), '#!/bin/sh\n'
              'case "$1" in *.new) echo "mv: stub failure" >&2; exit 1;; esac\nexec /bin/mv "$@"\n')
    rc, _ = w.run(PATH=bad + os.pathsep + os.environ['PATH'])
    expect_error(w, rc, ['Installing the game failed'], 'final mv')
    check(os.path.isfile(os.path.join(w.install, 'Play SSX On Tour.sh')), 'final mv: old game not put back')
    check(open(os.path.join(w.install, 'bin', 'launcher.ini')).read() == 'width=640\n', 'final mv: settings lost')
    check(not os.path.exists(w.install + '.old'), 'final mv: .old left')
    check('stub failure' in open(os.path.join(w.work, 'setup.log')).read(), 'final mv: stderr not in setup.log')


def test_stderr_in_log():
    w = World()
    os.makedirs(os.path.join(w.bundle, 'ssxot-recomp', 'unreadable'))
    p = os.path.join(w.bundle, 'ssxot-recomp', 'unreadable', 'f')
    open(p, 'w').write('x')
    os.chmod(p, 0)
    rc, _ = w.run()
    check(rc == 1 and 'Permission denied' in open(os.path.join(w.work, 'setup.log')).read(),
          'stderr in log: rc %d\n%s' % (rc, w.out))


def test_concurrent_run():
    w = World()
    os.makedirs(w.work)
    with open(os.path.join(w.work, 'lock'), 'w') as f:
        fcntl.flock(f, fcntl.LOCK_EX)
        rc, _ = w.run()
    expect_error(w, rc, ['already running'], 'concurrent')
    check(w.run()[0] == 0, 'concurrent: no run after the lock was released')


def test_install_folder_not_ours():
    w = World()
    os.makedirs(w.install)
    open(os.path.join(w.install, 'notes.txt'), 'w').write('mine')
    rc, _ = w.run()
    expect_error(w, rc, ['already holds other files'], 'not ours')
    check(open(os.path.join(w.install, 'notes.txt')).read() == 'mine', 'not ours: file touched')
    w2 = World()
    os.makedirs(os.path.dirname(w2.install))
    open(w2.install, 'w').write('a file')
    rc, _ = w2.run()
    expect_error(w2, rc, ['already holds other files'], 'install path is a file')
    check(open(w2.install).read() == 'a file', 'install path is a file: touched')


def test_containers_have_init():
    # Stopping the setup kills podman, not the container (conmon lives on): with --init the container's
    # main process gets the forwarded TERM and the container ends; bash as PID 1 would ignore it.
    w = World()
    rc, _ = w.run()
    check(rc == 0, 'init: exit %d\n%s' % (rc, w.out))
    runs = [a for a in map(json.loads, open(os.path.join(w.stubs, 'podman.log'))) if a[0] == 'run']
    check(len(runs) >= 4 and all('--init' in a[:a.index(IMG)] for a in runs), 'init: runs %s' % runs)


def test_no_init_helper():
    # podman --init needs catatonit on the machine: say so, once the image is there (never pull early).
    w = World()
    rc, _ = w.run(STUB_NO_INIT='1')
    expect_error(w, rc, ['catatonit', 'package'], 'no init, image pulled by this run')
    check(w.steps == [1, 2, 3, 4, 5], 'no init, after the pull: steps %s' % w.steps)
    check(w.pulls() == 1, 'no init: %d pulls' % w.pulls())
    w2 = World()
    open(os.path.join(w2.stubs, 'pulled'), 'w').close()
    rc, _ = w2.run(STUB_NO_INIT='1')
    expect_error(w2, rc, ['catatonit', 'package'], 'no init, image already there')
    check(w2.steps == [1], 'no init, image there: steps %s' % w2.steps)


def test_init_error_not_about_init():
    # podman's own "initializing" words are not the init helper: the generic message, with podman's line
    w = World()
    open(os.path.join(w.stubs, 'pulled'), 'w').close()
    rc, _ = w.run(STUB_INIT_ERR='1')
    expect_error(w, rc, ['Podman could not start the build tools', 'initializing source'], 'init error, other cause')
    check(not any('catatonit' in e for e in w.errors), 'init error, other cause: blamed catatonit: %s' % w.errors)


def test_lock_not_held_by_children():
    # a child podman leaves behind (conmon, a container) must not keep the next setup out
    w = World()
    try:
        rc, _ = w.run(STUB_LINGER='1')
        check(rc == 0, 'linger: exit %d\n%s' % (rc, w.out))
        with open(os.path.join(w.work, 'lock'), 'w') as f:
            try:
                fcntl.flock(f, fcntl.LOCK_EX | fcntl.LOCK_NB)
            except OSError:
                check(False, 'linger: the lock is still held after the setup ended')
    finally:
        for pid in open(os.path.join(w.stubs, 'lingering')).read().split():
            try:
                os.kill(int(pid), 9)
            except OSError:
                pass


def test_remembers_install_folder():
    # the AppImage opens an install outside the default folder from ${XDG_CONFIG_HOME:-~/.config}/ssxot-setup/install-path
    w = World()
    conf = os.path.join(w.root, "config 'home'", 'ssxot-setup', 'install-path')
    rc, _ = w.run(STUB_PULL_RC='125')
    check(rc == 1 and not os.path.exists(conf), 'remember: written by a failed setup')
    rc, _ = w.run()
    check(rc == 0, 'remember: exit %d\n%s' % (rc, w.out))
    check(os.path.isfile(conf) and open(conf).read() == w.install + '\n', 'remember: %r' %
          (open(conf).read() if os.path.isfile(conf) else None))
    # no XDG_CONFIG_HOME: ~/.config
    w2 = World()
    rc, _ = w2.run(XDG_CONFIG_HOME='')
    conf = os.path.join(w2.root, '.config', 'ssxot-setup', 'install-path')
    check(rc == 0 and os.path.isfile(conf) and open(conf).read() == w2.install + '\n', 'remember, ~/.config: rc %d' % rc)


def test_remembers_game_files():
    # the setup page fills "Game files" in from ${XDG_CONFIG_HOME:-~/.config}/ssxot-setup/game-path
    w = World()
    conf = os.path.join(w.root, "config 'home'", 'ssxot-setup', 'game-path')
    xbe(os.path.join(w.game, 'default.xbe'), 0x12345678, 'Another game')
    rc, _ = w.run()
    check(rc == 1 and not os.path.exists(conf), 'game path: written for the wrong game')
    w = World()
    conf = os.path.join(w.root, "config 'home'", 'ssxot-setup', 'game-path')
    rc, _ = w.run(STUB_PULL_RC='125')  # stopped after the check, before the long steps
    check(rc == 1 and os.path.isfile(conf) and open(conf).read() == os.path.realpath(w.game) + '\n',
          'game path: %r' % (open(conf).read() if os.path.isfile(conf) else None))
    # a config folder that cannot be written does not stop the setup
    w2 = World()
    blocker = os.path.join(w2.root, 'a file')
    open(blocker, 'w').close()
    rc, _ = w2.run(XDG_CONFIG_HOME=blocker)
    check(rc == 0, 'game path, no config folder: exit %d\n%s' % (rc, w2.out))


if __name__ == '__main__':
    for name, f in list(globals().items()):
        if name.startswith('test_'):
            try:
                f()
            except Exception as e:
                check(False, '%s raised %r' % (name, e))
    for r in roots:
        shutil.rmtree(r, ignore_errors=True)
    print('FAILED' if fails else 'OK', '(%d failures)' % fails)
    sys.exit(1 if fails else 0)
