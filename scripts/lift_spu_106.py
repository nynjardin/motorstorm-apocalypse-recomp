"""Make port/spu/ (everything the SPUs run) of the 1.06 build from the decrypted EBOOT alone.

    python scripts/lift_spu_106.py [--from <step>] [--to <step>]

Inputs : game/BCES00484_106/EBOOT.elf                                (decrypted by you with RPCS3)
         ../tools/rpcs3/dev_flash/sys/external/flashMP3.pic          (your firmware; PS3_DEV_FLASH = another dev_flash.
                                                                      Missing: the MP3 decoder stays interpreted, slower)
         ../ps3recomp                                                (the toolkit with toolkit/'s changes applied)
Outputs: port/spu/spu_*/, pm_wwsjob/, spu_workloads_106.c            the SPU programs
         port/spu/jobmod_*/, jobmods_manifest_106.json, jobmods_register_106.c     the job modules
         port/spu/ms_*/, port/spu_ms_overlays.c                      Multistream's run-time loaded code
Then: port\\build.bat configure, port\\build.bat.

All of it is the game's and the firmware's own code, translated: local only, never to be published.
The steps, in order (each one rewrites what the next one reads; to redo one, redo those behind it: --from):
  images     the 25 SPU programs of the EBOOT + the job manager (raw code), named by the fingerprint of their code: the
             image numbers (1..26) come from the names' order, and the port and the toolkit know some of them by number
  workloads  their translation and registration (tools/build_spu_workloads.py)
  jobmods    first translation of the 49 job modules (tools/lift_jobmods.py), registration file (jobmods_tu_106.py)
  tail       jobmods_seed_tail.py: the two big modules whose tail is only reached through pointers
  codeend    relift_jobmods.py: a module's end of code pushed until it covers all its translated code (KEEP_END: not those)
  merge      relift_jobmods.py --merge: one C function per guest function
  base0      relift_base0.py: the ten relocatable modules, from their real main function
  extend     extend_jobmods.py: the verified regions follow the new ends
  at8000     add_base0_at8000.py: second copy of the relocatable modules, at LS 0x8000
  patches    direct_bie.py, patch_spu_native.py, patch_spu_inttoggle.py, patch_spu_modtab.py, patch_dxtblend_skip.py
  overlays   lift_ms_plugins.py: Multistream's codec banks, put together from SPU programs of the EBOOT
"""
import argparse, glob, json, os, shutil, subprocess, sys, threading, time
from concurrent.futures import ThreadPoolExecutor

HERE = os.path.dirname(os.path.abspath(__file__))
ROOT = os.path.normpath(os.path.join(HERE, '..'))
TOOLS = os.path.normpath(os.path.join(ROOT, '..', 'ps3recomp', 'tools'))
TITLE = 'BCES00484_106'
ELF = os.path.join(ROOT, 'game', TITLE, 'EBOOT.elf')
WORK = os.path.join(ROOT, 'work', TITLE)
IMAGES = os.path.join(WORK, 'spu_images')
RAW = os.path.join(WORK, 'jobmods_raw')
SPU = os.path.join(ROOT, 'port', 'spu')
BUILD = os.path.join(TOOLS, 'build_spu_workloads.py')
STEPS = ['images', 'workloads', 'jobmods', 'tail', 'codeend', 'merge', 'base0', 'extend', 'at8000', 'patches', 'overlays']

