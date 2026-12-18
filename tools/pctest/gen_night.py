import numpy as np, cv2, subprocess
W,H,N=640,360,10
rng=np.random.default_rng(3)
f=np.zeros((H,W,3),np.float32)
yy,xx=np.mgrid[0:H,0:W]
f[...]=np.stack([30+60*yy/H,40+70*yy/H,70+90*(1-yy/H)],-1)
f[int(H*.62):]=(25,35,30)
for i in range(60):
    cv2.circle(f,(int(rng.uniform(0,W*0.35)),int(rng.uniform(H*.35,H*.62))),int(rng.uniform(10,26)),(30,int(rng.uniform(110,170)),40),-1)
for (x,y,r) in [(480,90,22),(560,140,10),(300,120,8),(120,60,9)]: cv2.circle(f,(x,y),r,(240,250,255),-1)
for i in range(30): cv2.circle(f,(int(220+rng.normal(0,14)),int(260-abs(rng.normal(0,28)))),int(rng.uniform(6,16)),(30,int(rng.uniform(120,200)),255),-1)
f=cv2.GaussianBlur(f,(0,0),1.2)
open('night.bgr','wb').write(np.array([np.clip(f+rng.normal(0,1.5,f.shape),0,255).astype(np.uint8) for _ in range(N)]).tobytes())
subprocess.run(['ffmpeg','-y','-loglevel','error','-f','rawvideo','-pix_fmt','bgr24','-s',f'{W}x{H}','-r','30','-i','night.bgr','-vf','scale=out_color_matrix=bt709:out_range=tv','-pix_fmt','yuv420p','-f','rawvideo','night.yuv'],check=True)
