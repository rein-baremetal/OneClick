#include <cstdio>
#include <cmath>
#include "audio.h"
using namespace oc;
int main(){ Audio a; a.sr=48000; a.ch=1; a.d.resize(48000*3);
 for(size_t i=0;i<a.d.size();i++){ double t=(double)i/a.sr; a.d[i]=0.3f*std::sin(2*M_PI*8000*t+0.7)+0.5f*std::sin(2*M_PI*30*t)+0.25f*std::sin(2*M_PI*440*t); }
 float before=0; for(size_t i=48000;i<96000;i++) before+=a.d[i]*a.d[i];
 Audio r=a; rumbleFilter(r,75); float after=0; for(size_t i=48000;i<96000;i++) after+=r.d[i]*r.d[i];
 printf("rumble: energy %.1f -> %.1f (30Hz tone 0.5 amp removed expected ~%.1f)\n",before,after,0.3*0.3/2*48000+0.25*0.25/2*48000);
 Audio b=a; for(auto&v:b.d) v*=2.5f; normalizeLufs(b,-14.0,-1.0);
 printf("lufs %.2f truePeak %.2f dBTP (ceiling -1)\n",measureLufs(b),truePeakDb(b)); }
