#include "../src/Sessions.hpp"
#include <cassert>
#include <iostream>
int main(){
    auto dir=std::filesystem::temp_directory_path()/"dash-sessions-test";
    std::filesystem::remove_all(dir);
    dash::SessionStore store(dir,"level-example");
    assert(store.selected()==1);
    auto p1=store.paths(1),p2=store.paths(2);
    assert(p1.timing.filename()=="level-example-v031.brain");
    assert(p1.neuro.filename()=="level-example-neuro1.brain");
    assert(p1.timing!=p2.timing&&p1.neuroHistory!=p2.neuroHistory);
    dash::SessionData one;assert(one.load(p1));one.timing.begin();one.timing.finish({14,42,.2},false);
    assert(one.timing.save(p1.timing));
    dash::SessionData two;assert(two.load(p2));assert(two.timing.attempts==0);
    assert(store.select(2)&&store.selected()==2);
    two.neuro.begin();two.neuro.finish({10.8f,100,.6},false);assert(two.neuro.save(p2.neuro));
    two.predict.begin();two.predict.finish({12,100,.6},false,80);assert(two.predict.save(p2.predict));
    assert(store.select(1)&&store.selected()==1);
    dash::SessionData reload;assert(reload.load(p1));assert(reload.timing.best.percent==14.f&&reload.neuro.attempts==0);
    auto s=dash::sessionSummary(store,2);assert(s.valid&&s.neuroBest==10.8f&&s.timingAttempts==0&&s.predictBest==12.f&&s.predictAttempts==1);
    // Legacy, mis-scaled physics is dropped without losing attempts or demos.
    dash::Example e{40,15,0,dash::Mode::Cube,true,false,true};
    two.predict.teacher.observe(e);assert(two.predict.teacher.commit(90)==1);assert(two.predict.save(p2.predict));
    auto phys=p2.predict;phys+=".physics";std::ofstream(phys)<<"PREDICT1 0.65 0.2 0.4 8 10 0 3 0 0 0 0 0 0\n";
    dash::SessionData migrated;assert(migrated.load(p2));assert(migrated.predict.attempts==1&&migrated.predict.teacher.advise(e)==true);
    assert(migrated.predict.physics.jump>2.5&&migrated.predict.physics.speed>1.2);
    dash::Trial trial;trial.attempt=1;trial.percent=12;assert(migrated.predictHistory.append(trial));
    auto mistakes=p2.predict;mistakes+=".mistakes";assert(std::filesystem::exists(mistakes));
    assert(store.clear(2,3));assert(!std::filesystem::exists(mistakes));
    dash::SessionData cleared;assert(cleared.load(p2));assert(cleared.predict.attempts==0&&cleared.predict.teacher.size()==0&&cleared.predictHistory.trials.empty());
    assert(cleared.neuro.attempts==1);
    assert(store.clear(2));assert(store.selected()==1);
    dash::SessionData all;assert(all.load(p2)&&all.neuro.attempts==0);
    dash::SessionData intact;assert(intact.load(p1)&&intact.timing.best.percent==14);
    assert(std::filesystem::exists(dir/"cleared-training"));
    assert(!store.clear(99)&&!store.clear(1,4));
    std::ofstream(store.paths(3).timing)<<"corrupt";
    dash::SessionData broken;assert(!broken.load(store.paths(3)));
    assert(!store.select(99)&&store.selected()==1);
    std::filesystem::remove_all(dir);std::cout<<"Session tests passed\n";
}