# FNV-1a-64 of a program's executable segments (build_spu_workloads.text_fp) -> its name in port/spu. A name's
# twelve digits are the fingerprint it had in the disc's EBOOT; _v106 = its code changed in the update.
NAMES = {
    0x75A36A7D26D798F7: 'spu_4e98340c866a_v106', 0x65B10FAA282B43F1: 'spu_fb6c0695ec74_v106',
    0x49451E0DDD05AF5F: 'spu_8caa5fbf4685_v106', 0x5AE10C8B3B12377E: 'spu_bab337c17d4f_v106',
    0xDA343BBCA2E50EAE: 'spu_c33d377e7cc6_v106', 0x6D30AD4595732254: 'spu_3f69ca9ef76f',
    0xFB930AF2D0726C0B: 'spu_3787637e076e', 0xC9B3274B709C201A: 'spu_d08b1ad818d0',
    0x347A8A31291EE393: 'spu_d569e451ee69', 0xB13B0328D9007D4A: 'spu_d34813d5d185',
    0x5FEFE643DD4FE344: 'spu_3065c6df7ddf', 0x232DC0D8845C58C7: 'spu_d69d5452a8b3',
    0x52660EBC1BDE79E3: 'spu_8b26466476db', 0x875FDE36386CECAB: 'spu_a0e55c1ca748',
    0x3F1E32E9952BF507: 'spu_4d2de6749021', 0x4C5C22C38BA8C7D4: 'spu_1523c2d198b5',
    0x43D67A1022846A4F: 'spu_f3a81afc0eee', 0x9B4F7341693F3CEF: 'spu_0f55d0aeb5cb',
    0x1A73DDC6F368177E: 'spu_57535a11d297', 0xA69C742799B76DDB: 'spu_aef188249220',
    0x5544299D3ADE1D96: 'spu_a82b0d4f6e82', 0x11E0A5AFF61847E0: 'spu_5b6a086a6c22',
    0x74C1DB29A87A5D13: 'spu_266155678116', 0x70293BC7C70122E1: 'spu_8a532d1dfcea',
    0xDD63AC72AC865281: 'spu_9dfc97b31852',
}
# The WWS job manager (Wws_Job): raw SPU code in the EBOOT, no ELF around it.
PM_OFFSET, PM_SIZE, PM_BASE, PM_FP = 0x122B100, 12160, 0xA00, 0xFE229D83A0B8B05D
MERGED_IMAGE = 'spu_3787637e076e'               # the engine's workers: translated with merged chunks
TAIL_MODULES = ['176fe5a90d56', '2ca0393d77ad']      # renderablejob and the other 90 KB module
# Modules kept at the end of code lift_jobmods.py finds: what lies behind it is data the job writes at run time, and a
# verified region that covers it can be refused (the whole module then runs interpreted). The build that has been
# played since 2026-11-28 has these ends.
KEEP_END = ['723f6b85133d', '0d6e25e9b390', 'fbf4641cc972', '47795bb4b9f1', '09c953bc35cc', '1ad83645603d', '5ce6dff80494',
            '20bc927a2259', '79754812c2cf', 'bf711549ed4b', 'eb592eafa694', '28fcf5a09b84', '7321f0ddc2cd', 'c6f4475e0651',
            '135114c81d32']


LOG_LOCK = threading.Lock()


def run(*cmd, cwd=ROOT, quiet=True):
    env = dict(os.environ, MS_TITLE=TITLE, PYTHONIOENCODING='utf-8')
    r = subprocess.run([sys.executable] + list(cmd), cwd=cwd, env=env, text=True, encoding='utf-8', errors='replace',
                       stdout=subprocess.PIPE, stderr=subprocess.STDOUT)
    with LOG_LOCK, open(os.path.join(WORK, 'lift_spu.log'), 'a', encoding='utf-8') as f:
        f.write('\n===== %s\n%s' % (' '.join(cmd), r.stdout))
    if r.returncode:
        sys.exit('%s\nFAILED (exit %d): %s\nfull log: %s' % (r.stdout[-3000:], r.returncode, ' '.join(cmd),
                                                           os.path.join(WORK, 'lift_spu.log')))
    if not quiet:
        print(r.stdout.rstrip())
    return r.stdout


def script(name, *args):
    return run(os.path.join(HERE, name), *args)


def images():
    sys.path.insert(0, TOOLS)
    import build_spu_workloads as B
    from extract_spu_images import find_spu_images
    from wrap_spu_elf import wrap
    elf = open(ELF, 'rb').read()
    os.makedirs(IMAGES, exist_ok=True)
    for f in glob.glob(os.path.join(IMAGES, '*.elf')):
        os.remove(f)
    left = dict(NAMES)
    for off, size in find_spu_images(elf):
        b = elf[off:off + size]
        name = left.pop(B.text_fp(b), None)
        if name is None:
            sys.exit('the SPU program at file offset 0x%X is not one of the 1.06 EBOOT: is this the EBOOT.BIN of the '
                     '1.06 update of BCES00484, decrypted?' % off)
        open(os.path.join(IMAGES, name + '.elf'), 'wb').write(b)
    if left:
        sys.exit('SPU programs not found in the EBOOT: ' + ', '.join(sorted(left.values())))
    pm = wrap(elf[PM_OFFSET:PM_OFFSET + PM_SIZE], base=PM_BASE, entry=PM_BASE)
    if B.text_fp(pm) != PM_FP:
        sys.exit('the job manager is not at file offset 0x%X of this EBOOT' % PM_OFFSET)
    open(os.path.join(IMAGES, 'pm_wwsjob.elf'), 'wb').write(pm)


