import numpy as np, cv2, json, sys
from scipy.ndimage import gaussian_filter1d
W,H=640,360; N=150
def load(fn):
    raw=np.fromfile(fn,np.uint8).reshape(-1,H*3//2,W)
    return [cv2.cvtColor(f,cv2.COLOR_YUV2GRAY_I420).astype(np.float32) for f in raw]
inp=load('clip.yuv'); out=load(sys.argv[1] if len(sys.argv)>1 else 'out.yuv')
clean=[cv2.cvtColor(c,cv2.COLOR_BGR2GRAY).astype(np.float32) for c in np.load('clean.npy')]
win=cv2.createHanningWindow((W,H),cv2.CV_32F)
def shift(a,b):
    (dx,dy),r=cv2.phaseCorrelate(a,b,win); return dx,dy
def jitter(seq,rng):
    d=np.array([shift(clean[i],seq[i]) for i in rng])
    hp=d-np.stack([gaussian_filter1d(d[:,k],4,mode='nearest') for k in range(2)],1)
    return np.sqrt((hp**2).sum(1).mean()), d
for name,rng in [('scene0',range(5,85)),('scene1',range(95,145))]:
    ji,_=jitter(inp,rng); jo,_=jitter(out,rng)
    print(f'{name}: jitter RMS input {ji:.2f}px -> output {jo:.2f}px  (reduction {100*(1-jo/ji):.0f}%)')
# sharpness / ghosting check: mean abs diff between consecutive frames within scene
def fd(seq,rng): return np.mean([np.abs(seq[i+1]-seq[i]).mean() for i in rng])
print('frame diff input %.2f output %.2f'%(fd(inp,range(5,85)),fd(out,range(5,85))))
_,di=jitter(inp,range(5,85)); _,do=jitter(out,range(5,85))
for k in range(0,80,4): print(k+5, np.round(di[k],1), np.round(do[k],1))
