#include "../src/PredictLearner.hpp"
#include <cassert>
#include <iostream>
int main(){
    using namespace dash;
    // Mirror ball pair: floor and ceiling, shared press inverts both.
    std::array<DualBody,2> pair{{{0,15,0,.9f,1,Mode::Ball,true,false},{0,165,0,.9f,1,Mode::Ball,true,true}}};
    std::vector<Rect> corridor{{-100,500,-30,0,false},{-100,500,180,210,false}};
    // Both have hazards on their current surfaces. Switching must beat staying.
    corridor.push_back({55,70,0,30,true});
    corridor.push_back({55,70,150,180,true});
    auto plan=DualPlanner::plan(pair,false,corridor);
    assert(plan.first.valid&&plan.second.valid);
    assert(plan.first.held==plan.second.held);
    assert(plan.first.safeTicks==plan.second.safeTicks);
    assert(plan.first.path.size()==plan.second.path.size());
    assert(plan.first.safeTicks>30);
    assert(plan.first.path.back().y>15&&plan.second.path.back().y<165);
    // A demo must match both avatars; not simply reuse solo or mismatched dual advice.
    TeachingMemory teacher;
    Example e{100,15,0,Mode::Ball,true,false,true};e.dual=true;e.x2=100;e.y2=165;e.mode2=Mode::Ball;e.ground2=true;e.flipped2=true;
    teacher.observe(e);teacher.commit(200,true);
    assert(teacher.advise(e)==true);
    auto q=e;q.dual=false;assert(!teacher.advise(q).has_value());
    q=e;q.y2-=40;assert(!teacher.advise(q).has_value());
    auto path=std::filesystem::temp_directory_path()/"dash_dual_demo.test";
    assert(teacher.save(path));TeachingMemory restored;assert(restored.load(path));assert(restored.advise(e)==true);
    std::filesystem::remove(path);
    std::cout<<"Dual planner and joint demonstration tests passed\n";
}
