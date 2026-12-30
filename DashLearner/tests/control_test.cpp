#include "../src/TrainingControl.hpp"
#include "../src/PredictLearner.hpp"
#include <cassert>
#include <iostream>
int main(){
    using namespace dash;
    PhysicsClock normal,fast;normal.reset(0);fast.reset(0);
    assert(normal.advance(0,1.f/240,false)==0);
    assert(fast.advance(0,5.f/240,false)==0&&fast.commitment()==5);
    for(int i=1;i<=5;++i)normal.advance(i*2,1.f/240,false);
    assert(normal.now()==10&&fast.advance(2,5.f/240,false)==10);
    fast.advance(4,1.f/240,false);assert(fast.now()==20&&fast.commitment()==1);
    fast.reset(900);assert(fast.advance(900,1.f/480,true)==0&&fast.halfSpan()==1);
    assert(fast.advance(901,1.f/480,true)==1);
    // Tight passage is feasible with fine updates, but must not invent
    // impossible intermediate direction changes during a five-tick batch.
    std::vector<Rect> narrow{{-100,2000,-30,0,false},{-100,2000,16,40,false}};
    float speed=PhysicsEstimate::speeds[1];
    auto fine=WavePlanner::plan(0,8,speed,1,false,false,1,12,narrow);
    auto coarse=WavePlanner::plan(0,8,speed,1,false,false,1,12,narrow,nullptr,0,5);
    assert(fine.safeTicks==fine.horizon&&coarse.safeTicks<5);
    AutoPractice ap;
    for(int i=0;i<10;++i)ap.normalDeath(20,400);assert(!ap.enterPending);
    ap.enabled=true;
    for(int i=0;i<5;++i)ap.normalDeath(20,400+i);assert(!ap.enterPending);
    ap.normalDeath(21,700);assert(ap.streak==1);
    for(int i=0;i<5;++i)ap.normalDeath(21,700+i);assert(ap.enterPending&&ap.goal==29);
    ap.entered();assert(ap.owned&&!ap.enterPending&&ap.checkpointDue(100));
    ap.checkpoint(100);assert(!ap.checkpointDue(200)&&ap.checkpointDue(250));
    ap.progress(28);assert(!ap.exitPending);ap.progress(29);assert(ap.exitPending);
    ap.exited();assert(ap.enabled&&!ap.owned&&!ap.exitPending);
    std::cout<<"Physics clock, batched input constraints and auto-practice policy passed\n";
}
