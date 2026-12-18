import numpy as np, cv2, sys
from scipy.ndimage import gaussian_filter1d
W,H=640,360
def load(fn,H=H):
    raw=np.fromfile(fn,np.uint8).reshape(-1,H*3//2,W)
    return [cv2.cvtColor(f,cv2.COLOR_YUV2GRAY_I420).astype(np.float32) for f in raw]
def path(seq,rng):
    win=cv2.createHanningWindow((seq[0].shape[1],seq[0].shape[0]),cv2.CV_32F); p=[np.zeros(2)]
    for i in list(rng)[1:]:
        (dx,dy),_=cv2.phaseCorrelate(seq[i-1],seq[i],win); p.append(p[-1]+[dx,dy])
    return np.array(p)
def jit(p,s=6):
    hp=p-np.stack([gaussian_filter1d(p[:,k],s,mode='nearest') for k in range(2)],1)
    return np.sqrt((hp[3:-3]**2).sum(1).mean())
inp=load('clip.yuv'); import os; out=load(sys.argv[1] if len(sys.argv)>1 else "out.yuv", int(os.environ.get("OH","360")))
for nm,r in [('scene0',range(2,88)),('scene1',range(92,148))]:
    a,b=jit(path(inp,r)),jit(path(out,r)); print(f'{nm}: residual jitter input {a:.2f}px output {b:.2f}px  -> {100*(1-b/a):.0f}% removed')
