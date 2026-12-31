#pragma once
// Included after Prediction, PhysicsEstimate and MistakeMemory.
namespace dash {
class WavePlanner {
    static constexpr int horizon=80,width=24;
    struct Slice { std::vector<Rect const*> objects; };
    struct State {
        float y=0,cost=0;
        bool held=false;
        int age=0,alive=0,switches=0;
        std::array<PPoint,horizon+1> path{};
    };
    static bool better(State const&a,State const&b){
        if(a.alive!=b.alive)return a.alive>b.alive;
        if(a.cost!=b.cost)return a.cost<b.cost;
        return a.switches<b.switches;
    }
    static State branch(float x,float y,float speed,float ratio,bool flipped,bool held,int age,bool first,float half,
                        std::array<Slice,horizon> const& slices,MistakeMemory const* memory,float bias,int stride){
        State init;init.y=y;init.held=held;init.age=age;init.path[0]={x,y};
        State best=init;std::vector<State> beam{init};
        float sign=flipped?-1.f:1.f;
        for(int j=0;j<horizon&&!beam.empty();j+=stride){
            std::vector<State> next;next.reserve(beam.size()*2);
            for(auto const& old:beam)for(bool down:{false,true}){
                if(j==0&&down!=first)continue;
                auto s=old;
                if(down!=s.held){
                    // No hard click delay: survival is always ranked before cost.
                    // A rapid reversal is more expensive than a deliberate turn.
                    s.cost+=1.3f+.28f*std::max(0,9-s.age);
                    s.age=0;++s.switches;
                }
                s.held=down;
                if(j==0&&down)s.cost-=std::clamp(bias,-6.f,6.f)*.5f;
                if(memory){
                    float v=(old.held?1.f:-1.f)*speed*ratio*sign;
                    s.cost+=memory->penalty(x+j*speed,s.y,v,Mode::Wave,false,flipped,down)*1.4f;
                }
                bool alive=true;
                for(int t=j;t<std::min(j+stride,horizon);++t){
                    float px=x+(t+1)*speed;
                    s.y+=(down?1.f:-1.f)*speed*ratio*sign;
                    float below=1e4f,above=1e4f;
                    float extra=memory?std::min(1.25f,memory->margin(px,s.y,Mode::Wave)*.5f):0.f;
                    for(auto r:slices[t].objects){
                        float margin=r->hazard?extra:std::min(1.f,extra);
                        if(r->overlaps(px,s.y,half+margin,half+margin)){alive=false;break;}
                        auto lo=r->low(px-half,px+half),hi=r->high(px-half,px+half);
                        if(hi<=s.y)below=std::min(below,s.y-hi);
                        if(lo>=s.y)above=std::min(above,lo-s.y);
                    }
                    if(!alive)break;
                    // Centre inside a known corridor, but don't invent walls in open air.
                    if(below<85.f&&above<85.f){
                        float gap=above+below,delta=std::abs(above-below)*.5f;
                        s.cost+=.028f*delta*std::min(1.f,35.f/std::max(10.f,gap));
                    }
                    float clearance=std::min(above,below)-half-extra;
                    s.cost+=.045f*std::max(0.f,7.f-clearance);
                    // Open-space drift is a weak preference, not a hard constraint.
                    s.cost+=.0015f*std::abs(s.y-y);
                    ++s.alive;s.age=std::min(s.age+1,120);s.path[s.alive]={px,s.y};
                }
                if(better(s,best))best=s;
                if(alive)next.push_back(std::move(s));
            }
            std::sort(next.begin(),next.end(),better);beam.clear();
            for(auto&s:next){
                bool duplicate=false;
                for(auto const& b:beam)if(s.held==b.held&&std::abs(s.y-b.y)<std::max(.5f,speed*ratio*.65f)&&std::min(s.age/3,3)==std::min(b.age/3,3)){duplicate=true;break;}
                if(!duplicate){beam.push_back(std::move(s));if(beam.size()>=width)break;}
            }
        }
        return best;
    }
public:
    static Prediction plan(float x,float y,float speed,float ratio,bool flipped,bool held,float size,int age,
                           std::vector<Rect> const& rects,MistakeMemory const* memory=nullptr,float bias=0,int commitment=1){
        float half=5.f*std::clamp(size,.5f,1.5f);
        speed=std::clamp(speed,.5f,4.f);ratio=std::clamp(ratio,.65f,2.75f);
        std::array<Slice,horizon> slices;
        bool tight=false;
        for(int t=0;t<horizon;++t){
            float px=x+(t+1)*speed;
            float below=1e4f,above=1e4f;
            for(auto const&r:rects){
                if(r.isInteractive()||r.right<px-half-1.5f||r.left>px+half+1.5f)continue;
                slices[t].objects.push_back(&r);
                if(t<12){
                    auto hi=r.high(px-half,px+half),lo=r.low(px-half,px+half);
                    if(hi<=y)below=std::min(below,y-hi);
                    if(lo>=y)above=std::min(above,lo-y);
                    if(r.overlaps(px,y,half+3,half+3))tight=true;
                }
            }
            if(t<12&&(above+below<35.f||std::min(above,below)<half+7.f))tight=true;
        }
        int stride=std::max(tight?1:2,std::clamp(commitment,1,24));
        auto up=branch(x,y,speed,ratio,flipped,held,age,false,half,slices,memory,bias,stride);
        auto down=branch(x,y,speed,ratio,flipped,held,age,true,half,slices,memory,bias,stride);
        bool press=better(down,up);auto&a=press?down:up;auto&b=press?up:down;
        Prediction p;p.valid=p.approximate=true;p.held=press;p.horizon=horizon;
        p.safeTicks=a.alive;p.rejectedTicks=b.alive;p.path.assign(a.path.begin(),a.path.begin()+a.alive+1);p.rejected.assign(b.path.begin(),b.path.begin()+b.alive+1);
        return p;
    }
};
struct WaveMotion {
    Tick tick=-1,edge=-1;
    float x=0,y=0,speed=0,ratio=1,size=1,setting=1;
    bool flipped=false,held=false;
    void reset(){tick=edge=-1;speed=0;}
    void observe(float px,float py,float settingNow,float sizeNow,bool flippedNow,bool down,Tick now){
        if(tick<0||now<tick||setting!=settingNow||size!=sizeNow||flipped!=flippedNow){
            setting=settingNow;size=sizeNow;flipped=flippedNow;held=down;tick=edge=now;x=px;y=py;
            speed=PhysicsEstimate::speeds[PhysicsEstimate::band(setting)];ratio=size<.8f?2.f:1.f;return;
        }
        if(now==tick)return;
        float dt=(now-tick)*.5f,dx=px-x,dy=py-y;
        if(dt>=.5f&&dt<=8.f&&dx>0){
            float measured=dx/dt,nominal=PhysicsEstimate::speeds[PhysicsEstimate::band(setting)];
            if(measured>nominal*.55f&&measured<nominal*1.65f){
                speed=.85f*speed+.15f*measured;
                float observed=std::abs(dy/dx),expected=(held?1.f:-1.f)*(flipped?-1.f:1.f);
                if(down==held&&dy*expected>0&&observed>ratio*.65f&&observed<ratio*1.5f)ratio=.85f*ratio+.15f*observed;
            }
        }
        if(down!=held)edge=now;
        held=down;tick=now;x=px;y=py;
    }
    int age(Tick now)const{return edge<0?0:static_cast<int>(std::clamp<Tick>((now-edge)/2,0,120));}
};
}
