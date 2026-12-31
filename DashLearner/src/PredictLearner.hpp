#pragma once
#include "LocalLearner.hpp"
#include "Teaching.hpp"
#include "MistakeMemory.hpp"
#include "WorldKnowledge.hpp"
#include <unordered_set>

namespace dash {
struct PPoint{float x=0,y=0;};
// All predictor velocities are world units per 1/240 second. The native
// progress counter uses two increments per full physics update, one per half.
struct PhysicsEstimate{
    float speed=311.58f/240.f,gravity=.958f/16.f,jump=11.18f/4.f,velocity=0,floor=0;
    float lastX=0,lastY=0,lastV=0,lastDt=1;
    int speedBand=1;
    Tick lastTick=-1,heldSince=-1;
    bool lastGround=false,hasFloor=false,hasAir=false,missReported=false,flipped=false;
    unsigned takeoffs=0,missed=0,gravitySamples=0,jumpSamples=0;
    static constexpr std::array<float,5> speeds{251.16f/240.f,311.58f/240.f,387.42f/240.f,468.f/240.f,576.f/240.f};
    static constexpr std::array<float,5> jumps{10.62f/4.f,11.18f/4.f,11.42f/4.f,11.23f/4.f,11.23f/4.f};
    static constexpr std::array<float,5> gravities{.940f/16.f,.958f/16.f,.957f/16.f,.961f/16.f,.961f/16.f};
    static int band(float setting){return setting<.8f?0:setting<1.f?1:setting<1.2f?2:setting<1.45f?3:4;}
    static bool validArc(float j,float g){return std::isfinite(j)&&std::isfinite(g)&&j>=2.1f&&j<=3.6f&&g>=.038f&&g<=.09f&&j*j/(2*g)>=42.f&&j*j/(2*g)<=95.f;}
    void reset(){lastTick=-1;hasFloor=false;hasAir=false;velocity=0;heldSince=-1;missReported=false;lastDt=1;lastV=0;}
    void setBand(int b){if(b==speedBand)return;speedBand=b;speed=speeds[b];gravity=gravities[b];jump=jumps[b];jumpSamples=gravitySamples=0;lastTick=-1;hasAir=false;}
    void observe(float x,float y,bool ground,bool held,Tick tick,float nativeVelocity,float nativeSpeed){
        setBand(band(nativeSpeed));
        if(ground){if(!hasFloor){floor=y;hasFloor=true;}else floor=std::min(floor,y);}
        if(lastTick>=0&&tick<=lastTick)return;
        // 1 native velocity unit = 60 world units/second; 240-Hz model => /4.
        float nativeV=nativeVelocity*.25f;
        bool nativeValid=std::isfinite(nativeV)&&std::abs(nativeV)<=20.f;
        float current=ground?0.f:(nativeValid?nativeV:velocity);
        if(lastTick>=0){
            float dt=static_cast<float>(tick-lastTick)*.5f;
            if(dt>=.5f&&dt<=8.f){
                float dx=(x-lastX)/dt,dy=(y-lastY)/dt;
                float nominal=speeds[speedBand];
                // Ignore duplicate positions, teleports and data from incorrect units.
                if(dx>nominal*.65f&&dx<nominal*1.35f)speed=.86f*speed+.14f*dx;
                bool smooth=dx>nominal*.5f&&dx<nominal*1.5f;
                if(!ground&&smooth){
                    float measured=dy-.5f*gravity*dt;
                    if(!nativeValid||std::abs(current-measured)>.65f)current=measured;
                    if(!lastGround&&hasAir){
                        float g=(lastV-current)/dt;
                        if(g>=.035f&&g<=.095f){
                            float blended=.9f*gravity+.1f*g;
                            if(validArc(jump,blended)){gravity=blended;++gravitySamples;}
                        }
                    }
                    if(lastGround&&dy>.35f&&dy<4.5f){
                        float j=current+gravity*dt;
                        if(validArc(j,gravity)){
                            float blended=.55f*jump+.45f*j;
                            if(validArc(blended,gravity)){jump=blended;++jumpSamples;++takeoffs;}
                        }
                        hasAir=false;
                    }else if(!lastGround)hasAir=true;
                }else if(ground)hasAir=false;
                lastDt=dt;
            }else hasAir=false;
        }
        if(ground&&held){
            if(heldSince<0)heldSince=tick;
            if(tick-heldSince>=20&&!missReported){++missed;missReported=true;}
        }else{heldSince=-1;missReported=false;}
        velocity=ground?0.f:std::clamp(current,-8.f,8.f);
        lastX=x;lastY=y;lastGround=ground;lastTick=tick;lastV=velocity;
    }
};
struct Prediction{
    bool held=false,valid=false,approximate=false;
    int horizon=180;
    int safeTicks=0,rejectedTicks=0;
    std::vector<PPoint> path,rejected,ballistic;
    float jumpHeight=0,jumpRange=0;
};
}
#include "DualPlanner.hpp"
#include "WavePlanner.hpp"
namespace dash {
class CubePlanner{
    static constexpr int stride=2,horizon=180,beamWidth=16,segments=horizon/stride;
    struct State{
        float x=0,y=0,v=0,cost=0;
        bool ground=false,held=false,first=false,orbArmed=false;
        float g=1.f;
        int survived=0;
        std::array<PPoint,segments+1> points{};
        unsigned count=1;
        std::uint64_t used=0;
    };
    static bool step(State& s,bool down,PhysicsEstimate const& p,std::vector<Rect> const& rects,float padding,MistakeMemory const* memory,float size,WorldKnowledge const* world,float bodyHalf){
        float oldY=s.y,oldX=s.x;bool wasGround=s.ground, jumped=down&&s.ground;float half=12.f*size;
        // A simulated interaction is one-shot per route; never a physical wall.
        // Held input can buffer a press until an orb enters activation range.
        bool activated=false;
        unsigned bit=0;
        for(auto const& r:rects){
            if(r.inactive||!modeledCubeInteraction(r.interactive))continue;
            if(bit>=64)break;
            auto mask=std::uint64_t(1)<<bit++;
            if((s.used&mask)||(!isPad(r.interactive)&&(!down||!s.orbArmed))||!r.activation(s.x,s.y))continue;
            s.used|=mask;if(gravityInteraction(r.interactive))s.g=-s.g;
            s.v=interactionVelocity(r.interactive,p.jump,s.g);
            if(world){auto learned=world->effect(r.objectId,Mode::Cube,size);if(learned.impulse.n>=2)s.v=learned.impulse.estimate(s.v*s.g,4)*s.g;}
            if(isOrb(r.interactive))s.orbArmed=false;s.ground=false;s.cost+=.35f;activated=true;break;
        }
        if(activated)jumped=true;
        else if(down&&s.ground){s.v=p.jump*s.g;s.ground=false;s.cost+=.85f;}
        s.x+=p.speed;s.y+=s.v;s.v=std::max(-3.75f,s.v*s.g-p.gravity)*s.g;
        s.ground=false;
        // Solid platforms have a walkable gravity-facing surface; contact
        // with a side/underside remains fatal. Slopes can carry an already
        // supported body upward without pretending a vertical wall is a ramp.
        float landing=p.hasFloor&&s.g==(p.flipped?-1.f:1.f)?p.floor*s.g:-1e8f;
        Rect const* support=nullptr;
        if(!jumped&&(s.v*s.g<=0||wasGround)){
            if(oldY*s.g<landing-1.5f||s.y*s.g>landing+.35f)landing=-1e8f;
            for(auto const& r:rects)if(auto surface=supportContact(r,oldX,oldY,s.x,s.y,s.g,half,bodyHalf,wasGround)){
                if(*surface>landing){landing=*surface;support=&r;}
            }
            if(landing>-1e7f){s.y=landing*s.g;s.v=0;s.ground=true;}
        }
        float extra=memory?memory->margin(s.x,s.y,Mode::Cube):0.f;
        for(auto const& r:rects){
            if(r.isInteractive())continue;
            if(r.hazard){
                if(r.shaped()){
                    if(r.overlaps(s.x,s.y,std::max(1.f,half+padding+extra),std::max(1.f,half+padding+extra)))return false;
                    continue;
                }
                // Approximate hazard hitbox: a conservative inset of the object's bounds.
                float ix=std::min(4.f,(r.right-r.left)*.13f),iy=std::min(3.f,(r.top-r.bottom)*.12f);
                if(s.x+half+padding+extra>r.left+ix&&s.x-half-padding-extra<r.right-ix){
                    if(s.y+half+padding+extra>r.bottom&&s.y-half-padding-extra<r.top-iy)return false;
                    float gap=s.y-half-r.top;
                    if(gap>0&&gap<9)s.cost+=(9-gap)*.008f;
                }
            }else{
                // Touching the top is allowed; an overlapping side or underside is fatal.
                // Do not grow a solid into its own legal landing surface.
                float solidX=std::min(bodyHalf-.6f,std::max(1.f,half-size+std::min(extra,2.f)));
                float solidY=std::min(bodyHalf-.8f,std::max(1.f,half-size));
                if(&r!=support&&r.overlaps(s.x,s.y,solidX,solidY))return false;
            }
        }
        ++s.survived;return true;
    }
    static std::uint64_t key(State const& s){
        auto y=static_cast<std::int64_t>(std::floor(s.y/3.f));
        auto v=static_cast<int>(std::clamp(std::floor((s.v+30.f)/.4f),0.f,150.f));
        return ((static_cast<std::uint64_t>(y+1000000)*152+v)*16+8*(s.g<0)+4*s.orbArmed+2*s.ground+s.held)^(s.used*0x9e3779b97f4a7c15ULL);
    }
    static bool better(State const& a,State const& b){
        if(a.survived!=b.survived)return a.survived>b.survived;
        return a.cost<b.cost;
    }
    static State branch(bool first,float x,float y,float v,bool grounded,bool held,PhysicsEstimate const& model,std::vector<Rect> const& rects,float padding,MistakeMemory const* memory,bool buffered,int commitment,float size,WorldKnowledge const* world,float bodyHalf){
        State initial;initial.x=x;initial.y=y;initial.v=v;initial.ground=grounded;initial.held=held;initial.g=model.flipped?-1.f:1.f;initial.orbArmed=held&&buffered;initial.first=first;initial.points[0]={x,y};
        State best=initial;std::vector<State> beam{initial};
        int stepSize=std::max(stride,std::clamp(commitment,1,24));
        for(int j=0,spent=0;spent<horizon&&!beam.empty();++j,spent+=stepSize){
            std::vector<State> next;next.reserve(beam.size()*2);
            for(auto const& old:beam)for(bool down:{false,true}){
                if(!j&&down!=first)continue;
                auto s=old;s.cost+=down?.045f:0.f;if(down!=old.held)s.cost+=.035f;if(down&&!old.held)s.orbArmed=true;if(!down)s.orbArmed=false;s.held=down;
                if(memory)s.cost+=memory->penalty(s.x,s.y,s.v,Mode::Cube,s.ground,s.g<0,down)*1.8f;
                bool alive=true;
                for(int k=0;k<std::min(stepSize,horizon-spent);++k)if(!step(s,down,model,rects,padding,memory,size,world,bodyHalf)){alive=false;break;}
                if(s.count<s.points.size())s.points[s.count++]={s.x,s.y};
                if(better(s,best))best=s;
                if(alive)next.push_back(s);
            }
            std::sort(next.begin(),next.end(),better);
            beam.clear();std::unordered_set<std::uint64_t> used;
            for(auto const& s:next)if(used.insert(key(s)).second){beam.push_back(s);if(beam.size()==beamWidth)break;}
        }
        return best;
    }
public:
    static constexpr int horizonTicks=horizon;
    static std::vector<PPoint> freeArc(float x,float y,bool ground,PhysicsEstimate const& p){
        std::vector<PPoint> arc{{x,y}};float baseline=ground?y:p.floor;
        float g=p.flipped?-1.f:1.f;float v=ground?p.jump*g:p.velocity;
        for(int t=1;t<=horizon;++t){
            x+=p.speed;y+=v;v=std::clamp(v-p.gravity*g,-3.75f,3.75f);
            if(v*g<0&&(y-baseline)*g<=0){arc.push_back({x,baseline});break;}
            if(t%2==0)arc.push_back({x,y});
        }
        return arc;
    }
    Prediction plan(float x,float y,bool grounded,bool held,PhysicsEstimate const& model,std::vector<Rect> const& all,float padding=0,MistakeMemory const* memory=nullptr,float bias=0,bool buffered=false,int commitment=1,float size=1.f,WorldKnowledge const* world=nullptr)const{
        size=std::clamp(size,.5f,1.5f);
        float bodyHalf=15.f*size;
        if(world)bodyHalf=std::clamp(world->motion(Mode::Cube,size).landing.estimate(bodyHalf,8),13.f*size,18.f*size);
        auto up=branch(false,x,y,model.velocity,grounded,held,model,all,padding,memory,buffered,commitment,size,world,bodyHalf);
        auto down=branch(true,x,y,model.velocity,grounded,held,model,all,padding,memory,buffered,commitment,size,world,bodyHalf);
        if(up.survived==down.survived)down.cost-=bias;
        bool press=better(down,up);auto const& a=press?down:up;auto const& b=press?up:down;
        Prediction p;p.held=press;p.valid=true;p.safeTicks=a.survived;p.rejectedTicks=b.survived;
        p.path.assign(a.points.begin(),a.points.begin()+a.count);
        p.rejected.assign(b.points.begin(),b.points.begin()+b.count);
        p.ballistic=freeArc(x,y,grounded,model);
        if(grounded&&!p.ballistic.empty()){
            p.jumpRange=p.ballistic.back().x-x;
            for(auto q:p.ballistic)p.jumpHeight=std::max(p.jumpHeight,(q.y-y)*(model.flipped?-1.f:1.f));
        }
        return p;
    }
};
// Short rollouts with constant input; explicitly estimates, not native simulation.
class ModeTrajectory {
    static std::pair<std::vector<PPoint>,int> trace(Mode mode,float x,float y,float v,float speed,bool ground,bool flipped,bool wasHeld,bool down,float size,std::vector<Rect> const& rects){
        constexpr int horizon=100;
        std::vector<PPoint> points{{x,y}};
        float g=flipped?-1.f:1.f, half=(mode==Mode::Wave?5.f:11.f)*size;
        bool press=down&&!wasHeld;
        int alive=0;
        std::unordered_set<std::size_t> used;
        for(int t=0;t<horizon;++t){
            float ox=x,oy=y;bool teleport=false,wasGround=ground;
            switch(mode){
            case Mode::Wave:v=(down?1.f:-1.f)*g*speed*(size<.8f?2.f:1.f);break;
            case Mode::Ship:v=std::clamp(v+(down?.075f:-.055f)*g,-2.2f,2.2f);break;
            case Mode::Swing:if(press&&t==0)g=-g;v=std::clamp(v-.065f*g,-2.5f,2.5f);break;
            case Mode::Ball:if(ground&&down){g=-g;v=-.8f*g;ground=false;}v-=.06f*g;break;
            case Mode::Spider:
                if(ground&&down){
                    float target=0,best=1e9f;
                    for(auto const& r:rects)if(r.solid()&&x>=r.left&&x<=r.right){
                        float z=g>0?r.low(x,x)-half:r.high(x,x)+half;
                        float d=(z-y)*g;if(d>0&&d<best){best=d;target=z;}
                    }
                    if(best<1e8f){y=target;g=-g;v=0;teleport=true;ground=true;points.push_back({x,y});}
                    else return {points,alive};
                }else v-=.06f*g;
                break;
            case Mode::Ufo:if(press&&t==0)v=1.85f*g;v-=.05f*g;break;
            case Mode::Robot:
                if(ground&&down){v=2.0f*g;ground=false;}
                v+=(down&&t<26?.025f:-.06f)*g;break;
            case Mode::Cube:if(ground&&down){v=2.795f*g;ground=false;}v-=.06f*g;break;
            }
            if(mode==Mode::Cube&&!flipped){
                for(std::size_t i=0;i<rects.size();++i){
                    auto const& r=rects[i];float impulse=cubeImpulse(r.interactive,2.795f);
                    if(!impulse||used.contains(i)||(!isPad(r.interactive)&&!down)||!r.activation(x,y,half))continue;
                    v=impulse;ground=false;used.insert(i);break;
                }
            }
            x+=speed;if(!teleport)y+=v;
            bool hit=false,land=false;
            Rect const* platform=nullptr;
            bool canLand=mode==Mode::Cube||mode==Mode::Robot||mode==Mode::Ball||mode==Mode::Spider;
            float support=-1e9f;
            if(canLand&&!teleport&&v*g<=.2f){
                for(auto const& r:rects)if(auto h=supportContact(r,ox,oy,x,y,g,half,15.f*size,wasGround))
                    if(*h>support){support=*h;platform=&r;}
                if(platform){y=support*g;v=0;land=true;}
            }
            for(auto const& r:rects){
                if(r.isInteractive()||&r==platform)continue;
                if(r.overlaps(x,y,half,half)){hit=true;break;}
            }
            ground=land||teleport;
            if(hit){points.push_back({x,y});break;}
            ++alive;if(t%2==0||t==horizon-1)points.push_back({x,y});
        }
        return {std::move(points),alive};
    }
public:
    static Prediction preview(Mode mode,float x,float y,float nativeV,float setting,bool ground,bool flipped,bool held,float size,std::vector<Rect> const& rects){
        Prediction p;p.held=held;p.valid=true;p.approximate=true;p.horizon=100;
        auto speed=PhysicsEstimate::speeds[PhysicsEstimate::band(setting)];
        auto a=trace(mode,x,y,nativeV*.25f,speed,ground,flipped,held,held,size,rects);
        auto b=trace(mode,x,y,nativeV*.25f,speed,ground,flipped,held,!held,size,rects);
        p.path=std::move(a.first);p.safeTicks=a.second;p.rejected=std::move(b.first);p.rejectedTicks=b.second;
        return p;
    }
};
// Beam searches switch sequences rather than committing to one long hold.
class FlightPlanner {
    static constexpr int stride=4,horizon=80,width=14;
    struct State{
        float x=0,y=0,v=0,cost=0;bool held=false;
        int alive=0;std::vector<PPoint> path;
    };
    static bool better(State const& a,State const& b){
        if(a.alive!=b.alive)return a.alive>b.alive;
        return a.cost<b.cost;
    }
    static State branch(Mode mode,float x,float y,float v,float speed,bool flipped,bool button,bool first,float size,std::vector<Rect> const& rects,float rise,float fall,MistakeMemory const* memory,int commitment){
        float g=flipped?-1.f:1.f,half=(mode==Mode::Wave?5.f:10.f)*size;
        State init{x,y,v,0,button,0,{{x,y}}},best=init;
        std::vector<State> beam{init};
        int stepSize=std::max(stride,std::clamp(commitment,1,24));
        for(int j=0,spent=0;spent<horizon&&!beam.empty();++j,spent+=stepSize){
            std::vector<State> next;next.reserve(beam.size()*2);
            for(auto const& old:beam)for(bool hold:{false,true}){
                if(j==0&&hold!=first)continue;
                auto s=old;s.cost+=hold!=s.held?.16f:0;s.held=hold;
                if(memory)s.cost+=memory->penalty(s.x,s.y,s.v,mode,false,flipped,hold)*1.8f;
                bool alive=true;
                for(int t=0;t<std::min(stepSize,horizon-spent);++t){
                    s.v=mode==Mode::Wave?(hold?1.f:-1.f)*speed*g*(size<.8f?2.f:1.f):
                        std::clamp(s.v+(hold?rise:-fall)*g,-2.4f,2.4f);
                    s.x+=speed;s.y+=s.v;float below=90,above=90;
                    float extra=memory?memory->margin(s.x,s.y,mode):0.f;
                    for(auto const& r:rects){
                        if(r.isInteractive())continue;
                        if(r.right<s.x-half-extra||r.left>s.x+half+extra)continue;
                        float margin=r.hazard?extra:std::min(extra,1.f);
                        if(r.overlaps(s.x,s.y,half+margin,half+margin)){alive=false;break;}
                        float low=r.low(s.x-half,s.x+half),high=r.high(s.x-half,s.x+half);
                        if(high<=s.y)below=std::min(below,s.y-high);
                        if(low>=s.y)above=std::min(above,low-s.y);
                    }
                    if(!alive)break;
                    // Favor clearance and a relatively centred line; modestly prefer
                    // staying near the current height if the passage has no walls.
                    s.cost+=std::max(0.f,half+8.f-std::min(below,above))*.018f;
                    s.cost+=std::abs(s.y-y)*.0005f;
                    ++s.alive;
                }
                s.path.push_back({s.x,s.y});
                if(better(s,best))best=s;
                if(alive)next.push_back(std::move(s));
            }
            std::sort(next.begin(),next.end(),better);beam.clear();
            std::unordered_set<std::uint64_t> seen;
            for(auto& s:next){
                auto k=(static_cast<std::uint64_t>(static_cast<int64_t>(std::floor(s.y/3.f))+1000000)*32+static_cast<int>(std::clamp(std::floor((s.v+4.f)*3.f),0.f,31.f)))*2+s.held;
                if(seen.insert(k).second){beam.push_back(std::move(s));if(beam.size()>=width)break;}
            }
        }
        return best;
    }
public:
    static Prediction plan(Mode mode,float x,float y,float nativeV,float setting,bool flipped,bool held,float size,std::vector<Rect> const& rects,float rise=.075f,float fall=.055f,float bias=0,MistakeMemory const* memory=nullptr,int commitment=1){
        float speed=PhysicsEstimate::speeds[PhysicsEstimate::band(setting)],v=std::clamp(nativeV*.25f,-3.f,3.f);
        auto up=branch(mode,x,y,v,speed,flipped,held,false,size,rects,rise,fall,memory,commitment);
        auto down=branch(mode,x,y,v,speed,flipped,held,true,size,rects,rise,fall,memory,commitment);
        if(up.alive==down.alive){down.cost-=std::clamp(bias,-12.f,12.f)*.6f;}
        bool press=better(down,up);auto& a=press?down:up;auto& b=press?up:down;
        Prediction p;p.valid=true;p.approximate=true;p.held=press;p.horizon=horizon;
        p.safeTicks=a.alive;p.rejectedTicks=b.alive;p.path=std::move(a.path);p.rejected=std::move(b.path);
        return p;
    }
};
// V3 uses a real-motion-calibrated cube planner; other modes use the existing
// local sensor learner as a fallback, with its own independent saved values.
class PredictLearner : public LocalLearner {
    CubePlanner planner;
    WaveMotion waveMotion;
    Tick planTick=-1;
    bool inCube=false;
    float shipRise=.075f,shipFall=.055f,shipLastV=0;
    Tick shipTick=-1;bool shipLastHeld=false;
    float troubleX=-100000.f;
    unsigned repeated=0;
    std::array<float,6> risk{};
    unsigned family=0;
    float familyX=-100000.f;
    std::unordered_set<unsigned> activated;
    unsigned pendingInteraction=0;
    float pendingV=0,pendingImpulse=0;
    bool pendingGravity=false,pendingFlipped=false,actualOrbArmed=false,lastActualHeld=false;
    Tick pendingTick=-1;
    static unsigned pattern(Rect const& r){return (r.top-r.bottom>35?3:0)+(r.right-r.left>65?2:r.right-r.left>32?1:0);}
public:
    TeachingMemory teacher,practice;
    WorldKnowledge world;
    std::array<MistakeMemory,2> dualMistakes;
    Prediction secondaryPrediction;
    bool dualActive=false;
    MistakeMemory mistakes;
    PhysicsEstimate physics;
    Prediction prediction;
    int planned=0;
    bool planning=false;
    std::vector<Rect> visible;
    explicit PredictLearner(std::uint32_t seed=std::random_device{}()):LocalLearner(seed){}
    void setDual(bool value){
        if(value==dualActive)return;dualActive=value;waveMotion.reset();resetAction();inCube=false;planning=false;planTick=-1;shipTick=-1;physics.reset();prediction={};secondaryPrediction={};pendingInteraction=0;actualOrbArmed=lastActualHeld=false;mistakes.begin();for(auto& m:dualMistakes)m.begin();
    }
    bool driveDual(SensorMap const& map,std::array<DualBody,2> const& b,bool button,Tick tick,float percent,int commitment=1){
        setDual(true);noteBest(percent,tick);positive=percent+burstBonus;planning=true;current=b[0].mode;
        if(planTick<0||tick-planTick>=8||commitment>2||!prediction.valid){
            planTick=tick;++planned;float left=std::min(b[0].x,b[1].x),right=std::max(b[0].x,b[1].x);visible=map.nearby(left,55,right-left+260);
            float bias=0;for(unsigned i=0;i<2;++i){auto const& a=b[i];auto s=map.sample(a.x,a.y,a.nativeV,a.setting,a.ground,a.flipped,button,a.mode);bias+=dualMistakes[i].generalPenalty(s,false)-dualMistakes[i].generalPenalty(s,true);}
            auto p=DualPlanner::plan(b,button,visible,&dualMistakes,bias,commitment,&world);prediction=std::move(p.first);secondaryPrediction=std::move(p.second);
        }
        held=prediction.held;return held;
    }
    void selectDual(bool down){for(auto p:{&prediction,&secondaryPrediction})if(p->valid&&p->held!=down){std::swap(p->path,p->rejected);std::swap(p->safeTicks,p->rejectedTicks);p->held=down;}held=down;}
    void observeDual(unsigned i,Sense const& s,DualBody const& b,bool down,Tick tick){dualMistakes[i].observe(s,b.x,b.y,b.nativeV*.25f,b.ground,b.flipped,down,tick,prediction.valid?std::max(0,prediction.safeTicks-static_cast<int>(std::max<Tick>(0,tick-planTick)/2)):0);}
    void outcomeDual(unsigned i,float x,float y,Mode mode,Tick tick,bool won,unsigned cause,int object){dualMistakes[i].finish(x,y,mode,tick,won,cause,object);}
    void begin(bool partial=false){world.resetTrack();setDual(false);waveMotion.reset();for(auto& m:dualMistakes)m.begin();LocalLearner::begin(partial);mistakes.begin();physics.reset();prediction={};planTick=-1;shipTick=-1;inCube=false;planned=0;planning=false;familyX=-100000.f;visible.clear();activated.clear();pendingInteraction=0;pendingTick=-1;actualOrbArmed=lastActualHeld=false;}
    bool drive(SensorMap const& map,Sense const& s,float x,float y,bool ground,bool flipped,bool button,Tick tick,float percent,float nativeVelocity,float nativeSpeed,float vehicleSize=1.f,int commitment=1){
        setDual(false);
        bool cube=s.mode==Mode::Cube;
        if(!cube){
            if(inCube){resetAction();running=true;nextDecision=tick;held=false;physics.reset();pendingInteraction=0;}
            inCube=false;planning=false;visible=map.nearby(x,35,300);
            if(s.mode==Mode::Wave||s.mode==Mode::Ship){
                noteBest(percent,tick);positive=percent+burstBonus;
                if(current!=s.mode){resetAction();current=s.mode;planTick=-1;shipTick=-1;waveMotion.reset();}
                if(s.mode==Mode::Wave)waveMotion.observe(x,y,nativeSpeed,vehicleSize,flipped,button,tick);
                if(s.mode==Mode::Ship){
                    float vv=nativeVelocity*.25f;
                    if(shipTick>=0&&tick>shipTick&&tick-shipTick<=8&&button==shipLastHeld){
                        float change=(vv-shipLastV)*2.f/(tick-shipTick)*(flipped?-1.f:1.f)*(button?1.f:-1.f);
                        if(change>.015f&&change<.20f){auto& a=button?shipRise:shipFall;a=.96f*a+.04f*change;}
                    }
                    if(tick>shipTick){shipTick=tick;shipLastV=vv;shipLastHeld=button;}
                }
                if(planTick<0||tick-planTick>=(s.mode==Mode::Wave?2:8)||commitment>2||!prediction.valid){
                    planTick=tick;
                    float bias=binaryTransferBias(s)
                        +mistakes.generalPenalty(s,false)-mistakes.generalPenalty(s,true);
                    auto learned=world.motion(s.mode,vehicleSize);
                    if(s.mode==Mode::Wave){
                        float ratio=learned.ratio[button].estimate(waveMotion.ratio,32);
                        float speed=learned.speed[PhysicsEstimate::band(nativeSpeed)].estimate(waveMotion.speed,32);
                        prediction=WavePlanner::plan(x,y,std::clamp(speed,.5f,4.f),std::clamp(ratio,.5f,3.f),flipped,button,vehicleSize,waveMotion.age(tick),visible,&mistakes,bias,commitment);
                    }else prediction=FlightPlanner::plan(s.mode,x,y,nativeVelocity,nativeSpeed,flipped,button,vehicleSize,visible,
                        std::clamp(learned.acceleration[1].estimate(shipRise,32),.025f,.18f),std::clamp(-learned.acceleration[0].estimate(-shipFall,32),.025f,.18f),bias,&mistakes,commitment);
                }
                held=prediction.held;return held;
            }
            if(current!=s.mode){resetAction();current=s.mode;planTick=-1;prediction={};}
            noteBest(percent,tick);positive=percent+burstBonus;planning=true;
            if(planTick<0||tick-planTick>=4||commitment>2||!prediction.valid){
                planTick=tick;++planned;
                float bias=binaryTransferBias(s)+mistakes.generalPenalty(s,false)-mistakes.generalPenalty(s,true);
                prediction=DualPlanner::planSingle({x,y,nativeVelocity,nativeSpeed,vehicleSize,s.mode,ground,flipped},button,visible,&mistakes,bias,commitment,&world);
            }
            held=prediction.held;return held;
        }
        if(!inCube){resetAction();running=true;nextDecision=tick;held=false;physics.reset();planTick=-1;inCube=true;}
        if(pendingInteraction&&tick>pendingTick){
            float v=nativeVelocity*.25f;
            bool moved=pendingGravity?flipped!=pendingFlipped:pendingImpulse>0?(v>1.f&&v-pendingV>.45f):(v<-.8f&&pendingV-v>.45f);
            if(moved){activated.insert(pendingInteraction);pendingInteraction=0;actualOrbArmed=false;planTick=-1;}
            else if(tick-pendingTick>8)pendingInteraction=0;
        }
        if(physics.flipped!=flipped){physics.reset();physics.flipped=flipped;planTick=-1;}
        float g=flipped?-1.f:1.f;
        bool hadFloor=physics.hasFloor;float knownFloor=physics.floor;
        physics.observe(x,y*g,ground,button,tick,nativeVelocity*g,nativeSpeed);
        if(ground){
            // Grounded on an indexed object is not evidence of an infinite
            // implicit floor at that height (especially a StartPos).
            float size=std::clamp(vehicleSize,.5f,1.5f);
            for(auto const& r:map.nearby(x,18*size,18*size)){
                if(auto hit=supportContact(r,x,y,x,y,g,12*size,15*size,true);hit&&std::abs(*hit-y*g)<=1.5f){
                    physics.hasFloor=hadFloor;physics.floor=knownFloor;break;
                }
            }
        }
        bool wasPlanning=planning;planning=true;
        if(planning&&!wasPlanning){resetAction();running=true;nextDecision=tick;}
        noteBest(percent,tick);positive=percent+burstBonus;
        if(!planning)return LocalLearner::decide(s,x,tick,percent);
        if(planTick<0||tick-planTick>=(s.interactiveDistance<25.f?2:4)||commitment>2){
            auto model=physics;model.floor*=g;model.velocity*=g;model.flipped=flipped;planTick=tick;++planned;
            auto learned=world.motion(Mode::Cube,vehicleSize);
            model.speed=std::clamp(learned.speed[model.speedBand].estimate(model.speed,40),model.speed*.8f,model.speed*1.2f);
            auto grav=std::clamp(-learned.acceleration[0].estimate(-model.gravity,60),.038f,.09f);
            auto jump=std::clamp(learned.impulse.estimate(model.jump,10),2.1f,3.6f);
            if(PhysicsEstimate::validArc(jump,grav)){model.gravity=grav;model.jump=jump;}
            visible=map.nearby(x,50,std::max(230.f,model.speed*(CubePlanner::horizonTicks+5.f)+35.f));
            float nextX=1e9f;unsigned kind=0;
            for(auto const& r:visible)if(r.hazard&&r.right>=x&&r.left<nextX){nextX=r.left;kind=pattern(r);}
            if(nextX<1e8f){
                if(familyX> -99999.f&&nextX>familyX+20.f&&x>familyX+10.f)risk[family]=std::max(-1.f,risk[family]-.03f);
                family=kind;familyX=nextX;
            }
            float pad=risk[family];
            if(repeated>=2&&std::abs(x-troubleX)<180){
                // Re-evaluate the failed vicinity using several cautious model variants.
                constexpr float variations[]={0.f,1.2f,-1.1f,2.2f,-2.f};
                pad+=variations[repeated%5];
                model.jump*=1.f+.025f*variations[repeated%5];
            }
            float bias=binaryTransferBias(s)
                +mistakes.generalPenalty(s,false)-mistakes.generalPenalty(s,true);
            auto remaining=visible;
            std::erase_if(remaining,[&](auto const& r){return r.identity&&activated.contains(r.identity);});
            prediction=planner.plan(x,y,ground,button,model,remaining,pad,&mistakes,bias,actualOrbArmed,commitment,vehicleSize,&world);

        }
        held=prediction.held;current=s.mode;return held;
    }
    // Actual execution, including human imitation overrides, is recorded rather than the hypothetical plan.
    void observeActual(Sense const& s,float x,float y,float nativeV,bool ground,bool flipped,bool down,Tick tick){
        int safe=prediction.valid?std::max(0,prediction.safeTicks-static_cast<int>(std::max<Tick>(0,tick-planTick)/2)):0;
        mistakes.observe(s,x,y,nativeV*.25f,ground,flipped,down,tick,safe);
        if(down&&!lastActualHeld)actualOrbArmed=true;if(!down)actualOrbArmed=false;lastActualHeld=down;
        if(s.mode==Mode::Cube&&!pendingInteraction){
            for(auto const& r:visible){
                float impulse=interactionVelocity(r.interactive,physics.jump,flipped?-1.f:1.f);
                if(!r.identity||activated.contains(r.identity)||!modeledCubeInteraction(r.interactive)||(!isPad(r.interactive)&&(!down||!actualOrbArmed))||!r.activation(x,y))continue;
                pendingInteraction=r.identity;pendingV=nativeV*.25f;pendingImpulse=impulse;pendingGravity=gravityInteraction(r.interactive);pendingFlipped=flipped;pendingTick=tick;break;
            }
        }
    }
    bool avoid(Sense const& s,float x,float y,float nativeV,bool ground,bool flipped,bool proposed,bool alternative) {
        float localRisk=mistakes.penalty(x,y,nativeV*.25f,s.mode,ground,flipped,proposed);
        float a=localRisk+mistakes.generalPenalty(s,proposed);
        float b=mistakes.penalty(x,y,nativeV*.25f,s.mode,ground,flipped,alternative)+mistakes.generalPenalty(s,alternative);
        // Evidence can veto outdated demonstrations, but never deliberately select
        // a path the model predicts will hit within the next few steps.
        if(proposed==alternative||localRisk<2.f||a<2.2f||a-b<1.6f)return false;
        if(prediction.valid){
            int alt=prediction.held==alternative?prediction.safeTicks:prediction.rejectedTicks;
            int original=prediction.held==proposed?prediction.safeTicks:prediction.rejectedTicks;
            if(alt<12||alt<std::min(40,original))return false;
        }
        ++mistakes.avoided;return true;
    }
    bool rejectDemo(Sense const& s,float x,float y,float nativeV,bool ground,bool flipped,bool proposed,bool planned){
        // Demonstration is a suggestion, not a command. A known failed
        // takeoff should lose to a safe wait even if the old teacher held.
        if(s.mode==Mode::Cube&&ground&&proposed&&!planned&&
            mistakes.penalty(x,y,nativeV*.25f,s.mode,ground,flipped,true)>=2.f&&
            (!prediction.valid||prediction.safeTicks>=12)){++mistakes.avoided;return true;}
        if(proposed!=planned&&prediction.valid&&prediction.safeTicks>=12&&prediction.rejectedTicks<12)return true;
        // A short noisy teaching reversal cannot override a similarly safe wave plan.
        if(s.mode==Mode::Wave&&proposed!=planned&&prediction.valid&&prediction.safeTicks>=prediction.rejectedTicks&&waveMotion.age(waveMotion.tick)<6&&proposed!=waveMotion.held&&planned==waveMotion.held)return true;
        return avoid(s,x,y,nativeV,ground,flipped,proposed,planned);
    }
    void outcome(float x,float y,Mode mode,Tick tick,bool won,unsigned cause,int object){
        mistakes.finish(x,y,mode,tick,won,cause,object);
    }
    void importKnowledge(std::filesystem::path own){world.import(own);LocalLearner::importKnowledge(own);mistakes.import(own);for(unsigned i=0;i<2;++i){auto p=own;p+=i?".dual2":".dual1";dualMistakes[i].import(p);}}
    bool finish(Score score,bool won,float x){
        if(!running)return false;
        if(!won&&inCube){
            repeated=std::abs(x-troubleX)<35?repeated+1:1;troubleX=x;
            if(planning&&prediction.safeTicks>5)risk[family]=std::clamp(risk[family]+.18f,-1.f,3.f);
        }
        bool improved=LocalLearner::finish(score,won,x);
        positive=std::max(0.f,score.percent)+burstBonus+(won?(segmentRun?5.f:15.f):0.f);
        return improved;
    }
    void abort(){world.resetTrack();setDual(false);waveMotion.reset();LocalLearner::abort();mistakes.begin();physics.reset();prediction={};planning=false;}
    bool save(std::filesystem::path const& path)const{
        if(!LocalLearner::save(path)||!mistakes.save(path)||!world.save(path))return false;
        for(unsigned i=0;i<2;++i){auto p=path;p+=i?".dual2":".dual1";if(!dualMistakes[i].save(p))return false;}
        auto teachPath=path;teachPath+=".teach";if(!teacher.save(teachPath))return false;
        auto practicePath=path;practicePath+=".practice";if(!practice.save(practicePath))return false;
        auto target=path;target+=".physics";auto tmp=target;tmp+=".tmp";auto backup=target;backup+=".bak";
        std::ofstream out(tmp,std::ios::trunc);if(!out)return false;
        out.precision(10);out<<"PREDICT2 "<<physics.speed<<' '<<physics.gravity<<' '<<physics.jump<<' '<<physics.jumpSamples<<' '<<physics.gravitySamples<<' '<<physics.speedBand<<' '<<troubleX<<' '<<repeated;
        for(float r:risk)out<<' '<<r;
        out<<'\n';out.close();if(!out)return false;
        std::error_code ec;std::filesystem::remove(backup,ec);ec.clear();bool had=std::filesystem::exists(target,ec);if(ec)return false;
        if(had){std::filesystem::rename(target,backup,ec);if(ec)return false;}
        std::filesystem::rename(tmp,target,ec);if(ec){if(had){std::error_code restore;std::filesystem::rename(backup,target,restore);}return false;}
        std::filesystem::remove(backup,ec);return true;
    }
    bool load(std::filesystem::path const& path){
        if(!LocalLearner::load(path)||!mistakes.load(path)||!world.load(path))return false;
        for(unsigned i=0;i<2;++i){auto p=path;p+=i?".dual2":".dual1";if(!dualMistakes[i].load(p))return false;}
        auto teachPath=path;teachPath+=".teach";if(!teacher.load(teachPath))return false;
        auto practicePath=path;practicePath+=".practice";if(!practice.load(practicePath))return false;
        auto target=path;target+=".physics";std::ifstream in(target);
        if(!in)return !std::filesystem::exists(target);
        std::string magic;float v,g,j,x;unsigned js,gs,r;int band=1;std::array<float,6> rs{};
        if(!(in>>magic))return false;
        // PREDICT1 used incompatible progress units. Keep brain/history/demo,
        // but discard the old calibration and collision margins automatically.
        if(magic=="PREDICT1")return true;
        if(magic!="PREDICT2"||!(in>>v>>g>>j>>js>>gs>>band>>x>>r)||band<0||band>=5||
           !std::isfinite(v)||v<PhysicsEstimate::speeds[band]*.65f||v>PhysicsEstimate::speeds[band]*1.35f||
           !PhysicsEstimate::validArc(j,g)||!std::isfinite(x))return false;
        for(auto& q:rs)if(!(in>>q)||!std::isfinite(q)||q< -1||q>3)return false;
        physics.speed=v;physics.gravity=g;physics.jump=j;physics.speedBand=band;physics.jumpSamples=js;physics.gravitySamples=gs;troubleX=x;repeated=r;risk=rs;return true;
    }
};
}
