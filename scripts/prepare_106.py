"""Everything between "the EBOOT of the 1.06 update is decrypted" and "port\\build.bat configure", in one command.

    python scripts/prepare_106.py [--check] [--from ppu|hooks|spu|libsre|menus]

--check only says what is there and what is missing. The steps (about five minutes):
  ppu      lift_title.py BCES00484_106      the game's PowerPC code           -> work/BCES00484_106/recomp
  hooks    func_hooks.py                    the port's entry hooks in it (without them the exe does not link)
  spu      lift_spu_106.py                  all the SPU code                  -> port/spu
  libsre   lift_libsre.py                   the firmware's SPURS library      -> work/firmware/libsre
  menus    psarc_patch.py --v106            the port's menus, and the two distance-quality lists -> port/psarc_patches_106*.bin

Where the files are read: BUILDING.md at the root of the repository, port/local_paths.bat.
What this writes is the game's and the firmware's code, translated: it stays on your PC.
"""
import argparse, hashlib, os, subprocess, sys, time

HERE = os.path.dirname(os.path.abspath(__file__))
sys.path.insert(0, HERE)
import local_paths

ROOT = local_paths.ROOT
TITLE = 'BCES00484_106'
ELF = os.path.join(ROOT, 'game', TITLE, 'EBOOT.elf')
ELF_SHA1 = '2904f10d9b0a721a39c425338fedc0e4cb96cc42'
PRX = os.path.join(ROOT, 'game', 'firmware', 'libsre.prx')
TOOLKIT = os.path.normpath(os.path.join(ROOT, '..', 'ps3recomp'))
STEPS = ['ppu', 'hooks', 'spu', 'libsre', 'menus']


def py(name, *args):
    env = dict(os.environ, MS_TITLE=TITLE, PYTHONIOENCODING='utf-8')
    if subprocess.run([sys.executable, os.path.join(HERE, name)] + list(args), cwd=ROOT, env=env).returncode:
        sys.exit('stopped at %s' % name)


def menus():
    edits = ['--edits', os.path.join(ROOT, 'port', 'psarc_edits_106.json')]
    py('psarc_patch.py', '--v106', *edits)
    for q in ('max', 'min'):
        py('psarc_patch.py', '--v106', *edits, '--edits', os.path.join(ROOT, 'port', 'psarc_quality_%s.json' % q),
           '--out', os.path.join(ROOT, 'port', 'psarc_patches_106_q%s.bin' % q))


RUN = {'ppu': lambda: py('lift_title.py', TITLE), 'hooks': lambda: py('func_hooks.py'), 'spu': lambda: py('lift_spu_106.py'),
       'libsre': lambda: py('lift_libsre.py'), 'menus': menus}


def check():
    """(ok, needed, what, how to get it) for every input."""
    def magic(p, m):
        try:
            return open(p, 'rb').read(len(m)) == m
        except OSError:
            return False
    crfuse = os.path.join(TOOLKIT, 'tools', 'ppu_crfuse.py')          # one of toolkit/new_files
    try:
        patched = os.path.exists(crfuse) and 'ppu_crfuse' in open(os.path.join(TOOLKIT, 'tools', 'ppu_lifter.py'),
                                                                  encoding='utf-8').read()
    except OSError:
        patched = False
    psarc = os.path.join(local_paths.game_dir(), 'PS3_GAME', 'USRDIR', 'ms3.psarc')
    upd = local_paths.update_dir()
    flash = local_paths.get('PS3_DEV_FLASH', os.path.join(ROOT, '..', 'tools', 'rpcs3', 'dev_flash'))
    yield patched, True, 'the patched toolkit: ' + TOOLKIT, 'ps3recomp at the commit of toolkit/BASE.txt + the diff + new_files'
    yield magic(ELF, b'\x7fELF'), True, ELF, 'rpcs3 --decrypt on the EBOOT.BIN of the installed 1.06 update'
    yield magic(PRX, b'\x7fELF'), True, PRX, 'rpcs3 --decrypt on dev_flash/sys/external/libsre.sprx'
    yield os.path.exists(psarc), True, psarc, 'PS3_VFS_ROOT in port/local_paths.bat: the folder that holds PS3_GAME'
    yield (all(os.path.exists(os.path.join(upd, 'ms3patchv010%d.psarc' % k)) for k in range(1, 7)), True,
           os.path.join(upd, 'ms3patchv0101..0106.psarc'), 'MS_UPDATE_DIR in port/local_paths.bat: the installed update')
    yield (os.path.exists(os.path.join(flash, 'sys', 'external', 'flashMP3.pic')), False,
           os.path.join(flash, 'sys', 'external', 'flashMP3.pic'), 'PS3_DEV_FLASH in port/local_paths.bat (music: slow without it)')


def main():
    ap = argparse.ArgumentParser(description=__doc__, formatter_class=argparse.RawDescriptionHelpFormatter)
    ap.add_argument('--check', action='store_true', help='say what is missing, write nothing')
    ap.add_argument('--from', dest='first', choices=STEPS, default=STEPS[0], help='start at this step')
    a = ap.parse_args()
    bad = False
    for ok, needed, what, how in check():
        print('%-8s %s' % ('ok' if ok else 'MISSING' if needed else 'absent', what) + ('' if ok else '\n         -> ' + how))
        bad |= needed and not ok
    if os.path.exists(ELF) and hashlib.sha1(open(ELF, 'rb').read()).hexdigest() != ELF_SHA1:
        print('NOTE     this EBOOT.elf is not the one the port was made with (SHA-1 %s): another region or version has other\n'
              '         addresses and will not work' % ELF_SHA1)
    if bad:
        sys.exit('something needed is missing (above)')
    if a.check:
        return
    for s in STEPS[STEPS.index(a.first):]:
        t = time.time()
        print('\n==== %s' % s, flush=True)
        RUN[s]()
        print('==== %s: %.0f s' % (s, time.time() - t), flush=True)
    print('\nReady: port\\build.bat configure   (the first build takes about twenty minutes)')


if __name__ == '__main__':
    main()
