#include "../src/DecisionTrace.hpp"
#include <cassert>
#include <iostream>
int main(){
    dash::DecisionTrace trace;
    for(int i=0;i<205;++i){
        dash::DecisionFrame f;f.run=1;f.tick=i*12;f.chosen=i%2;f.x=i;f.actual.push_back({float(i),0});
        assert(trace.due(f.run,f.tick,f.mode,false,f.chosen,0,f.reason));
        trace.push(f);
        trace.observe(f.tick+1,{float(i)+1,1});
    }
    assert(trace.recent().size()==192);
    assert(trace.latest()->actual.size()==2);
    trace.finish(false,2,8,"Hazard",3,1);
    assert(trace.lastFailure().size()==32&&trace.lastFailure().back().died);
    assert(trace.lastFailure().back().deadPlayer==2&&trace.lastFailure().back().newStates==3);
    auto before=trace.latest()->actual.size();
    trace.segment();trace.observe(1,{0,0});assert(trace.latest()->actual.size()==before);
    dash::DecisionFrame f;f.run=2;f.tick=0;trace.push(f);
    assert(!trace.due(2,1,f.mode,false,false,0,f.reason));
    assert(trace.due(2,1,f.mode,false,true,0,f.reason));
    assert(trace.lastFailure().back().run==1);
    trace.clear();assert(trace.recent().empty()&&trace.lastFailure().empty());
    std::cout<<"Decision trace capacity, samples, failure retention and segment boundaries passed\n";
}
