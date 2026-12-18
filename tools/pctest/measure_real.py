"""Independent stabiliser check on REAL footage: phase-correlate consecutive frames of the input and of the engine output,
integrate to camera paths and report the high-frequency residual (jitter) of each. Usage: measure_real.py in.mp4 out.mp4"""
import sys, cv2, numpy as np
from scipy.ndimage import gaussian_filter1d
def frames(fn, w=480, maxn=100000):
    cap = cv2.VideoCapture(fn); out = []
    while len(out) < maxn:
        ok, f = cap.read()
        if not ok: break
        f = cv2.resize(f, (w, int(f.shape[0] * w / f.shape[1])), interpolation=cv2.INTER_AREA)
        out.append(cv2.cvtColor(f, cv2.COLOR_BGR2GRAY).astype(np.float32))
    return out
def path(seq):
    win = cv2.createHanningWindow((seq[0].shape[1], seq[0].shape[0]), cv2.CV_32F); p = [np.zeros(2)]
    for i in range(1, len(seq)):
        (dx, dy), _ = cv2.phaseCorrelate(seq[i - 1], seq[i], win); p.append(p[-1] + [dx, dy])
    return np.array(p)
def jitter(p, s=0.15, fps=30):
    sig = s * fps; hp = p - np.stack([gaussian_filter1d(p[:, k], sig, mode='nearest') for k in range(2)], 1)
    return float(np.sqrt((hp[3:-3] ** 2).sum(1).mean()))
a, b = frames(sys.argv[1]), frames(sys.argv[2])
fps = float(sys.argv[3]) if len(sys.argv) > 3 else 30
n = min(len(a), len(b)); a, b = a[:n], b[:n]
ja, jb = jitter(path(a), fps=fps), jitter(path(b), fps=fps)
print(f'frames {n}: camera jitter RMS input {ja:.3f}px -> output {jb:.3f}px at 480 wide  ({100 * (1 - jb / ja):.0f}% removed)')
