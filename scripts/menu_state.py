# Is the 1.06 game on its MAIN MENU (FESTIVAL / POUR LE FUN / ...)? The "After Party" news page that the scripts close
# with X does not come at every launch (2026-12-06: it stopped coming, the X then opened FESTIVAL and the walk ended in
# the prologue race). Grabs the game window's client area, keeps its centred 16:9 part (menus are centred on wide
# screens), 384x216 grey, and compares the menu-list region with a reference grab of the main menu.
#   python scripts/menu_state.py              prints "main <score>" or "other <score>", exit code 0 = main, 1 = other
#   python scripts/menu_state.py --save-ref   the current picture becomes the reference (the game on its main menu)
# The reference (a picture of the game) stays out of the repository: E:\ms_perf\refs\v106_main_menu.npy.
# System python (PIL + numpy). The game window must not be minimised (covered is fine: PrintWindow).
import sys, os, ctypes
from ctypes import wintypes
import numpy as np
from PIL import Image

REF = r'E:\ms_perf\refs\v106_main_menu.npy'
BOX = (164, 104, 232, 156)     # the entries under FESTIVAL, in the 384x216 picture (x0, y0, x1, y1): the chosen
                               # entry's highlight is animated, the others are still white text
LIMIT = 0.80                   # correlation with the reference above which it is the main menu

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
    if b.value.startswith('ps3recomp') and user32.IsWindowVisible(h): found.append(h)
    return True
user32.EnumWindows(ctypes.WINFUNCTYPE(ctypes.c_bool, wintypes.HWND, wintypes.LPARAM)(cb), 0)
if not found: print('other no-window'); sys.exit(1)
h = found[0]
pt = wintypes.POINT(0, 0); user32.ClientToScreen(h, ctypes.byref(pt))
rc = wintypes.RECT(); user32.GetClientRect(h, ctypes.byref(rc))
wr = wintypes.RECT(); user32.GetWindowRect.argtypes = [wintypes.HWND, ctypes.POINTER(wintypes.RECT)]
user32.GetWindowRect(h, ctypes.byref(wr))
cw, ch = rc.right, rc.bottom
ww, wh = wr.right - wr.left, wr.bottom - wr.top
# PrintWindow (PW_RENDERFULLCONTENT): the window's own picture even when another window covers it (a screen grab saw VS Code).
gdi32 = ctypes.windll.gdi32
for f in (user32.GetWindowDC, gdi32.CreateCompatibleDC, gdi32.CreateCompatibleBitmap, gdi32.SelectObject):
    f.restype = ctypes.c_void_p
user32.GetWindowDC.argtypes = [wintypes.HWND]
gdi32.CreateCompatibleDC.argtypes = [ctypes.c_void_p]
gdi32.CreateCompatibleBitmap.argtypes = [ctypes.c_void_p, ctypes.c_int, ctypes.c_int]
gdi32.SelectObject.argtypes = [ctypes.c_void_p, ctypes.c_void_p]
user32.PrintWindow.argtypes = [wintypes.HWND, ctypes.c_void_p, ctypes.c_uint]
gdi32.GetDIBits.argtypes = [ctypes.c_void_p, ctypes.c_void_p, ctypes.c_uint, ctypes.c_uint, ctypes.c_void_p, ctypes.c_void_p, ctypes.c_uint]
gdi32.DeleteObject.argtypes = [ctypes.c_void_p]; gdi32.DeleteDC.argtypes = [ctypes.c_void_p]
user32.ReleaseDC.argtypes = [wintypes.HWND, ctypes.c_void_p]
wdc = user32.GetWindowDC(h); mdc = gdi32.CreateCompatibleDC(wdc); bmp = gdi32.CreateCompatibleBitmap(wdc, ww, wh)
gdi32.SelectObject(mdc, bmp); user32.PrintWindow(h, mdc, 2)
class BIH(ctypes.Structure):
    _fields_ = [('biSize', ctypes.c_uint32), ('biWidth', ctypes.c_int32), ('biHeight', ctypes.c_int32), ('biPlanes', ctypes.c_uint16),
                ('biBitCount', ctypes.c_uint16), ('biCompression', ctypes.c_uint32), ('biSizeImage', ctypes.c_uint32),
                ('biXPelsPerMeter', ctypes.c_int32), ('biYPelsPerMeter', ctypes.c_int32), ('biClrUsed', ctypes.c_uint32), ('biClrImportant', ctypes.c_uint32)]
bih = BIH(ctypes.sizeof(BIH), ww, -wh, 1, 32, 0, 0, 0, 0, 0, 0)
buf = (ctypes.c_ubyte * (ww * wh * 4))()
gdi32.GetDIBits(mdc, bmp, 0, wh, buf, ctypes.byref(bih), 0)
gdi32.DeleteObject(bmp); gdi32.DeleteDC(mdc); user32.ReleaseDC(h, wdc)
img = np.frombuffer(buf, dtype=np.uint8).reshape(wh, ww, 4)
ox, oy = pt.x - wr.left, pt.y - wr.top
w16 = min(cw, ch * 16 // 9); h16 = w16 * 9 // 16
x0, y0 = ox + (cw - w16) // 2, oy + (ch - h16) // 2
crop = img[y0:y0 + h16, x0:x0 + w16, 2::-1]
pic = np.asarray(Image.fromarray(np.ascontiguousarray(crop)).convert('L').resize((384, 216)), dtype=np.float32)
cut = pic[BOX[1]:BOX[3], BOX[0]:BOX[2]]
if sys.argv[1:] == ['--save-ref']:
    os.makedirs(os.path.dirname(REF), exist_ok=True)
    np.save(REF, cut); print('reference saved', REF); sys.exit(0)
if not os.path.exists(REF): print('other no-reference'); sys.exit(1)
score = float(np.corrcoef(cut.ravel(), np.load(REF).ravel())[0, 1])
print('%s %.2f' % ('main' if score > LIMIT else 'other', score))
sys.exit(0 if score > LIMIT else 1)
