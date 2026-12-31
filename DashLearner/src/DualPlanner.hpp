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
        float setting=1;std::uint64_t used=0;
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
    static Body init(DualBody d,std::vector<Rect> const& rs,WorldKnowledge const* world){
        Body b{d.x,d.y,d.ground?0.f:d.nativeV*.25f,PhysicsEstimate::speeds[PhysicsEstimate::band(d.setting)],std::clamp(d.size,.5f,1.5f),d.flipped?-1.f:1.f,d.y,d.mode,d.ground,false};
        b.setting=d.setting;
        if(world)b.speed=std::clamp(world->motion(d.mode,d.size).speed[PhysicsEstimate::band(d.setting)].estimate(b.speed,32),.4f,4.f);
        if(d.ground&&walking(d.mode)){
            b.implicit=true;
            for(auto const&r:rs)if(r.solid()&&d.x+11*b.size>r.left&&d.x-11*b.size<r.right){
                auto surface=b.g>0?r.high(d.x-11*b.size,d.x+11*b.size):r.low(d.x-11*b.size,d.x+11*b.size);
                if(std::abs((d.y-surface)*b.g-15*b.size)<5.f){b.implicit=false;break;}
            }
        }
        return b;
    }
    static bool step(Body& b,bool down,bool press,std::vector<Rect> const& rs,float& cost,WorldKnowledge const* world,std::array<WorldMotion,modes*2> const& calibration){
        float ox=b.x,oy=b.y,body=15*b.size,half=(b.mode==Mode::Wave?5.f:11.f)*b.size;
        bool wasGround=b.ground;
        auto const& learned=calibration[static_cast<unsigned>(b.mode)*2+(b.size<.8f)];
        auto acc=[&](float prior){return std::clamp(learned.acceleration[down].estimate(prior,24),-.22f,.22f);};
        auto impulse=[&](float prior){return std::clamp(learned.impulse.estimate(prior,8),.4f,7.f);};
        body=std::clamp(learned.landing.estimate(body,8),13.f*b.size,18.f*b.size);
        bool interacted=false;unsigned bit=0;
        for(auto const& r:rs){
            if(!r.isInteractive()||r.inactive)continue;if(bit>=64)break;auto mask=std::uint64_t(1)<<bit++;
            if((b.used&mask)||!r.activation(b.x,b.y,half)|| (isOrb(r.interactive)&&!press))continue;
            auto effect=world?world->effect(r.objectId,b.mode,b.size):WorldEffect{};
            if(effect.confirmed()){
                b.used|=mask;
                if(effect.moved*2>effect.events)continue; // no arbitrary destination replay
                if(effect.flips()){b.g=-b.g;b.ground=false;b.implicit=false;}
                if(effect.impulse.n>=2){b.v=std::clamp(effect.impulse.value,-8.f,8.f)*b.g;b.ground=false;}
                auto target=effect.target(b.mode);if(target!=b.mode){b.mode=target;b.implicit=false;b.ground=false;}
                if(effect.speedChanged*4>=effect.events*3&&effect.speed.n){b.setting=std::clamp(effect.speed.value,.5f,2.f);b.speed=PhysicsEstimate::speeds[PhysicsEstimate::band(b.setting)];}
                if(effect.sizeChanged*4>=effect.events*3&&effect.size.n){b.size=std::clamp(effect.size.value,.5f,1.5f);}
                interacted=true;break;
            }
            if(modeledCubeInteraction(r.interactive)){
                b.used|=mask;if(gravityInteraction(r.interactive)){b.g=-b.g;b.implicit=false;}
                b.v=interactionVelocity(r.interactive,2.795f,b.g);b.ground=false;interacted=true;break;
            }
        }
        if(!interacted)switch(b.mode){
            case Mode::Ball:if(b.ground&&press){b.g=-b.g;b.v=std::clamp(learned.flipImpulse.estimate(-.8f,8),-3.f,3.f)*b.g;b.ground=false;b.implicit=false;}b.v+=acc(-.06f)*b.g;break;
            case Mode::Cube:if(b.ground&&down){b.v=impulse(2.795f)*b.g;b.ground=false;}b.v+=acc(-.06f)*b.g;break;
            case Mode::Robot:if(b.ground&&down){b.v=impulse(2.f)*b.g;b.ground=false;}b.v+=acc(down?.025f:-.06f)*b.g;break;
            case Mode::Ship:b.v=std::clamp(b.v+acc(down?.075f:-.055f)*b.g,-2.4f,2.4f);break;
            case Mode::Wave:b.v=(down?1.f:-1.f)*b.speed*b.g*std::clamp(learned.ratio[down].estimate(b.size<.8f?2.f:1.f,24),.5f,3.f);break;
            case Mode::Swing:if(press){b.g=-b.g;if(learned.flipImpulse.n>=5)b.v=std::clamp(learned.flipImpulse.estimate(b.v*b.g,12),-2.5f,2.5f)*b.g;}b.v=std::clamp(b.v+acc(-.065f)*b.g,-2.5f,2.5f);break;
            case Mode::Ufo:if(press)b.v=impulse(1.85f)*b.g;b.v+=acc(-.05f)*b.g;break;
            case Mode::Spider:
                if(b.ground&&press){
                    float best=1e9f,target=b.y;
                    for(auto const&r:rs)if(r.solid()&&b.x>=r.left&&b.x<=r.right){
                        float z=b.g>0?r.low(b.x,b.x)-body:r.high(b.x,b.x)+body;
                        float d=(z-b.y)*b.g;if(d>0&&d<best){best=d;target=z;}
                    }
                    if(best>=1e8f)return false;
                    b.y=oy=target;b.g=-b.g;b.v=0;b.implicit=false;
                }else b.v+=acc(-.06f)*b.g;
                break;
        }
        b.x+=b.speed;b.y+=b.v;b.ground=false;
        body=std::clamp(body,11.f*b.size,19.f*b.size);half=(b.mode==Mode::Wave?5.f:11.f)*b.size;
        Rect const* platform=nullptr;
        if(walking(b.mode)&&b.v*b.g<=.2f){
            float support=-1e9f;
            if(b.implicit&&(oy-b.baseline)*b.g>=-2.f&&(b.y-b.baseline)*b.g<=0)support=b.baseline*b.g;
            for(auto const& r:rs)if(auto surface=supportContact(r,ox,oy,b.x,b.y,b.g,half,body,wasGround))
                if(*surface>support){support=*surface;platform=&r;}
            if(support>-1e8f){b.y=support*b.g;b.v=0;b.ground=true;}
        }
        for(auto const&r:rs){
            if(r.isInteractive()||r.right<b.x-half-5||r.left>b.x+half+5)continue;
            if(&r!=platform&&r.overlaps(b.x,b.y,half,half))return false;
            if(r.hazard&&r.overlaps(b.x,b.y,half+3,half+3))cost+=.08f;
            if(world&&r.solid() && &r!=platform&&r.overlaps(b.x,b.y,half+2,half+2)){
                auto c=world->contact(r.objectId,b.mode,b.size);cost+=.08f*static_cast<float>(c.deaths)/(c.deaths+c.supports+4.f);
            }
        }
        if(wasGround&&!b.ground&&b.mode==Mode::Ball&&press)cost+=.05f;
        return true;
    }
    static State branch(std::array<DualBody,2> const& bodies,bool held,bool first,std::vector<Rect> const& rs,std::array<MistakeMemory,2> const* memory,int commitment,WorldKnowledge const* world,MistakeMemory const* single=nullptr){
        std::array<WorldMotion,modes*2> calibration{};
        if(world)for(unsigned i=0;i<modes;++i){calibration[i*2]=world->motion(static_cast<Mode>(i),1);calibration[i*2+1]=world->motion(static_cast<Mode>(i),.6f);}
        State initial{{init(bodies[0],rs,world),init(bodies[1],rs,world)},held};
        for(unsigned p=0;p<2;++p)initial.paths[p][0]={initial.b[p].x,initial.b[p].y};
        State best=initial;std::vector<State> beam{initial};
        int stepSize=std::max(stride,std::clamp(commitment,1,24));
        for(int i=0,spent=0;spent<horizon&&!beam.empty();++i,spent+=stepSize){
            std::vector<State> next;next.reserve(beam.size()*2);
            for(auto const& old:beam)for(bool down:{false,true}){
                if(i==0&&down!=first)continue;
                auto s=old;bool press=down&&!s.held;bool wave=s.b[0].mode==Mode::Wave||s.b[1].mode==Mode::Wave;
                if(down!=s.held){s.cost+=wave?1.1f+.24f*std::max(0,8-s.age):.22f;s.age=0;}s.held=down;
                if(single){auto const& b=s.b[0];s.cost+=single->penalty(b.x,b.y,b.v,b.mode,b.ground,b.g<0,down)*1.8f;}
                if(memory)for(unsigned p=0;p<2;++p){auto const& b=s.b[p];s.cost+=(*memory)[p].penalty(b.x,b.y,b.v,b.mode,b.ground,b.g<0,down)*1.8f;}
                bool safe=true;
                for(int t=0;t<std::min(stepSize,horizon-spent);++t){
                    bool a=step(s.b[0],down,press&&t==0,rs,s.cost,world,calibration),b=single?true:step(s.b[1],down,press&&t==0,rs,s.cost,world,calibration);
                    if(single)s.b[1]=s.b[0];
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
    static Prediction planSingle(DualBody const& b,bool held,std::vector<Rect> const& rs,MistakeMemory const* memory,float bias,int commitment,WorldKnowledge const* world){
        // The same beam can run one avatar; the second state mirrors it.
        std::array<DualBody,2> both{b,b};MistakeMemory empty;
        auto up=branch(both,held,false,rs,nullptr,commitment,world,memory?memory:&empty);
        auto down=branch(both,held,true,rs,nullptr,commitment,world,memory?memory:&empty);
        if(down.alive==up.alive)down.cost-=std::clamp(bias,-6.f,6.f);
        bool press=better(down,up);auto& a=press?down:up;auto& r=press?up:down;
        Prediction p;p.valid=p.approximate=true;p.held=press;p.horizon=horizon;p.safeTicks=a.alive;p.rejectedTicks=r.alive;
        p.path.assign(a.paths[0].begin(),a.paths[0].begin()+a.count);p.rejected.assign(r.paths[0].begin(),r.paths[0].begin()+r.count);return p;
    }
    static DualPlan plan(std::array<DualBody,2> const& b,bool held,std::vector<Rect> const& rs,std::array<MistakeMemory,2> const* memory=nullptr,float bias=0,int commitment=1,WorldKnowledge const* world=nullptr){
        auto up=branch(b,held,false,rs,memory,commitment,world),down=branch(b,held,true,rs,memory,commitment,world);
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
