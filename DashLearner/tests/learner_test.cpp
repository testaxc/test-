#include "../src/Learner.hpp"
#include <cassert>
#include <iostream>
int main(){
    dash::Learner l(123);
    l.begin();assert(l.attempts==1&&l.running);assert(!l.candidate.empty());
    assert(l.finish({5,100,.4},false));assert(l.deaths==1);
    assert(!l.finish({5,100,.4},false));
    auto prefix=l.bestPlan;
    l.begin();assert(!l.finish({3,90,.375},false));assert(l.best.percent==5);
    for(int i=0;i<1000;++i){
        l.begin();
        for(size_t j=1;j<l.candidate.size();++j)assert(l.candidate[j].at>=l.candidate[j-1].at+l.candidate[j-1].duration+8);
        if(!l.candidate.empty()){
            auto j=l.candidate[0];assert(l.buttonAt(j.at));assert(!l.buttonAt(j.at+j.duration));
        }
        l.finish({float(6+i*.01),100+i,(100+i)/240.},false);
    }
    // Toy environment: success requires a pulse in each successive obstacle window.
    dash::Learner toy(73);
    for(int i=0;i<5000 && toy.wins==0;++i){
        toy.begin();
        const int obstacles[]={85,220,350};
        int passed=0;
        for(int t:obstacles){
            bool ok=false;
            for(int k=t-15;k<=t;++k)if(toy.buttonAt(k)){ok=true;break;}
            if(!ok)break;
            ++passed;
        }
        if(passed==3)toy.finish({100,450,1.875},true);
        else toy.finish({float(10+passed*30),obstacles[passed],obstacles[passed]/240.},false);
    }
    assert(toy.wins==1);
    std::cout<<"Toy obstacle course solved in "<<toy.attempts<<" attempts\n";
    auto path=std::filesystem::temp_directory_path()/"dashlearner-unit-test.brain";
    assert(l.save(path));assert(l.save(path));
    dash::Learner copy(2);assert(copy.load(path));assert(copy.attempts==l.attempts);assert(copy.best.percent==l.best.percent);
    assert(copy.bestPlan.size()==l.bestPlan.size());
    copy.begin();assert(copy.finish({99,1000,5.},true));assert(copy.best.percent==100&&copy.wins==1);
    std::filesystem::remove(path);
    assert(dash::hashLevel("foo")!=dash::hashLevel("bar"));
    std::cout<<"All learner tests passed\n";
}
