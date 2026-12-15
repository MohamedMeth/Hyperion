#include "WorldPolygon.h"
#include <cstdio>
#include <random>
#include <cstdlib>
static bool Reference(const WorldPolygon& q,WorldPolygon::Point v){
    float x=v.x-q.cx,y=v.y-q.cy;
    float d=sqrt(x*x+y*y);
    if(!(d<=q.radius)||v.z<q.floor||v.z>q.ceil)return false;
    bool hit=false;
    int j=int(q.outline.size())-1;
    for(int i=0;i<int(q.outline.size());j=i++){
        auto a=q.outline[i],b=q.outline[j];
        if((a.y<v.y&&b.y>=v.y)||(b.y<v.y&&a.y>=v.y))
            if(a.x+(v.y-a.y)/(b.y-a.y)*(b.x-a.x)<v.x)hit=!hit;
    }
    return hit;
}
int main(){
    std::mt19937 rng(859);
    std::uniform_real_distribution<float> f(-100,100);
    WorldTask w;
    auto& q=w.polygon;q.radius=100;q.floor=-1;q.ceil=1;
    size_t checked=0,submitted=0;
    for(unsigned shape=0;shape<128;shape++){
        q.outline.clear();w.input.clear();
        unsigned n=16+unsigned(rng()%170);
        for(unsigned i=0;i<n;i++){
            float a=6.2831853f*i/n, r=65+f(rng)*.32f;
            q.outline.push_back({cosf(a)*r,(shape%4==0)?roundf(sinf(a)*r/10)*10:sinf(a)*r});
        }
        for(auto v:q.outline)
            for(float z:{-1.01f,-1.f,0.f,1.f,1.01f})
                for(float x:{v.x,nextafterf(v.x,INFINITY),nextafterf(v.x,-INFINITY)})
                    w.input.push_back({{x,v.y,z},0});
        for(int i=0;i<2048;i++)w.input.push_back({{f(rng),f(rng),0},0});
        for(int i=-16;i<=16;i++)w.input.push_back({{0,i*6.25f,0},0});
        w.hits.resize(w.input.size());
        for(bool index:{false,true}){
            q.useIndex=index;
            if(!w.Submit())return 2;
            WaitForThreadpoolWorkCallbacks(w.handle,FALSE);
            if(!w.ready.load()||!w.valid||w.tid==GetCurrentThreadId())return 3;
            submitted++;
            for(size_t k=0;k<w.hits.size();k++){
                if((w.hits[k]!=0)!=Reference(q,w.input[k].p))return 4;
                checked++;
            }
        }
    }
    w.Drain();
    printf("%zu jobs and %zu checks passed, indexed and unindexed\n",submitted,checked);
}
