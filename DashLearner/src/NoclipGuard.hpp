#pragma once
#include "Learner.hpp"
namespace dash {
// Explicit mode is authoritative; geometry and prevented death are heuristics.
// Keep the suspect flag for the entire attempt, but reopen safe-section recording
// after a clear run-up. No change to game collision behaviour.
struct NoclipGuard {
    bool manual=false,suspected=false,blocked=false;
    Tick firstHit=-1,lastHit=-1;
    float blockedUntil=0;
    bool invalid()const{return manual||suspected;}
    void reset(){suspected=blocked=false;firstHit=lastHit=-1;blockedUntil=0;}
    void preventDeath(float x){suspected=true;blocked=true;blockedUntil=x+100.f;}
    bool observe(Tick tick,float x,bool overlap){
        if(overlap){
            if(firstHit<0||tick-lastHit>4||tick<lastHit)firstHit=tick;
            lastHit=tick;blocked=true;blockedUntil=std::max(blockedUntil,x+100.f);
            if(tick-firstHit>=4)suspected=true;
        }else{
            firstHit=-1;
            if(blocked&&x>=blockedUntil)blocked=false;
        }
        return !blocked;
    }
};
}
