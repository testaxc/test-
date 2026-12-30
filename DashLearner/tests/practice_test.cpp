#include "../src/Sessions.hpp"
#include <cassert>
#include <iostream>
int main(){
    using namespace dash;
    PredictLearner ai(42);ai.begin(true);
    Example e{20,45,0,Mode::Ball,true,false,true};
    ai.practice.observe(e);
    auto tail=e;tail.x=95;tail.ground=false;ai.practice.observe(tail);
    assert(ai.practice.commit(100,false,true)==1);
    assert(ai.practice.advise(e)==true&&ai.practice.queued()==1);
    assert(!ai.practice.advise(tail));
    ai.practice.commit(150,true);assert(ai.practice.advise(tail)==true);
    ai.finish({65,120,2},true,150);assert(ai.wins==0&&ai.best.percent<0);
    auto dir=std::filesystem::temp_directory_path()/"dash-practice-regression";
    std::filesystem::remove_all(dir);SessionStore store(dir,"level-test");auto path=store.paths(1).predict;
    assert(ai.save(path));PredictLearner restored;assert(restored.load(path));assert(restored.practice.advise(e)==true);
    assert(store.clear(1,3));assert(!std::filesystem::exists(path.string()+".practice"));std::filesystem::remove_all(dir);
    PhysicsEstimate model;model.hasFloor=true;model.flipped=true;model.floor=150;model.velocity=0;
    CubePlanner planner;auto inv=planner.plan(0,150,true,false,model,{});assert(inv.safeTicks==inv.horizon&&inv.jumpHeight>40);
    assert(gravityInteraction(Interactive::BlueOrb)&&gravityInteraction(Interactive::GreenOrb)&&gravityInteraction(Interactive::BluePad));
    assert(interactionVelocity(Interactive::GreenOrb,2.8f,-1)>0);
    std::cout<<"Section memory, persistence, full-win isolation and inverted cube tests passed\n";
}
