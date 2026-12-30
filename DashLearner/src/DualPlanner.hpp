#pragma once
// Included by PredictLearner.hpp after the shared physics and prediction types.
namespace dash {
struct DualBody {
    float x=0,y=0,nativeV=0,setting=1,size=1;
    Mode mode=Mode::Cube;
    bool ground=false,flipped=false;
};
struct DualPlan { Prediction first,second; };
class DualPlanner {
    static constexpr int stride=4,horizon=80,width=12;
    struct Body {
        float x,y,v,speed,size,g,baseline;
        Mode mode;
        bool ground,implicit;
    };
    struct State {
        std::array<Body,2> b;
        bool held;
        int age=0;
        int alive=0;
        float cost=0;
        std::array<std::array<PPoint,horizon/stride+1>,2> paths{};
        unsigned count=1;
    };
    static bool better(State const&a,State const&b){
        return a.alive!=b.alive?a.alive>b.alive:a.cost<b.cost;
    }
    static bool walking(Mode m){return m==Mode::Cube||m==Mode::Ball||m==Mode::Robot||m==Mode::Spider;}
    static Body init(DualBody d,std::vector<Rect> const& rs){
        Body b{d.x,d.y,d.ground?0.f:d.nativeV*.25f,PhysicsEstimate::speeds[PhysicsEstimate::band(d.setting)],std::clamp(d.size,.5f,1.5f),d.flipped?-1.f:1.f,d.y,d.mode,d.ground,false};
        if(d.ground&&walking(d.mode)){
            b.implicit=true;
            for(auto const&r:rs)if(r.solid()&&d.x+11*b.size>r.left&&d.x-11*b.size<r.right){
                auto surface=b.g>0?r.high(d.x-11*b.size,d.x+11*b.size):r.low(d.x-11*b.size,d.x+11*b.size);
                if(std::abs((d.y-surface)*b.g-15*b.size)<5.f){b.implicit=false;break;}
            }
        }
        return b;
    }
    static bool step(Body& b,bool down,bool press,std::vector<Rect> const& rs,float& cost){
        float ox=b.x,oy=b.y,body=15*b.size,half=(b.mode==Mode::Wave?5.f:11.f)*b.size;
        bool wasGround=b.ground;
        switch(b.mode){
            case Mode::Ball:if(b.ground&&press){b.g=-b.g;b.v=-.8f*b.g;b.ground=false;b.implicit=false;}b.v-=.06f*b.g;break;
            case Mode::Cube:if(b.ground&&down){b.v=2.795f*b.g;b.ground=false;}b.v-=.06f*b.g;break;
            case Mode::Robot:if(b.ground&&down){b.v=2.0f*b.g;b.ground=false;}b.v+=(down?.025f:-.06f)*b.g;break;
            case Mode::Ship:b.v=std::clamp(b.v+(down?.075f:-.055f)*b.g,-2.4f,2.4f);break;
            case Mode::Wave:b.v=(down?1.f:-1.f)*b.speed*b.g*(b.size<.8f?2.f:1.f);break;
            case Mode::Swing:if(press)b.g=-b.g;b.v=std::clamp(b.v-.065f*b.g,-2.5f,2.5f);break;
            case Mode::Ufo:if(press)b.v=1.85f*b.g;b.v-=.05f*b.g;break;
            case Mode::Spider:
                if(b.ground&&press){
                    float best=1e9f,target=b.y;
                    for(auto const&r:rs)if(r.solid()&&b.x>=r.left&&b.x<=r.right){
                        float z=b.g>0?r.low(b.x,b.x)-body:r.high(b.x,b.x)+body;
                        float d=(z-b.y)*b.g;if(d>0&&d<best){best=d;target=z;}
                    }
                    if(best>=1e8f)return false;
                    b.y=oy=target;b.g=-b.g;b.v=0;b.implicit=false;
                }else b.v-=.06f*b.g;
                break;
        }
        b.x+=b.speed;b.y+=b.v;b.ground=false;
        if(walking(b.mode)&&b.v*b.g<=.2f){
            float support=-1e9f;
            if(b.implicit&&(oy-b.baseline)*b.g>=-2.f&&(b.y-b.baseline)*b.g<=0)support=b.baseline*b.g;
            for(auto const&r:rs)if(r.solid()&&b.x+half>r.left&&b.x-half<r.right&&(!r.slope||r.floorSlope==(b.g>0))){
                float surface=b.g>0?r.high(b.x-half,b.x+half):r.low(b.x-half,b.x+half);
                float before=b.g>0?r.high(ox-half,ox+half):r.low(ox-half,ox+half);
                if((oy-before)*b.g>=body-2.f&&(b.y-surface)*b.g<=body)support=std::max(support,surface*b.g+body);
            }
            if(support>-1e8f){b.y=support*b.g;b.v=0;b.ground=true;}
        }
        for(auto const&r:rs){
            if(r.isInteractive()||r.right<b.x-half-5||r.left>b.x+half+5)continue;
            if(r.overlaps(b.x,b.y,half,half))return false;
            if(r.hazard&&r.overlaps(b.x,b.y,half+3,half+3))cost+=.08f;
        }
        if(wasGround&&!b.ground&&b.mode==Mode::Ball&&press)cost+=.05f;
        return true;
    }
    static State branch(std::array<DualBody,2> const& bodies,bool held,bool first,std::vector<Rect> const& rs,std::array<MistakeMemory,2> const* memory,int commitment){
        State initial{{init(bodies[0],rs),init(bodies[1],rs)},held};
        for(unsigned p=0;p<2;++p)initial.paths[p][0]={initial.b[p].x,initial.b[p].y};
        State best=initial;std::vector<State> beam{initial};
        int stepSize=std::max(stride,std::clamp(commitment,1,24));
        for(int i=0,spent=0;spent<horizon&&!beam.empty();++i,spent+=stepSize){
            std::vector<State> next;next.reserve(beam.size()*2);
            for(auto const& old:beam)for(bool down:{false,true}){
                if(i==0&&down!=first)continue;
                auto s=old;bool press=down&&!s.held;bool wave=s.b[0].mode==Mode::Wave||s.b[1].mode==Mode::Wave;
                if(down!=s.held){s.cost+=wave?1.1f+.24f*std::max(0,8-s.age):.22f;s.age=0;}s.held=down;
                if(memory)for(unsigned p=0;p<2;++p){auto const& b=s.b[p];s.cost+=(*memory)[p].penalty(b.x,b.y,b.v,b.mode,b.ground,b.g<0,down)*1.8f;}
                bool safe=true;
                for(int t=0;t<std::min(stepSize,horizon-spent);++t){
                    bool a=step(s.b[0],down,press&&t==0,rs,s.cost),b=step(s.b[1],down,press&&t==0,rs,s.cost);
                    if(!a||!b){safe=false;break;}++s.alive;++s.age;
                }
                for(unsigned p=0;p<2;++p)s.paths[p][s.count]={s.b[p].x,s.b[p].y};++s.count;
                if(better(s,best))best=s;
                if(safe)next.push_back(std::move(s));
            }
            std::sort(next.begin(),next.end(),better);beam.clear();
            for(auto& s:next){
                bool duplicate=false;
                for(auto const& v:beam){
                    bool same=s.held==v.held;
                    for(unsigned p=0;p<2;++p){auto const&a=s.b[p];auto const&b=v.b[p];same&=a.g==b.g&&a.ground==b.ground&&std::abs(a.y-b.y)<2.f&&std::abs(a.v-b.v)<.25f;}
                    if(same){duplicate=true;break;}
                }
                if(!duplicate){beam.push_back(std::move(s));if(beam.size()>=width)break;}
            }
        }
        return best;
    }
public:
    static DualPlan plan(std::array<DualBody,2> const& b,bool held,std::vector<Rect> const& rs,std::array<MistakeMemory,2> const* memory=nullptr,float bias=0,int commitment=1){
        auto up=branch(b,held,false,rs,memory,commitment),down=branch(b,held,true,rs,memory,commitment);
        if(down.alive==up.alive)down.cost-=std::clamp(bias,-6.f,6.f);
        bool press=better(down,up);auto& a=press?down:up;auto& r=press?up:down;
        DualPlan result;
        for(unsigned i=0;i<2;++i){auto& p=i?result.second:result.first;
            p.valid=p.approximate=true;p.held=press;p.horizon=horizon;p.safeTicks=a.alive;p.rejectedTicks=r.alive;
            p.path.assign(a.paths[i].begin(),a.paths[i].begin()+a.count);p.rejected.assign(r.paths[i].begin(),r.paths[i].begin()+r.count);
        }
        return result;
    }
};
}
