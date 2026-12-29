#include "../src/LocalLearner.hpp"
#include <cassert>
#include <iostream>
int main(){
    dash::SensorMap map;map.set({{80,108,0,30,true}});
    auto distant=map.sample(-100,15,0,1,true,false,false,dash::Mode::Cube);
    auto close=map.sample(40,15,0,1,true,false,false,dash::Mode::Cube);
    dash::LocalLearner n(10);n.begin();
    assert(!n.decide(distant,-100,0,0));
    auto key=dash::LocalLearner::key(distant,-100);auto action=n.action;
    n.decide(distant,-70,8,1);assert(n.positive>0);assert(n.value(key,action)>0);
    auto fatal=dash::LocalLearner::key(close,40);
    n.decide(close,40,n.nextDecision,5);auto failed=n.action;
    n.finish({5.9f,70,.3},false,40);assert(std::abs(n.negative-5.36f)<.001f&&std::abs(n.positive-25.9f)<.001f&&n.value(fatal,failed)<0);
    assert(n.stateCount()>1&&n.deaths==1&&n.best.percent==5.9f);
    // Same local sensory situation in another section is independent.
    assert(dash::LocalLearner::key(close,300)!=fatal);
    auto path=std::filesystem::temp_directory_path()/"dash-local-test.brain";
    std::filesystem::remove(path);assert(n.save(path));
    dash::LocalLearner restored(2);assert(restored.load(path));
    assert(restored.stateCount()==n.stateCount()&&restored.value(fatal,failed)==n.value(fatal,failed)&&restored.deaths==1);
    std::filesystem::remove(path);std::filesystem::remove(path.string()+".general");
    // Exercise the real action scheduler: long hold lasts many ticks, taps release.
    bool longHold=false,tap=false;
    for(unsigned seed=0;seed<1000&&(!longHold||!tap);++seed){
        dash::LocalLearner trial(seed);trial.begin();
        bool down=trial.decide(close,40,0,0);
        if(trial.action==dash::LocalAction::HoldLong){assert(down&&trial.decide(close,42,50,.1f));longHold=true;}
        if(trial.action==dash::LocalAction::Tap){assert(down&&!trial.decide(close,42,9,.1f));tap=true;}
    }
    assert(longHold&&tap);
    assert(std::abs(dash::LocalLearner::deathPenalty(10)-7.f)<.001f);
    assert(std::abs(dash::LocalLearner::deathPenalty(50)-23.f)<.001f);
    dash::LocalLearner balanced(42);balanced.begin();balanced.decide(distant,0,0,0);
    balanced.decide(distant,0,8,0);assert(balanced.positive==0.f);
    balanced.decide(distant,20,balanced.nextDecision,5);
    balanced.decide(distant,20,balanced.nextDecision,5);assert(balanced.positive==25.f);
    balanced.finish({10,100,.4},false,100);assert(balanced.positive==30.f&&balanced.negative==7.f);
    dash::LocalLearner complete(42);complete.begin();complete.decide(distant,0,0,0);
    complete.finish({100,100,.4},true,100);assert(complete.positive==135.f&&complete.negative==0.f);
    // New best bonus is not repeated on already-beaten progress.
    balanced.begin();balanced.decide(distant,0,0,0);balanced.decide(distant,20,8,9);
    assert(balanced.burstBonus==0.f);
    balanced.decide(distant,40,16,10.2f);assert(balanced.burstBonus==20.f&&balanced.burstActive(16));
    balanced.decide(distant,60,24,11.f);assert(balanced.burstBonus==20.f&&!balanced.burstActive(400));
    std::cout<<"Local reward, penalty, persistence and hold tests passed\n";
}
