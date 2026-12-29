#pragma once
#include "LocalLearner.hpp"
#include "Teaching.hpp"
#include <unordered_set>

namespace dash {
struct PPoint{float x=0,y=0;};
struct PhysicsEstimate{
    float speed=1.3f,gravity=.20f,jump=4.8f,velocity=0,floor=0;
    float lastX=0,lastY=0,lastV=0;
    Tick lastTick=-1,heldSince=-1;
    bool lastGround=false,hasFloor=false,hasAir=false,missReported=false;
    unsigned takeoffs=0,missed=0,gravitySamples=0,jumpSamples=0;
    void reset(){lastTick=-1;hasFloor=false;hasAir=false;velocity=0;heldSince=-1;missReported=false;}
    void observe(float x,float y,bool ground,bool held,Tick tick){
        if(ground){if(!hasFloor){floor=y;hasFloor=true;}else floor=std::min(floor,y);}
        if(lastTick>=0&&tick<=lastTick)return;
        if(lastTick>=0){
            auto dt=static_cast<float>(tick-lastTick);
            if(dt<=12.f){
                float dx=(x-lastX)/dt,dy=(y-lastY)/dt;
                if(dx>.1f&&dx<10.f)speed=.78f*speed+.22f*dx;
                if(!ground&&!lastGround&&hasAir){
                    auto g=(lastV-dy)/dt;
                    if(g>.015f&&g<1.8f){gravity=.92f*gravity+.08f*g;++gravitySamples;}
                }
                if(lastGround&&!ground&&dy>.15f&&dy<15.f&&held){
                    jump=.40f*jump+.60f*(dy+.5f*gravity*dt);++jumpSamples;++takeoffs;
                    hasAir=false;
                }else if(!ground&&!lastGround)hasAir=true;
                velocity=ground?0.f:dy-.5f*gravity*dt;lastV=dy;
            }else{velocity=0;hasAir=false;}
        }
        if(ground&&held){
            if(heldSince<0)heldSince=tick;
            if(tick-heldSince>=10&&!missReported){++missed;missReported=true;}
        }else{heldSince=-1;missReported=false;}
        lastX=x;lastY=y;lastGround=ground;lastTick=tick;
    }
};
struct Prediction{
    bool held=false,valid=false;
    int safeTicks=0,rejectedTicks=0;
    std::vector<PPoint> path,rejected;
};
class CubePlanner{
    static constexpr int stride=2,horizon=110,beamWidth=16,segments=horizon/stride;
    struct State{
        float x=0,y=0,v=0,cost=0;
        bool ground=false,held=false,first=false;
        int survived=0;
        std::array<PPoint,segments+1> points{};
        unsigned count=1;
    };
    static bool step(State& s,bool down,PhysicsEstimate const& p,std::vector<Rect> const& rects,float padding){
        float oldY=s.y;constexpr float half=12.f;
        if(down&&s.ground){s.v=p.jump;s.ground=false;s.cost+=.85f;}
        s.x+=p.speed;s.y+=s.v;s.v-=p.gravity;
        s.ground=false;
        // A surface can support the cube only when approached from above.
        float landing=p.hasFloor?p.floor:-1e8f;
        if(s.v<=0){
            for(auto const& r:rects)if(!r.hazard&&s.x+half>r.left&&s.x-half<r.right&&
                oldY-half>=r.top-1.4f&&s.y-half<=r.top)
                landing=std::max(landing,r.top+half);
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
    Prediction plan(float x,float y,bool grounded,bool held,PhysicsEstimate const& model,std::vector<Rect> const& all,float padding=0)const{
        auto up=branch(false,x,y,model.velocity,grounded,held,model,all,padding);
        auto down=branch(true,x,y,model.velocity,grounded,held,model,all,padding);
        bool press=better(down,up);auto const& a=press?down:up;auto const& b=press?up:down;
        Prediction p;p.held=press;p.valid=true;p.safeTicks=a.survived;p.rejectedTicks=b.survived;
        p.path.assign(a.points.begin(),a.points.begin()+a.count);
        p.rejected.assign(b.points.begin(),b.points.begin()+b.count);return p;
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
    bool drive(SensorMap const& map,Sense const& s,float x,float y,bool ground,bool flipped,bool button,Tick tick,float percent){
        bool cube=s.mode==Mode::Cube&&!flipped;
        if(!cube){
            if(inCube){LocalLearner::abort();running=true;nextDecision=tick;held=false;physics.reset();}
            inCube=false;planning=false;prediction={};visible=map.nearby(x,35,230);
            return LocalLearner::decide(s,x,tick,percent);
        }
        if(!inCube){LocalLearner::abort();running=true;nextDecision=tick;held=false;physics.reset();planTick=-1;inCube=true;}
        physics.observe(x,y,ground,button,tick);
        bool wasPlanning=planning;planning=physics.hasFloor;
        if(planning&&!wasPlanning){LocalLearner::abort();running=true;nextDecision=tick;}
        positive=percent;
        if(!planning)return LocalLearner::decide(s,x,tick,percent);
        if(planTick<0||tick-planTick>=2){
            auto model=physics;planTick=tick;++planned;
            visible=map.nearby(x,50,std::max(230.f,model.speed*115.f+30.f));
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
        out.precision(10);out<<"PREDICT1 "<<physics.speed<<' '<<physics.gravity<<' '<<physics.jump<<' '<<physics.jumpSamples<<' '<<physics.gravitySamples<<' '<<troubleX<<' '<<repeated;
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
        std::string magic;float v,g,j,x;unsigned js,gs,r;std::array<float,6> rs{};
        if(!(in>>magic>>v>>g>>j>>js>>gs>>x>>r)||magic!="PREDICT1"||!std::isfinite(v)||v<.1||v>10||!std::isfinite(g)||g<.01||g>2||!std::isfinite(j)||j<.1||j>20||!std::isfinite(x))return false;
        for(auto& q:rs)if(!(in>>q)||!std::isfinite(q)||q< -1||q>3)return false;
        physics.speed=v;physics.gravity=g;physics.jump=j;physics.jumpSamples=js;physics.gravitySamples=gs;troubleX=x;repeated=r;risk=rs;return true;
    }
};
}
