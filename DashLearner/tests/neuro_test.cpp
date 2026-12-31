#include "../src/Neuro.hpp"
#include <cassert>
#include <iostream>
int main(){
    dash::SensorMap map;
    map.set({{80,108,0,30,true},{200,230,-30,0,false},{110,140,58,90,true}});
    auto far=map.sample(-45,15,0,1,true,false,false,dash::Mode::Cube);
    auto near=map.sample(45,15,0,1,true,false,false,dash::Mode::Cube);
    assert(near.hazardDistance<far.hazardDistance);
    assert(near.input[0]>far.input[0]);
    dash::NeuroLearner n(10);n.begin();
    // Same brain, different sensed obstacle distances, different decisions.
    assert(!n.decide(far,0));
    assert(n.decide(near,4));
    assert(n.decisions==2);
    assert(n.finish({15,200,.84},false));
    auto elite=n.bestGenome.brain[0].weights;
    n.begin();assert(n.candidate.brain[0].weights!=elite);
    n.finish({10,100,.42},false);
    assert(n.best.percent==15&&n.bestGenome.brain[0].weights==elite);
    auto path=std::filesystem::temp_directory_path()/"dash-neuro-test.brain";
    assert(n.save(path));dash::NeuroLearner loaded(99);assert(loaded.load(path));
    assert(loaded.best.percent==15&&loaded.bestGenome.brain[0].weights==elite);
    std::filesystem::remove(path);
    // Different game mode selects a different independently evolvable network.
    loaded.begin();auto ship=map.sample(40,100,-5,1,false,false,false,dash::Mode::Ship);
    loaded.decide(ship,0);loaded.finish({20,250,1.},false);
    loaded.begin();assert(loaded.frontier==dash::Mode::Ship);
    assert(loaded.candidate.brain[0].weights==loaded.bestGenome.brain[0].weights);
    dash::Genome policy;auto orbital=far;orbital.interactive=dash::Interactive::YellowOrb;orbital.canActivate=true;
    assert(policy.decision(orbital)>policy.decision(far));
    loaded.begin();auto before=loaded.best.percent;assert(!loaded.finish({before,99999,100.},false));
    std::cout<<"Sensor and neuroevolution tests passed\n";
}
