#include "../src/LocalLearner.hpp"
#include <cassert>
#include <iostream>
int main(){
    dash::SensorMap map;map.set({{80,108,0,30,true}});
    auto distant=map.sample(-100,15,0,1,true,false,false,dash::Mode::Cube);
    auto close=map.sample(40,15,0,1,true,false,false,dash::Mode::Cube);
    dash::LocalLearner n(10);n.begin();
    assert(!n.decide(distant,-100,0));
    auto key=dash::LocalLearner::key(distant,-100);auto action=n.action;
    n.decide(distant,-70,8);assert(n.positive>0);assert(n.value(key,action)>0);
    auto fatal=dash::LocalLearner::key(close,40);
    n.decide(close,40,n.nextDecision);auto failed=n.action;
    n.finish({5.9f,70,.3},false,40);assert(n.negative>=4&&n.value(fatal,failed)<0);
    assert(n.stateCount()>1&&n.deaths==1&&n.best.percent==5.9f);
    // Same local sensory situation in another section is independent.
    assert(dash::LocalLearner::key(close,300)!=fatal);
    auto path=std::filesystem::temp_directory_path()/"dash-local-test.brain";
    std::filesystem::remove(path);assert(n.save(path));
    dash::LocalLearner restored(2);assert(restored.load(path));
    assert(restored.stateCount()==n.stateCount()&&restored.value(fatal,failed)==n.value(fatal,failed)&&restored.deaths==1);
    std::filesystem::remove(path);
    // Exercise the real action scheduler: long hold lasts many ticks, taps release.
    bool longHold=false,tap=false;
    for(unsigned seed=0;seed<1000&&(!longHold||!tap);++seed){
        dash::LocalLearner trial(seed);trial.begin();
        bool down=trial.decide(close,40,0);
        if(trial.action==dash::LocalAction::HoldLong){assert(down&&trial.decide(close,42,50));longHold=true;}
        if(trial.action==dash::LocalAction::Tap){assert(down&&!trial.decide(close,42,9));tap=true;}
    }
    assert(longHold&&tap);std::cout<<"Local reward, penalty, persistence and hold tests passed\n";
}
