# Burst of the game window that starts by itself when the picture moves (the user moves the photo-mode
# camera, or drives): polls a small grab of the window, and once it changes, records a region at full
# speed for --secs seconds (true consecutive frames, the dropped duplicates excepted), then saves them.
# For a flicker that only shows while the camera moves and dies out a few seconds after it stops.
#   python scripts/motion_burst.py <out_dir> [--secs 15] [--box x0 y0 x1 y1] [--wait 600] [--title ps3recomp]
# --box: region in client pixels (default: the central 2000x1000 of a 5120x1440 window).
# System python (PIL + numpy), not the venv. The window must stay visible.
import sys, os, time, ctypes
from ctypes import wintypes
import numpy as np
from PIL import Image, ImageGrab

out = sys.argv[1]
secs, wait, title = 15.0, 600.0, 'ps3recomp'
box = None
a = sys.argv[2:]
while a:
    if a[0] == '--secs': secs = float(a[1]); a = a[2:]
    elif a[0] == '--wait': wait = float(a[1]); a = a[2:]
    elif a[0] == '--title': title = a[1]; a = a[2:]
    elif a[0] == '--box': box = tuple(int(v) for v in a[1:5]); a = a[5:]
    else: sys.exit('unknown option ' + a[0])
os.makedirs(out, exist_ok=True)
user32 = ctypes.windll.user32
try: ctypes.windll.shcore.SetProcessDpiAwareness(2)
except Exception: pass
user32.GetWindowTextW.argtypes = [wintypes.HWND, wintypes.LPWSTR, ctypes.c_int]
user32.IsWindowVisible.argtypes = [wintypes.HWND]
user32.ClientToScreen.argtypes = [wintypes.HWND, ctypes.POINTER(wintypes.POINT)]
user32.GetClientRect.argtypes = [wintypes.HWND, ctypes.POINTER(wintypes.RECT)]
found = []
def cb(h, l):
    b = ctypes.create_unicode_buffer(256); user32.GetWindowTextW(h, b, 256)
    if b.value.startswith(title) and user32.IsWindowVisible(h): found.append(h)
    return True
user32.EnumWindows(ctypes.WINFUNCTYPE(ctypes.c_bool, wintypes.HWND, wintypes.LPARAM)(cb), 0)
if not found: sys.exit('window not found')
h = found[0]
pt = wintypes.POINT(0, 0); user32.ClientToScreen(h, ctypes.byref(pt))
rc = wintypes.RECT(); user32.GetClientRect(h, ctypes.byref(rc))
cw, ch = rc.right, rc.bottom
if box is None:
    box = (cw // 2 - 1000, ch // 2 - 600, cw // 2 + 1000, ch // 2 + 400)
grab = (pt.x + box[0], pt.y + box[1], pt.x + box[2], pt.y + box[3])
whole = (pt.x, pt.y, pt.x + cw, pt.y + ch)

def small():
    return np.asarray(ImageGrab.grab(bbox=whole).convert('L').resize((320, 90)), dtype=np.float32)

print('client %dx%d, region %s, waiting up to %.0f s for the picture to move' % (cw, ch, box, wait), flush=True)
ref = small(); t0 = time.perf_counter()
while True:
    time.sleep(0.15)
    cur = small()
    d = np.abs(cur - ref).mean()
    if d > 1.5: break
    ref = cur
    if time.perf_counter() - t0 > wait: sys.exit('no motion seen')
print('motion (%.1f) after %.1f s: recording %.0f s' % (d, time.perf_counter() - t0, secs), flush=True)
shots, times = [], []
t1 = time.perf_counter()
while time.perf_counter() - t1 < secs:
    shots.append(ImageGrab.grab(bbox=grab)); times.append(time.perf_counter() - t1)
g = [np.asarray(s.convert('L'), dtype=np.float32) for s in shots]
keep = [0] + [i for i in range(1, len(shots)) if np.abs(g[i] - g[i - 1]).mean() > 0.01]
for k, i in enumerate(keep): shots[i].save(os.path.join(out, 'm%03d.png' % k))
with open(os.path.join(out, 'times.txt'), 'w') as f:
    for k, i in enumerate(keep):
        f.write('%d %.3f %.2f%s' % (k, times[i], (np.abs(g[i] - g[keep[k - 1]]).mean() if k else 0.0), chr(10)))
print('%d grabs, %d distinct frames in %.1f s (%.1f per second)' % (len(shots), len(keep), times[-1], len(keep) / times[-1]))
