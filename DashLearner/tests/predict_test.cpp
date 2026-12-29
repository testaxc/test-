#include "../src/PredictLearner.hpp"
#include <cassert>
#include <iostream>
int main(){
    dash::PhysicsEstimate p;p.hasFloor=true;p.floor=15;p.speed=1.5;p.jump=5;p.gravity=.25;
    dash::CubePlanner planner;
    auto empty=planner.plan(0,15,true,false,p,{});
    assert(empty.valid&&!empty.held&&empty.safeTicks==110);
    // Collision with a platform's side is fatal, its top is usable.
    auto obstacle=planner.plan(0,15,true,false,p,{{23,53,0,30,false}});
    assert(obstacle.safeTicks>obstacle.rejectedTicks&&obstacle.held);
    auto solid=planner.plan(0,45,true,false,p,{{-30,80,0,33,false}});
    assert(solid.safeTicks==110);
    dash::PhysicsEstimate observer;observer.observe(0,15,true,false,0);observer.observe(1.5,20,false,true,1);
    assert(observer.takeoffs==1&&observer.jumpSamples==1&&observer.jump>4.8);
    dash::PredictLearner n(42);n.begin();dash::SensorMap map;map.set({{100,115,0,20,true}});
    auto s=map.sample(0,15,0,1,true,false,false,dash::Mode::Cube);
    n.drive(map,s,0,15,true,false,false,0,0);
    assert(n.prediction.valid&&n.planning&&!n.prediction.path.empty());
    n.finish({5,120,.5},false,100);assert(n.attempts==1&&n.deaths==1);
    std::cout<<"Predictor geometry, observation, and trajectory tests passed\n";
}
