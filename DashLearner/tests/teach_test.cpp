#include "../src/Teaching.hpp"
#include <cassert>
#include <iostream>
int main(){
    dash::TeachingMemory t;
    dash::Example a{100,15,0,dash::Mode::Cube,true,false,true}, b{102,20,4,dash::Mode::Cube,false,false,false}, c{160,15,0,dash::Mode::Cube,true,false,true};
    t.observe(a);t.observe(b);t.observe(c);
    assert(t.commit(170)==2&&t.size()==2);
    assert(t.advise(a)==true&&t.advise(b)==false&&!t.advise(c).has_value());
    a.y=70;assert(!t.advise(a).has_value());
    auto p=std::filesystem::temp_directory_path()/"dash-teach-test.txt";std::filesystem::remove(p);
    assert(t.save(p));dash::TeachingMemory r;assert(r.load(p)&&r.size()==2&&r.advise(b)==false);
    std::filesystem::remove(p);std::cout<<"Teaching successful-prefix, state-matching, persistence tests passed\n";
}
