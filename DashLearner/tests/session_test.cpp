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
    std::ofstream(store.paths(3).timing)<<"corrupt";
    dash::SessionData broken;assert(!broken.load(store.paths(3)));
    assert(!store.select(99)&&store.selected()==1);
    std::filesystem::remove_all(dir);std::cout<<"Session tests passed\n";
}
