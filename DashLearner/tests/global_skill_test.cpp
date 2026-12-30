#include "../src/Sessions.hpp"
#include "../src/NoclipGuard.hpp"
#include <cassert>
#include <iostream>
int main(){
    using namespace dash;
    auto dir=std::filesystem::temp_directory_path()/"dash-global-skill-test";
    std::filesystem::remove_all(dir);
    SessionStore a(dir,"level-aaaaaaaaaaaaaaaa"),b(dir,"level-bbbbbbbbbbbbbbbb");
    PredictLearner mentor(1);mentor.begin();
    SensorMap map;map.set({{40,50,0,20,true}});
    auto s=map.sample(0,15,0,.9f,true,false,false,Mode::Cube);
    for(int i=0;i<36;++i)mentor.planDecision(s,i*10.f,i*8,true);
    auto p=a.paths(1).predict;assert(mentor.save(p));
    PredictLearner pupil(2);pupil.importKnowledge(b.paths(1).predict);
    assert(pupil.importedCount()>0&&pupil.similarCount()>0&&pupil.binaryTransferBias(s)>.5f);
    auto similar=s;similar.input[13]=.4f; // original width bin 0, neighbouring bin 1
    assert(LocalLearner::generalKey(s)!=LocalLearner::generalKey(similar));
    assert(LocalLearner::coarseKey(LocalLearner::generalKey(s))==LocalLearner::coarseKey(LocalLearner::generalKey(similar)));
    assert(pupil.transferValue(similar,LocalAction::HoldShort)>0);
    similar.mode=Mode::Ship;assert(pupil.transferValue(similar,LocalAction::HoldShort)==0);
    // Global slot reset includes actual files, sidecars and crash-recovery copies, not other slots.
    auto p2=b.paths(1).predict;assert(pupil.save(p2));auto keep=b.paths(2).predict;assert(mentor.save(keep));
    std::ofstream(p.string()+".practice")<<"test";
    std::ofstream(p.string()+".mistakes.bak")<<"test";
    std::ofstream(dir/"unrelated.txt")<<"keep";
    assert(a.clearAcrossLevels(1));
    assert(!std::filesystem::exists(p)&&!std::filesystem::exists(p2)&&!std::filesystem::exists(p.string()+".practice")&&!std::filesystem::exists(p.string()+".mistakes.bak"));
    assert(std::filesystem::exists(keep)&&std::filesystem::exists(dir/"unrelated.txt"));
    pupil.importKnowledge(p2);assert(pupil.importedCount()==0&&pupil.similarCount()==0);
    assert(std::filesystem::exists(dir/"cleared-training"));
    bool archived=false;for(auto const& entry:std::filesystem::directory_iterator(dir/"cleared-training"))if(std::filesystem::exists(entry.path()/p.filename())&&std::filesystem::exists(entry.path()/p2.filename())&&std::filesystem::exists(entry.path()/(p.filename().string()+".practice")))archived=true;assert(archived);
    assert(a.clearAcrossLevels(1));assert(!a.clearAcrossLevels(0));
    std::filesystem::remove_all(dir);
    NoclipGuard g;assert(g.observe(0,0,false)&&!g.invalid());
    assert(!g.observe(2,20,true)&&!g.invalid());
    assert(!g.observe(4,23,true)&&!g.invalid());
    assert(!g.observe(6,26,true)&&g.invalid());
    assert(!g.observe(8,80,false));assert(g.observe(100,130,false)&&g.invalid());
    g.reset();assert(!g.invalid());g.manual=true;g.reset();assert(g.invalid());
    g.preventDeath(200);assert(g.blocked&&g.invalid());assert(g.observe(200,301,false));
    std::cout<<"Global reset, similar situation transfer, and noclip guard tests passed\n";
}
