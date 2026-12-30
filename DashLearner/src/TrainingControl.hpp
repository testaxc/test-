#pragma once
#include "Learner.hpp"
namespace dash {
// Time is expressed in half-physics ticks (480 per simulated second).
// A batched callback cannot execute inputs at nonexistent intermediate steps.
class PhysicsClock {
    Tick previousRaw=0,logical=0;
    int span=2;
    bool seen=false;
public:
    void reset(Tick raw){previousRaw=raw;logical=0;span=2;seen=false;}
    Tick now()const{return logical;}
    int commitment()const{return std::max(1,(span+1)/2);}
    int halfSpan()const{return span;}
    Tick advance(Tick raw,float dt,bool half){
        int expected=half?1:2;
        int measured=std::isfinite(dt)&&dt>0&&dt<.25f?static_cast<int>(std::lround(dt*480.f)):expected;
        int next=std::clamp(std::max(expected,measured),1,48);
        if(!seen){seen=true;previousRaw=raw;span=next;return logical;}
        Tick delta=raw>=previousRaw?raw-previousRaw:0;
        logical+=std::max<Tick>(std::min<Tick>(delta,48),span);
        previousRaw=raw;span=next;return logical;
    }
};
class AutoPractice {
public:
    bool enabled=false,owned=false,enterPending=false,exitPending=false;
    unsigned streak=0;
    float lastDeath=-10000,target=0,goal=0,lastCheckpoint=-10000;
    void reset(){owned=enterPending=exitPending=false;streak=0;lastDeath=-10000;target=goal=0;lastCheckpoint=-10000;}
    void normalDeath(float percent,float x){
        if(!enabled||owned||enterPending)return;
        streak=std::abs(x-lastDeath)<55.f?streak+1:1;lastDeath=x;
        if(streak>=6){target=percent;goal=std::min(100.f,percent+8.f);enterPending=true;}
    }
    void entered(){owned=true;enterPending=false;exitPending=false;lastCheckpoint=-10000;}
    void progress(float percent){if(enabled&&owned&&percent>=goal)exitPending=true;}
    bool checkpointDue(float x)const{return owned&&x-lastCheckpoint>=150.f;}
    void checkpoint(float x){lastCheckpoint=x;}
    void exited(){reset();}
};
}
