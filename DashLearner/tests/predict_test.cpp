#include "../src/PredictLearner.hpp"
#include <cassert>
#include <iostream>
int main(){
    dash::PhysicsEstimate p;p.hasFloor=true;p.floor=15;p.speed=1.5;p.jump=5;p.gravity=.25;
    dash::CubePlanner planner;
    auto empty=planner.plan(0,15,true,false,p,{});
    assert(empty.valid&&!empty.held&&empty.safeTicks==110);
    // Collision with a platform's side is fatal, its top is usable.
    auto obstacle=planner.plan(0,15,true,false,p,{{20,50,0,30,false}});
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
    // Receding-horizon exercise with original synthetic geometry, not a game level.
    std::vector<dash::Rect> course{{70,91,0,23,true},{145,174,0,30,false},{215,236,0,23,true},{290,328,0,30,false},{400,426,0,23,true}};
    float x=0,y=15,v=0;bool grounded=true,held=false;unsigned jumps=0;
    for(int i=0;i<350;++i){
        if(i%2==0){p.velocity=v;held=planner.plan(x,y,grounded,held,p,course).held;}
        if(grounded&&held){v=p.jump;grounded=false;++jumps;}
        float old=y;x+=p.speed;y+=v;v-=p.gravity;grounded=false;
        if(v<=0){
            float landing=p.floor;
            for(auto r:course)if(!r.hazard&&x+12>r.left&&x-12<r.right&&old-12>=r.top-1.4f&&y-12<=r.top)landing=std::max(landing,r.top+12);
            if(y<=landing&&old>=landing-2){y=landing;v=0;grounded=true;}
        }
        for(auto r:course){
            bool collision=r.hazard?(x+12>r.left+2.7f&&x-12<r.right-2.7f&&y+12>r.bottom&&y-12<r.top-2.7f):
                (x+11>r.left&&x-11<r.right&&y+11>r.bottom&&y-11<r.top);
            assert(!collision);
        }
    }
    assert(x>=525&&jumps>=3);
    std::cout<<"Synthetic mixed course passed: "<<jumps<<" jumps\n";
    std::cout<<"Predictor geometry, observation, and trajectory tests passed\n";
}
