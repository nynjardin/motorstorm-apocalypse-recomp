import sys
import numpy as np
from PIL import Image
a = np.asarray(Image.open(sys.argv[1]).convert('RGB')).astype(int)
b = np.asarray(Image.open(sys.argv[2]).convert('RGB')).astype(int)
h = min(a.shape[0], b.shape[0]); w = min(a.shape[1], b.shape[1])
a = a[:h, :w]; b = b[:h, :w]
d = np.abs(a - b).sum(axis=2)
print('size', w, h, 'mean abs diff %.2f' % d.mean(), 'pixels with diff > 60: %d' % int((d > 60).sum()))
# a side-by-side: A, B, amplified difference (the window title bar and the HUD are skipped by the viewer's eye)
diff = np.clip(d * 3, 0, 255).astype(np.uint8)
out = np.concatenate([a.astype(np.uint8), b.astype(np.uint8), np.stack([diff] * 3, axis=2)], axis=0)
Image.fromarray(out).resize((w // 2, h * 3 // 2)).save(sys.argv[3])
# signed: where is A brighter than B (what the disc has and 1.06 lacks)
lum = a.sum(axis=2) - b.sum(axis=2)
ys, xs = np.nonzero(lum > 150)
print('A brighter than B by > 150 (sum RGB): %d pixels ; bbox x %s..%s y %s..%s' % (len(xs), xs.min() if len(xs) else '-', xs.max() if len(xs) else '-', ys.min() if len(ys) else '-', ys.max() if len(ys) else '-'))
ys, xs = np.nonzero(-lum > 150)
print('B brighter than A by > 150: %d pixels' % len(xs))
