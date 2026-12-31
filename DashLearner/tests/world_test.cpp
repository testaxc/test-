#include "../src/Sessions.hpp"
#include <cassert>
#include <iostream>
int main(){
    using namespace dash;
    WorldKnowledge w;SensorMap map;map.set({});
    for(unsigned mode=0;mode<modes;++mode){
        w.resetTrack();
        float x=0,y=50,v=0;
        for(int i=0;i<50;++i){w.observe(map,{x,y,v,.9f,1,static_cast<Mode>(mode),false,false,false,i*2});x+=1.3f;y+=v;v-=.045f;}
        auto m=w.motion(static_cast<Mode>(mode),1);assert(m.observations>=45&&m.speed[1].n>=45&&m.acceleration[0].n>=45);
        assert(std::abs(m.acceleration[0].value+.045f)<.001f);
    }
    Rect fake{0,20,40,60,false};fake.interactive=Interactive::YellowOrb;fake.objectId=36;fake.identity=1;
    Rect real=fake;real.left=100;real.right=120;real.identity=2;
    map.set({fake,real});
    // Three distinct airborne attempts inside the core without a response.
    for(int run=0;run<3;++run){
        w.resetTrack();w.observe(map,{7,50,0,.9f,1,Mode::Cube,false,false,false,0});
        for(int i=1;i<=12;++i)w.observe(map,{7+i*.5f,50,0,.9f,1,Mode::Cube,false,false,true,i*2});
    }
    assert(w.fake(fake)&&!w.fake(real)&&w.fakeCount()==1);
    auto objects=map.nearby(10,20,130);assert(objects[0].inactive&&!objects[1].inactive);
    assert(!map.sample(10,50,0,.9f,false,false,false,Mode::Cube).canActivate);
    // Observe two actual impulses on the real instance, not the fake one.
    for(int run=0;run<2;++run){
        w.resetTrack();w.observe(map,{108,50,0,.9f,1,Mode::Cube,false,false,false,0});
        w.observe(map,{109,52,2.4f,.9f,1,Mode::Cube,false,false,true,2});
    }
    assert(w.effect(36,Mode::Cube,1).confirmed());assert(w.effect(36,Mode::Cube,1).impulse.n==2);
    Rect portal{200,220,40,60,false};portal.interactive=Interactive::Portal;portal.objectId=47;portal.identity=3;map.set({portal});
    for(int i=0;i<2;++i){w.resetTrack();w.observe(map,{209,50,0,.9f,1,Mode::Cube,false,false,false,0});w.observe(map,{210,50,0,.9f,1,Mode::Ball,false,false,false,2});}
    assert(w.effect(47,Mode::Cube,1).target(Mode::Cube)==Mode::Ball);
    Rect platform{0,50,0,30,false};platform.objectId=1;map.set({platform});
    w.resetTrack();w.observe(map,{10,46,-.5f,.9f,1,Mode::Ball,false,false,false,0});w.observe(map,{11,45,0,.9f,1,Mode::Ball,true,false,false,2});w.death(1,Mode::Ball,1);
    assert(w.contact(1,Mode::Ball,1).supports==1&&w.contact(1,Mode::Ball,1).deaths==1);
    auto dir=std::filesystem::temp_directory_path()/"dash-world-test";std::filesystem::remove_all(dir);std::filesystem::create_directories(dir);
    SessionStore store(dir,"level-0123456789abcdef"),other(dir,"level-1111111111111111");
    auto path=store.paths(1).predict;assert(w.save(path));WorldKnowledge loaded;assert(loaded.load(path));assert(loaded.fake(fake));assert(loaded.effect(47,Mode::Cube,1).confirmed());
    WorldKnowledge transfer;transfer.import(other.paths(1).predict);assert(transfer.motion(Mode::Ball,1).observations>=45);assert(!transfer.fake(fake));
    assert(transfer.effect(36,Mode::Cube,1).confirmed());transfer.import(other.paths(2).predict);assert(!transfer.effect(36,Mode::Cube,1).confirmed());
    // Retesting a suspected fake during manual teaching can reverse a bad inference.
    map.set({fake});map.setInactive(1);loaded.resetTrack();
    loaded.observe(map,{7,50,0,.9f,1,Mode::Cube,false,false,false,0},0,true);
    loaded.observe(map,{8,52,2.4f,.9f,1,Mode::Cube,false,false,true,2},0,true);
    assert(!loaded.fake(fake)&&!map.nearby(10,20,20)[0].inactive);
    // A multi-action ball trajectory can select a gravity flip to avoid a wall.
    MistakeMemory mem;
    std::vector<Rect> corridor{{-60,150,0,10,false},{-60,150,90,100,false},{30,50,10,45,true}};
    auto plan=DualPlanner::planSingle({0,25,0,.9f,1,Mode::Ball,true,false},false,corridor,&mem,0,1,&w);
    assert(plan.valid&&!plan.path.empty()&&!plan.rejected.empty());
    assert(store.clear(1,3));assert(!std::filesystem::exists(path.string()+".world"));
    std::filesystem::remove_all(dir);std::cout<<"World observations, fake orb isolation, effect learning, transfer, reset and single-mode planning passed\n";
}
