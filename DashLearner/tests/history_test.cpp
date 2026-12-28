#include "../src/History.hpp"
#include <cassert>
#include <iostream>
int main(){
    auto path=std::filesystem::temp_directory_path()/"dash-history-test.txt";
    std::filesystem::remove(path);
    dash::History h;assert(h.load(path));
    dash::Trial t;t.attempt=25;t.percent=5.9f;t.objectId=8;t.outcome=dash::Outcome::Hazard;
    t.held=true;t.inputs=3;
    assert(h.append(t));assert(!h.append(t));
    t.attempt=27;t.percent=9.7f;t.outcome=dash::Outcome::Solid;t.mode=dash::Mode::Ship;
    assert(h.append(t));t.attempt=28;t.percent=105;assert(!h.append(t));
    dash::History reopened;assert(reopened.load(path));assert(reopened.trials.size()==2);
    assert(reopened.trials[0].attempt==25&&reopened.trials[0].percent==5.9f&&reopened.trials[0].held);
    assert(reopened.trials[1].attempt==27&&reopened.trials[1].mode==dash::Mode::Ship);
    std::filesystem::remove(path);std::cout<<"History tests passed\n";
}
