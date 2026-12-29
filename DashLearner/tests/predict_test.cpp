#include "../src/PredictLearner.hpp"
#include <cassert>
#include <iostream>
int main(){
    dash::PhysicsEstimate p;p.hasFloor=true;p.floor=15;
    dash::CubePlanner planner;
    auto empty=planner.plan(0,15,true,false,p,{});
    assert(empty.valid&&!empty.held&&empty.safeTicks==dash::CubePlanner::horizonTicks);
    assert(empty.jumpHeight>60&&empty.jumpHeight<73&&empty.jumpRange>110&&empty.jumpRange<135);
    // A normal first jump is a real block-scale arc, not a tiny hop.
    auto hazard=planner.plan(0,15,true,false,p,{{100,115,0,25,true}});
    assert(hazard.safeTicks==dash::CubePlanner::horizonTicks);
    auto solid=planner.plan(0,45,true,false,p,{{-30,110,0,30,false}});
    assert(solid.safeTicks==dash::CubePlanner::horizonTicks);
    // Calibrate from actual native velocity and two progress increments per full step.
    for(int halfSteps:{1,2}){
        dash::PhysicsEstimate observer;
        float x=0,y=15,v=11.18f/4,g=.958f/16,dt=halfSteps*.5f;
        observer.observe(x,y,true,false,0,0,.9f);
        for(int i=1;i<=80;i++){
            x+=p.speed*dt;y+=v*dt-.5f*g*dt*dt;v-=g*dt;
            observer.observe(x,y,false,true,i*halfSteps,v*4,.9f);
            assert(observer.jump>2.5f&&observer.jump<3.1f&&observer.gravity>.045f&&observer.gravity<.075f);
        }
        assert(observer.takeoffs>=1&&observer.jumpSamples>=1&&observer.gravitySamples>0);
        assert(std::abs(observer.speed-p.speed)<.05f);
        assert(std::abs(observer.velocity-v)<.1f);
    }
    // Poisoned tiny takeoff data cannot make the standard cube's arc collapse.
    dash::PhysicsEstimate observer;observer.observe(0,15,true,false,0,0,.9f);
    observer.observe(1.3,15.3,false,true,2,.5f,.9f);
    assert(observer.jump>2.5f);
    dash::PredictLearner n(42);n.begin();dash::SensorMap map;map.set({{100,115,0,20,true}});
    auto s=map.sample(0,15,0,1,true,false,false,dash::Mode::Cube);
    n.drive(map,s,0,15,true,false,false,0,0,0,.9f);
    assert(n.prediction.valid&&n.planning&&!n.prediction.path.empty());
    n.finish({5,120,.5},false,100);assert(n.attempts==1&&n.deaths==1);
    // Longer synthetic course using normal-size cube parameters and
    // conservative rectangles, distinct from any official level.
    std::vector<dash::Rect> course{{100,115,0,23,true},{260,290,0,30,false},{465,483,0,23,true}};
    float x=0,y=15,v=0;bool grounded=true,held=false;unsigned jumps=0;
    for(int i=0;i<480;++i){
        if(i%2==0){p.velocity=v;held=planner.plan(x,y,grounded,held,p,course).held;}
        if(grounded&&held){v=p.jump;grounded=false;++jumps;}
        float old=y;x+=p.speed;y+=v;v=std::max(-3.75f,v-p.gravity);grounded=false;
        if(v<=0){
            float landing=p.floor;
            for(auto r:course)if(!r.hazard&&x+12>r.left&&x-12<r.right&&old-15>=r.top-1.4f&&y-15<=r.top)landing=std::max(landing,r.top+15);
            if(y<=landing&&old>=landing-2){y=landing;v=0;grounded=true;}
        }
        for(auto r:course){
            bool collision=r.hazard?(x+12>r.left+1.95f&&x-12<r.right-std::min(4.f,(r.right-r.left)*.13f)&&y+12>r.bottom&&y-12<r.top-2.76f):
                (x+11>r.left&&x-11<r.right&&y+11>r.bottom&&y-11<r.top);
            assert(!collision);
        }
    }
    assert(x>600&&jumps>=3);
    std::cout<<"Normal jump height "<<empty.jumpHeight<<"u range "<<empty.jumpRange<<"u; synthetic course passed with "<<jumps<<" jumps\n";
}
