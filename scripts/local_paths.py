"""Where things are on this PC, for the Python scripts: an environment variable, else port/local_paths.bat, else a default.

port/local_paths.bat is yours (not in the repository; port/local_paths.example.bat is the model): the .bat files call it,
this module reads its   set "NAME=value"   lines (a value that uses another %VARIABLE% is left out).
"""
import os, re

ROOT = os.path.normpath(os.path.join(os.path.dirname(os.path.abspath(__file__)), '..'))


def get(name, default=''):
    if os.environ.get(name):
        return os.environ[name]
    try:
        text = open(os.path.join(ROOT, 'port', 'local_paths.bat'), encoding='utf-8', errors='replace').read()
    except OSError:
        return default
    m = re.search(r'^(?!rem\b)[^\r\n]*\bset "%s=([^"%%\r\n]+)"' % re.escape(name), text, re.M | re.I)
    return m.group(1) if m else default


def game_dir():
    """The game's folder: the one that holds PS3_GAME."""
    return get('PS3_VFS_ROOT', os.path.join(ROOT, '..', 'game_disc'))


def update_dir():
    """The folder of ms3patchv0101..0106.psarc: by default where RPCS3 installs the update."""
    return get('MS_UPDATE_DIR', os.path.join(ROOT, '..', 'tools', 'rpcs3', 'dev_hdd0', 'game', 'BCES00484', 'USRDIR'))
