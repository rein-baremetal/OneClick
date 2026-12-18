import cv2, numpy as np, glob, sys, os
PRE=os.environ.get('PRE','fx_')
names=[l.split()[0] for l in open('fx_list.txt')]
base=cv2.imread(PRE+'none.png')
tiles=[]
for n in names:
    im=cv2.imread(f'{PRE}{n}.png'); 
    d=np.abs(im.astype(int)-base.astype(int)).mean()
    t=cv2.resize(im,(320,180)); cv2.putText(t,f'{n} d={d:.1f}',(4,16),cv2.FONT_HERSHEY_SIMPLEX,0.5,(0,255,255),1,cv2.LINE_AA); tiles.append(t)
while len(tiles)%4: tiles.append(np.zeros_like(tiles[0]))
rows=[np.hstack(tiles[i:i+4]) for i in range(0,len(tiles),4)]
h=len(rows)//2
cv2.imwrite(PRE+'sheet1.png',np.vstack(rows[:h])); cv2.imwrite(PRE+'sheet2.png',np.vstack(rows[h:]))
