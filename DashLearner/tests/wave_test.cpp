#include "../src/PredictLearner.hpp"
#include <cassert>
#include <iostream>
int main(){
    using namespace dash;
    std::vector<Rect> corridor{{-50,1000,-30,0,false},{-50,1000,70,100,false}};
    float x=0,y=35,speed=PhysicsEstimate::speeds[1];
    bool held=false;int age=20,switches=0;
    for(int t=0;t<180;++t){
        auto p=WavePlanner::plan(x,y,speed,1,false,held,1,age,corridor);
        assert(p.valid&&p.safeTicks==p.horizon);
        if(held!=p.held){++switches;age=0;}held=p.held;
        x+=speed;y+=(held?1.f:-1.f)*speed;++age;
        for(auto const&r:corridor)assert(!r.overlaps(x,y,5,5));
    }
    // Prefer smooth diagonals in a wide passage, not alternating each step.
    assert(switches<25);
    std::cout<<"Wide corridor, 180 ticks, "<<switches<<" reversals\n";
    // Immediate reversal required even if we pressed only one tick ago.
    auto tight=WavePlanner::plan(0,8,speed,1,false,false,1,1,{{-30,300,-25,2,false},{-30,300,18,50,false}});
    assert(tight.held&&tight.safeTicks>tight.rejectedTicks);
    // Mini and inverted wave use the world-space slope and gravity direction.
    auto mini=WavePlanner::plan(0,35,speed,2,true,true,.6f,12,corridor);
    assert(mini.valid&&mini.safeTicks==mini.horizon);
    auto const& holdPath=mini.held?mini.path:mini.rejected;
    assert(holdPath.size()>1&&holdPath[1].y<35);
    WaveMotion motion;
    motion.observe(0,0,.9f,1,false,true,0);
    for(int t=1;t<30;++t)motion.observe(t*1.45f,t*1.48f,.9f,1,false,true,t*2);
    assert(std::abs(motion.speed-1.45f)<.03f&&std::abs(motion.ratio-1.02f)<.04f&&motion.age(58)==29);
    motion.observe(50,60,1.3f,.6f,true,false,60);
    assert(motion.ratio==2&&motion.age(60)==0);
    std::cout<<"Wave emergency reversal, mini/inverted and speed calibration passed\n";
}
