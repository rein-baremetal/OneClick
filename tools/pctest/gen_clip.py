"""Synthetic shaky clip with ground truth. Writes clip.yuv (I420), truth.json."""
import numpy as np, cv2, json, sys
from skimage import data
W,H,N,FPS=640,360,150,30
rng=np.random.default_rng(7)
def base(img):
    img=cv2.resize(img,(1400,900)); return img
A=base(cv2.cvtColor(data.astronaut(),cv2.COLOR_RGB2BGR))
B=base(cv2.cvtColor(data.coffee(),cv2.COLOR_RGB2BGR))
# camera path: slow pan + hand shake (smoothed noise) + roll jitter + zoom jitter
def smooth_noise(n,s,amp):
    x=rng.normal(0,1,n+200); k=np.exp(-0.5*(np.arange(-60,61)/s)**2); k/=k.sum()
    return np.convolve(x,k,'same')[100:100+n]*amp
t=np.arange(N)
panx=-120+ t*1.2; pany=20*np.sin(t/40.)
shx=smooth_noise(N,1.5,14); shy=smooth_noise(N,1.5,10); shr=smooth_noise(N,2,0.012); shz=smooth_noise(N,2,0.01)
CUT=90
truth=dict(W=W,H=H,N=N,fps=FPS,cut=CUT,panx=panx.tolist(),pany=pany.tolist(),shx=shx.tolist(),shy=shy.tolist(),shr=shr.tolist())
frames=[];clean=[]
for i in range(N):
    img=A if i<CUT else B
    for (dx,dy,r,z,name) in [(panx[i]+shx[i],pany[i]+shy[i],shr[i],1+shz[i],'shaky'),(panx[i],pany[i],0,1,'clean')]:
        cx,cy=img.shape[1]/2+dx,img.shape[0]/2+dy
        M=cv2.getRotationMatrix2D((cx,cy),np.degrees(r),0.55*z)
        M[0,2]+=W/2-cx; M[1,2]+=H/2-cy
        f=cv2.warpAffine(img,M,(W,H),flags=cv2.INTER_LINEAR,borderMode=cv2.BORDER_REFLECT)
        if name=='shaky':
            f=f.astype(np.float32)
            f*= (1.0+0.0*i) if i<60 else 1.0
            if 40<=i<60: f*=0.72  # exposure drop (colour/brightness test)
            f+=rng.normal(0,2.0,f.shape)
            frames.append(np.clip(f,0,255).astype(np.uint8))
        else: clean.append(f)
open('clip.bgr','wb').write(np.array(frames).tobytes())
import subprocess
subprocess.run(['ffmpeg','-y','-loglevel','error','-f','rawvideo','-pix_fmt','bgr24','-s',f'{W}x{H}','-r',str(FPS),'-i','clip.bgr','-vf','scale=out_color_matrix=bt709:out_range=tv','-pix_fmt','yuv420p','-f','rawvideo','clip.yuv'],check=True)
np.save('clean.npy',np.array(clean)); json.dump(truth,open('truth.json','w'))
cv2.imwrite('sample_first.png',frames[0]); print('ok',len(frames))
