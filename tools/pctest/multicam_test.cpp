#include <cstdio>
#include <cmath>
#include <random>
#include "multiclip.h"
using namespace oc;
int main(){
  const int sr=16000; std::mt19937 g(1); std::normal_distribution<float> n(0,1);
  // 60 s reference "room" signal: speaker A talks 0-20,40-60; speaker B 20-40 (bursty noise)
  const int N=60*sr; std::vector<float> A(N),B(N),ext(N);
  for(int i=0;i<N;i++){ double t=(double)i/sr; bool a=t<20||t>=40; float env=0.5f+0.5f*std::sin(t*9.f); float s=n(g)*env;
    A[i]=(a?s:0)+0.01f*n(g); B[i]=(a?0:s)+0.01f*n(g); ext[i]=s*0.5f; }
  // camera 1 (A mic) starts 1.5 s late relative to ext; camera 2 (B mic) 0.7 s early
  auto cut=[&](const std::vector<float>&x,double off,double len){Audio a;a.sr=sr;a.ch=1;size_t s=(size_t)(off*sr);a.d.assign(x.begin()+s,x.begin()+s+(size_t)(len*sr));return a;};
  Audio c1=cut(A,1.5,50), c2=cut(B,0.7,50), e; e.sr=sr; e.ch=1; e.d=ext;
  std::vector<const Audio*> ca{&c1,&c2};
  auto P=planMulticam(ca,{50,50},&e,2.5,-1);
  printf("ok=%d off1=%.3f off2=%.3f conf %.2f %.2f segs=%zu\n",P.ok,P.offsetSec[0],P.offsetSec[1],P.confidence[0],P.confidence[1],P.segs.size());
  for(auto&s:P.segs) printf(" clip%d [%.1f..%.1f]\n",s.clip,s.t0,s.t1);
}
