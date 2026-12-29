#include "../src/Teaching.hpp"
#include <cassert>
#include <iostream>
int main(){
    dash::TeachingMemory t;
    dash::Example a{100,15,0,dash::Mode::Cube,true,false,true}, b{102,20,4,dash::Mode::Cube,false,false,false}, c{160,15,0,dash::Mode::Cube,true,false,true};
    t.observe(a);t.observe(b);t.observe(c);
    assert(t.commit(170)==2&&t.size()==2);
    assert(t.advise(a)==true&&t.advise(b)==false&&!t.advise(c).has_value());
    // Earlier demonstrations cannot be wiped out by a single conflicting input.
    t.observe(a);t.commit(170);t.observe(a);t.commit(170);
    auto opposite=a;opposite.held=false;t.observe(opposite);t.commit(170);
    assert(t.advise(a)==true);
    t.observe(opposite);t.commit(170);t.observe(opposite);t.commit(170);
    assert(!t.advise(a).has_value());
    t.observe(a);t.commit(170);t.observe(a);t.commit(170);
    assert(t.advise(a)==true);
    a.y=70;assert(!t.advise(a).has_value());
    auto p=std::filesystem::temp_directory_path()/"dash-teach-test.txt";std::filesystem::remove(p);
    assert(t.save(p));dash::TeachingMemory r;assert(r.load(p)&&r.size()==2&&r.advise(b)==false);
    a.y=15;assert(r.advise(a)==true);
    std::ofstream(p)<<"DASHTEACH1 1\n100 15 0 0 1 0 1\n";
    dash::TeachingMemory legacy;assert(legacy.load(p)&&legacy.advise(a)==true);
    std::filesystem::remove(p);std::cout<<"Teaching successful-prefix, state-matching, persistence tests passed\n";
}
