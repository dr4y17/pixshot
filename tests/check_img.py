import os, subprocess, sys
import numpy as np
from PIL import Image
here = os.path.dirname(os.path.abspath(__file__))
root = os.path.dirname(here)
work = os.path.join(here, 'work'); os.makedirs(work, exist_ok=True)
exe = os.path.join(work, 'imgtest')
subprocess.check_call(['cc', '-O2', '-o', exe, os.path.join(here, 'imgtest.c'), os.path.join(root, 'src', 'img.c'), os.path.join(root, 'src', 'gfx.c'), '-lm'])
png, raw, gif = (os.path.join(work, n) for n in ('t.png', 't.raw', 't.gif'))
subprocess.check_call([exe, png, raw, gif])
im = Image.open(png); im.load()
a = np.asarray(im.convert('RGB'))
r = np.fromfile(raw, dtype=np.uint32).reshape(a.shape[0], a.shape[1])
ref = np.stack([(r >> 16) & 255, (r >> 8) & 255, r & 255], -1).astype(np.uint8)
ok = (a == ref).all()
print('PNG decodes byte-exact:', ok)
g = Image.open(gif); frames = []
try:
    while True: frames.append(np.asarray(g.convert('RGB')).astype(int)); g.seek(len(frames))
except EOFError: pass
exp = ref[:200, :320].astype(int).copy(); exp[80:100, 19 * 12:19 * 12 + 20] = [255, 0, 0]
err = abs(frames[19] - exp).mean()
print('GIF frames:', len(frames), 'mean error of frame 20: %.2f' % err)
ok = ok and len(frames) == 21 and err < 4
print('ALL PASSED' if ok else 'FAILED')
sys.exit(0 if ok else 1)
