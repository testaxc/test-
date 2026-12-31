#include "../src/Sessions.hpp"
#include <cassert>
#include <iostream>
int main(){
    using namespace dash;
    HybroLearner h{}; h=HybroLearner{}; h.begin();
    h.neural.candidate.bias[0]=3;
    Sense s; s.mode=Mode::Cube;s.input[0]=1;s.input[10]=1;
    Prediction p;p.valid=true;p.held=false;p.safeTicks=60;p.rejectedTicks=60;
    assert(h.advise(s,p,false));h.accepted(true);
    p.rejectedTicks=5;assert(!h.advise(s,p,false));
    p.rejectedTicks=40;assert(!h.advise(s,p,false));
    p.rejectedTicks=60;assert(!h.advise(s,p,false,24));
    p.valid=false;assert(!h.advise(s,p,false));
    auto elite=h.neural.candidate.brain[0].weights;
    assert(h.finish({20,100,.5},false,150));
    assert(h.neural.best.percent==20&&h.neural.bestGenome.brain[0].weights==elite);
    h.begin(true);h.accepted(true);h.finish({50,200,1},true,300);
    assert(h.neural.best.percent==20&&h.best.percent==20);
    auto dir=std::filesystem::temp_directory_path()/"dash-hybro-test";
    std::filesystem::remove_all(dir);
    SessionStore store(dir,"level-0123456789abcdef");
    auto paths=store.paths(1);
    assert(h.save(paths.hybro));PredictLearner v;v.begin();v.finish({15,100,.5},false,100);assert(v.save(paths.predict));
    SessionData loaded;assert(loaded.load(paths));assert(loaded.hybro.best.percent==20&&loaded.hybro.neural.best.percent==20&&loaded.predict.best.percent==15);
    assert(store.clear(1,4));SessionData cleared;assert(cleared.load(paths));assert(cleared.hybro.best.percent==-1&&cleared.predict.best.percent==15);
    std::filesystem::remove_all(dir);
    Rect block{0,30,0,30,false};
    assert(supportContact(block,10,46,11,44,1,12,15,false)==45);
    assert(!supportContact(block,-15,15,-12,15,1,12,15,true));
    assert(supportContact(block,10,-16,11,-14,-1,12,15,false)==15);
    Rect spike=block;spike.hazard=true;assert(!supportContact(spike,10,46,11,44,1,12,15,false));
    Rect incline{0,30,0,30,false,true,true,0,30};
    assert(supportContact(incline,10,25,11,25,1,12,15,true)==26);
    Rect declining{0,30,0,30,false,true,true,30,0};
    assert(supportContact(declining,10,35,11,35,1,12,15,true)==34);
    assert(supportContact(block,10,38,11,37,1,8,8,false)==38);
    // An occupied incline underfoot is not classified as a forward wall.
    SensorMap map;map.set({incline});auto onRamp=map.sample(10,25,0,1,true,false,false,Mode::Cube);
    assert(onRamp.solidDistance==300);
    auto side=map.sample(-10,10,0,1,true,false,false,Mode::Cube);
    assert(side.solidDistance<300);
    std::cout<<"Hybro neural arbitration, isolated saves, landing/side/slope contacts passed\n";
}
