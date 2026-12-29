#pragma once
#include "LocalLearner.hpp"
#include "Teaching.hpp"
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
    bool lastGround=false,hasFloor=false,hasAir=false,missReported=false;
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
    bool held=false,valid=false;
    int safeTicks=0,rejectedTicks=0;
    std::vector<PPoint> path,rejected,ballistic;
    float jumpHeight=0,jumpRange=0;
};
class CubePlanner{
    static constexpr int stride=2,horizon=180,beamWidth=16,segments=horizon/stride;
    struct State{
        float x=0,y=0,v=0,cost=0;
        bool ground=false,held=false,first=false;
        int survived=0;
        std::array<PPoint,segments+1> points{};
        unsigned count=1;
    };
    static bool step(State& s,bool down,PhysicsEstimate const& p,std::vector<Rect> const& rects,float padding){
        float oldY=s.y;constexpr float half=12.f,bodyHalf=15.f;
        if(down&&s.ground){s.v=p.jump;s.ground=false;s.cost+=.85f;}
        s.x+=p.speed;s.y+=s.v;s.v=std::max(-3.75f,s.v-p.gravity);
        s.ground=false;
        // A surface can support the cube only when approached from above.
        float landing=p.hasFloor?p.floor:-1e8f;
        if(s.v<=0){
            for(auto const& r:rects)if(!r.hazard&&s.x+half>r.left&&s.x-half<r.right&&
                oldY-bodyHalf>=r.top-1.4f&&s.y-bodyHalf<=r.top)
                landing=std::max(landing,r.top+bodyHalf);
            if(s.y<=landing&&oldY>=landing-2.f){s.y=landing;s.v=0;s.ground=true;}
        }
        for(auto const& r:rects){
            if(r.hazard){
                // Approximate hazard hitbox: a conservative inset of the object's bounds.
                float ix=std::min(4.f,(r.right-r.left)*.13f),iy=std::min(3.f,(r.top-r.bottom)*.12f);
                if(s.x+half+padding>r.left+ix&&s.x-half-padding<r.right-ix){
                    if(s.y+half+padding>r.bottom&&s.y-half-padding<r.top-iy)return false;
                    float gap=s.y-half-r.top;
                    if(gap>0&&gap<9)s.cost+=(9-gap)*.008f;
                }
            }else{
                // Touching the top is allowed; an overlapping side or underside is fatal.
                if(s.x+half-1>r.left&&s.x-half+1<r.right&&
                    s.y+half-1>r.bottom&&s.y-half+1<r.top)return false;
            }
        }
        ++s.survived;return true;
    }
    static std::uint64_t key(State const& s){
        auto y=static_cast<std::int64_t>(std::floor(s.y/3.f));
        auto v=static_cast<int>(std::clamp(std::floor((s.v+30.f)/.4f),0.f,150.f));
        return (static_cast<std::uint64_t>(y+1000000)*152+v)*4+2*s.ground+s.held;
    }
    static bool better(State const& a,State const& b){
        if(a.survived!=b.survived)return a.survived>b.survived;
        return a.cost<b.cost;
    }
    static State branch(bool first,float x,float y,float v,bool grounded,bool held,PhysicsEstimate const& model,std::vector<Rect> const& rects,float padding){
        State initial;initial.x=x;initial.y=y;initial.v=v;initial.ground=grounded;initial.held=held;initial.first=first;initial.points[0]={x,y};
        State best=initial;std::vector<State> beam{initial};
        for(int j=0;j<segments&&!beam.empty();++j){
            std::vector<State> next;next.reserve(beam.size()*2);
            for(auto const& old:beam)for(bool down:{false,true}){
                if(!j&&down!=first)continue;
                auto s=old;s.cost+=down?.045f:0.f;if(down!=old.held)s.cost+=.035f;s.held=down;
                bool alive=true;
                for(int k=0;k<stride;++k)if(!step(s,down,model,rects,padding)){alive=false;break;}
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
        float v=ground?p.jump:p.velocity;
        for(int t=1;t<=horizon;++t){
            x+=p.speed;y+=v;v=std::max(-3.75f,v-p.gravity);
            if(v<0&&y<=baseline){arc.push_back({x,baseline});break;}
            if(t%2==0)arc.push_back({x,y});
        }
        return arc;
    }
    Prediction plan(float x,float y,bool grounded,bool held,PhysicsEstimate const& model,std::vector<Rect> const& all,float padding=0)const{
        auto up=branch(false,x,y,model.velocity,grounded,held,model,all,padding);
        auto down=branch(true,x,y,model.velocity,grounded,held,model,all,padding);
        bool press=better(down,up);auto const& a=press?down:up;auto const& b=press?up:down;
        Prediction p;p.held=press;p.valid=true;p.safeTicks=a.survived;p.rejectedTicks=b.survived;
        p.path.assign(a.points.begin(),a.points.begin()+a.count);
        p.rejected.assign(b.points.begin(),b.points.begin()+b.count);
        p.ballistic=freeArc(x,y,grounded,model);
        if(grounded&&!p.ballistic.empty()){
            p.jumpRange=p.ballistic.back().x-x;
            for(auto q:p.ballistic)p.jumpHeight=std::max(p.jumpHeight,q.y-y);
        }
        return p;
    }
};
// V3 uses a real-motion-calibrated cube planner; other modes use the existing
// local sensor learner as a fallback, with its own independent saved values.
class PredictLearner : public LocalLearner {
    CubePlanner planner;
    Tick planTick=-1;
    bool inCube=false;
    float troubleX=-100000.f;
    unsigned repeated=0;
    std::array<float,6> risk{};
    unsigned family=0;
    float familyX=-100000.f;
    static unsigned pattern(Rect const& r){return (r.top-r.bottom>35?3:0)+(r.right-r.left>65?2:r.right-r.left>32?1:0);}
public:
    TeachingMemory teacher;
    PhysicsEstimate physics;
    Prediction prediction;
    int planned=0;
    bool planning=false;
    std::vector<Rect> visible;
    explicit PredictLearner(std::uint32_t seed=std::random_device{}()):LocalLearner(seed){}
    void begin(){LocalLearner::begin();physics.reset();prediction={};planTick=-1;inCube=false;planned=0;planning=false;familyX=-100000.f;visible.clear();}
    bool drive(SensorMap const& map,Sense const& s,float x,float y,bool ground,bool flipped,bool button,Tick tick,float percent,float nativeVelocity,float nativeSpeed){
        bool cube=s.mode==Mode::Cube&&!flipped;
        if(!cube){
            if(inCube){LocalLearner::abort();running=true;nextDecision=tick;held=false;physics.reset();}
            inCube=false;planning=false;prediction={};visible=map.nearby(x,35,230);
            return LocalLearner::decide(s,x,tick,percent);
        }
        if(!inCube){LocalLearner::abort();running=true;nextDecision=tick;held=false;physics.reset();planTick=-1;inCube=true;}
        physics.observe(x,y,ground,button,tick,nativeVelocity,nativeSpeed);
        bool wasPlanning=planning;planning=physics.hasFloor;
        if(planning&&!wasPlanning){LocalLearner::abort();running=true;nextDecision=tick;}
        positive=percent;
        if(!planning)return LocalLearner::decide(s,x,tick,percent);
        if(planTick<0||tick-planTick>=4){
            auto model=physics;planTick=tick;++planned;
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
            prediction=planner.plan(x,y,ground,button,model,visible,pad);
        }
        held=prediction.held;current=s.mode;return held;
    }
    bool finish(Score score,bool won,float x){
        if(!running)return false;
        if(!won&&inCube){
            repeated=std::abs(x-troubleX)<35?repeated+1:1;troubleX=x;
            if(planning&&prediction.safeTicks>5)risk[family]=std::clamp(risk[family]+.18f,-1.f,3.f);
        }
        bool improved=LocalLearner::finish(score,won,x);
        positive=std::max(0.f,score.percent)+(won?15.f:0.f);
        return improved;
    }
    void abort(){LocalLearner::abort();physics.reset();prediction={};planning=false;}
    bool save(std::filesystem::path const& path)const{
        if(!LocalLearner::save(path))return false;
        auto teachPath=path;teachPath+=".teach";if(!teacher.save(teachPath))return false;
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
        if(!LocalLearner::load(path))return false;
        auto teachPath=path;teachPath+=".teach";if(!teacher.load(teachPath))return false;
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