def lift_image(name):
    """One program, translated from a folder of its own (the tool takes a folder), so that several run at once."""
    one = os.path.join(WORK, 'spu_one', name)
    os.makedirs(one, exist_ok=True)
    elf = os.path.join(one, name + '.elf')
    shutil.copy(os.path.join(IMAGES, name + '.elf'), elf)
    if name == MERGED_IMAGE:                    # build_spu_workloads.py --merge-chunks wants extra entries: the lifter itself
        run(os.path.join(TOOLS, 'spu_lifter.py'), elf, '--auto-functions', elf, '--symbol-prefix', name + '_',
            '-o', os.path.join(SPU, name), '--merge-chunks', cwd=TOOLS)
    else:
        run(BUILD, '--images', one, '--lifted', SPU, '--out', os.path.join(one, 'unused.c'), '--relift', cwd=TOOLS)


def workloads():
    names = [os.path.basename(f)[:-4] for f in glob.glob(os.path.join(IMAGES, '*.elf'))]
    names.sort(key=lambda n: -os.path.getsize(os.path.join(IMAGES, n + '.elf')))
    with ThreadPoolExecutor(max(1, min(6, (os.cpu_count() or 2) // 2))) as ex:
        list(ex.map(lift_image, names))
    # all of them are there: this only writes the registration file (and the include lines)
    run(BUILD, '--images', IMAGES, '--lifted', SPU, '--constructor', '--out', os.path.join(SPU, 'spu_workloads_106.c'), cwd=TOOLS)


def module_keys(skip):
    man = json.load(open(os.path.join(SPU, 'jobmods_manifest_106.json')))
    return ','.join(k for k in (m['name'].split('_')[1] for m in man) if k not in skip)


def jobmods():
    os.makedirs(RAW, exist_ok=True)
    reg = os.path.join(RAW, 'jobmods_register.c')
    run(os.path.join(TOOLS, 'lift_jobmods.py'), '--engine-elf', ELF, '--out', RAW, '--register', reg, cwd=TOOLS)
    man = json.load(open(os.path.join(RAW, 'jobmods_manifest.json')))
    for m in man:
        dst = os.path.join(SPU, m['name'])
        os.makedirs(dst, exist_ok=True)
        for f in ('spu_recomp.c', 'spu_recomp.h'):
            shutil.copy(os.path.join(RAW, m['name'], f), dst)
    shutil.copy(os.path.join(RAW, 'jobmods_manifest.json'), os.path.join(SPU, 'jobmods_manifest_106.json'))
    script('jobmods_tu_106.py', reg)
    if len(man) != 49:
        sys.exit('%d job modules found, 49 expected' % len(man))


def patches():
    for s in ('direct_bie.py', 'patch_spu_native.py', 'patch_spu_inttoggle.py', 'patch_spu_modtab.py', 'patch_dxtblend_skip.py'):
        script(s)


RUN = {
    'images': images, 'workloads': workloads, 'jobmods': jobmods, 'patches': patches,
    'codeend': lambda: script('relift_jobmods.py', '--only', module_keys(TAIL_MODULES + KEEP_END)),
    'merge': lambda: script('relift_jobmods.py', '--merge', '--only', module_keys(TAIL_MODULES)),
    'base0': lambda: script('relift_base0.py'),
    'tail': lambda: script('jobmods_seed_tail.py', '--only', ','.join(TAIL_MODULES)),
    'extend': lambda: script('extend_jobmods.py'),
    'at8000': lambda: script('add_base0_at8000.py'),
    'overlays': lambda: script('lift_ms_plugins.py', '--v106'),
}


def main():
    ap = argparse.ArgumentParser(description=__doc__, formatter_class=argparse.RawDescriptionHelpFormatter)
    ap.add_argument('--from', dest='first', choices=STEPS, default=STEPS[0], help='start at this step')
    ap.add_argument('--to', dest='last', choices=STEPS, default=STEPS[-1], help='stop after this step')
    a = ap.parse_args()
    if not os.path.exists(ELF):
        sys.exit('missing: ' + ELF)
    if not os.path.exists(os.path.join(TOOLS, 'lift_jobmods.py')):
        sys.exit('the toolkit is not beside this repository: ' + TOOLS)
    os.makedirs(WORK, exist_ok=True)
    os.makedirs(SPU, exist_ok=True)
    for s in STEPS[STEPS.index(a.first):STEPS.index(a.last) + 1]:
        t = time.time()
        print('[%s] ...' % s, flush=True)
        RUN[s]()
        print('[%s] ok (%.0f s)' % (s, time.time() - t), flush=True)
    print('port/spu is ready: port\\build.bat configure, then port\\build.bat')


if __name__ == '__main__':
    main()
