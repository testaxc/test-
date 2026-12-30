#include "../src/PredictLearner.hpp"
#include <cassert>
#include <iostream>
int main(){
    dash::PhysicsEstimate p;p.hasFloor=true;p.floor=15;
    dash::CubePlanner planner;
    auto empty=planner.plan(0,15,true,false,p,{});
    assert(empty.valid&&!empty.held&&empty.safeTicks==dash::CubePlanner::horizonTicks);
    assert(empty.jumpHeight>60&&empty.jumpHeight<73&&empty.jumpRange>110&&empty.jumpRange<135);
    // A normal first jump is a real block-scale arc, not a tiny hop.
    auto hazard=planner.plan(0,15,true,false,p,{{100,115,0,25,true}});
    assert(hazard.safeTicks==dash::CubePlanner::horizonTicks);
    auto solid=planner.plan(0,45,true,false,p,{{-30,110,0,30,false}});
    assert(solid.safeTicks==dash::CubePlanner::horizonTicks);
    // Calibrate from actual native velocity and two progress increments per full step.
    for(int halfSteps:{1,2}){
        dash::PhysicsEstimate observer;
        float x=0,y=15,v=11.18f/4,g=.958f/16,dt=halfSteps*.5f;
        observer.observe(x,y,true,false,0,0,.9f);
        for(int i=1;i<=80;i++){
            x+=p.speed*dt;y+=v*dt-.5f*g*dt*dt;v-=g*dt;
            observer.observe(x,y,false,true,i*halfSteps,v*4,.9f);
            assert(observer.jump>2.5f&&observer.jump<3.1f&&observer.gravity>.045f&&observer.gravity<.075f);
        }
        assert(observer.takeoffs>=1&&observer.jumpSamples>=1&&observer.gravitySamples>0);
        assert(std::abs(observer.speed-p.speed)<.05f);
        assert(std::abs(observer.velocity-v)<.1f);
    }
    // Poisoned tiny takeoff data cannot make the standard cube's arc collapse.
    dash::PhysicsEstimate observer;observer.observe(0,15,true,false,0,0,.9f);
    observer.observe(1.3,15.3,false,true,2,.5f,.9f);
    assert(observer.jump>2.5f);
    dash::PredictLearner n(42);n.begin();dash::SensorMap map;map.set({{100,115,0,20,true}});
    auto s=map.sample(0,15,0,1,true,false,false,dash::Mode::Cube);
    n.drive(map,s,0,15,true,false,false,0,0,0,.9f);
    assert(n.prediction.valid&&n.planning&&!n.prediction.path.empty());
    n.finish({5,120,.5},false,100);assert(n.attempts==1&&n.deaths==1);
    // Longer synthetic course using normal-size cube parameters and
    // conservative rectangles, distinct from any official level.
    std::vector<dash::Rect> course{{100,115,0,23,true},{260,290,0,30,false},{465,483,0,23,true}};
    float x=0,y=15,v=0;bool grounded=true,held=false;unsigned jumps=0;
    for(int i=0;i<480;++i){
        if(i%2==0){p.velocity=v;held=planner.plan(x,y,grounded,held,p,course).held;}
        if(grounded&&held){v=p.jump;grounded=false;++jumps;}
        float old=y;x+=p.speed;y+=v;v=std::max(-3.75f,v-p.gravity);grounded=false;
        if(v<=0){
            float landing=p.floor;
            for(auto r:course)if(!r.hazard&&x+12>r.left&&x-12<r.right&&old-15>=r.top-1.4f&&y-15<=r.top)landing=std::max(landing,r.top+15);
            if(y<=landing&&old>=landing-2){y=landing;v=0;grounded=true;}
        }
        for(auto r:course){
            bool collision=r.hazard?(x+12>r.left+1.95f&&x-12<r.right-std::min(4.f,(r.right-r.left)*.13f)&&y+12>r.bottom&&y-12<r.top-2.76f):
                (x+11>r.left&&x-11<r.right&&y+11>r.bottom&&y-11<r.top);
            assert(!collision);
        }
    }
    assert(x>600&&jumps>=3);
    // Triangle is solid only on the occupied side of its diagonal.
    dash::Rect floor{0,30,0,30,false,true,true,0,30};
    dash::Rect ceiling{0,30,0,30,false,true,false,0,30};
    assert(!floor.overlaps(5,25,2,2)&&floor.overlaps(25,5,2,2));
    assert(ceiling.overlaps(5,25,2,2)&&!ceiling.overlaps(25,5,2,2));
    auto wave=dash::ModeTrajectory::preview(dash::Mode::Wave,0,20,0,.9f,false,false,true,1,{});
    assert(wave.valid&&wave.approximate&&wave.path.back().y>20&&wave.rejected.back().y<20);
    for(unsigned m=0;m<dash::modes;++m){
        auto preview=dash::ModeTrajectory::preview(static_cast<dash::Mode>(m),0,50,0,.9f,false,false,false,1,{});
        assert(preview.valid&&!preview.path.empty()&&!preview.rejected.empty());
    }
    auto ship=dash::FlightPlanner::plan(dash::Mode::Ship,0,45,0,.9f,false,false,1,
        {{-10,140,0,20,false},{-10,140,80,100,false}});
    assert(ship.valid&&ship.safeTicks==ship.horizon);
    auto wavePlan=dash::FlightPlanner::plan(dash::Mode::Wave,0,45,0,.9f,false,false,1,
        {{-10,140,0,20,false},{-10,140,80,100,false}});
    assert(wavePlan.safeTicks==wavePlan.horizon);
    // Actual repeated failures must modify the chosen route even if the model
    // incorrectly thinks an empty-looking course can be traversed by waiting.
    dash::MistakeMemory memory;
    for(int attempt=0;attempt<4;++attempt){
        memory.begin();
        for(int i=0;i<10;++i)memory.observe(s,i*4.f,15,0,true,false,false,i*6,80);
        memory.finish(40,15,dash::Mode::Cube,58,false,0,8);
    }
    assert(memory.penalty(0,15,0,dash::Mode::Cube,true,false,false)>2);
    assert(memory.penalty(0,15,0,dash::Mode::Cube,true,false,true)==0);
    assert(memory.corrections==4&&memory.margin(40,15,dash::Mode::Cube)>1);
    auto adapted=planner.plan(0,15,true,false,p,{},0,&memory);
    assert(adapted.held&&adapted.safeTicks==adapted.horizon);
    auto priorRisk=memory.penalty(0,15,0,dash::Mode::Cube,true,false,false);
    memory.begin();memory.observe(s,0,15,0,true,false,false,0,80);
    memory.observe(s,70,15,0,true,false,true,120,80);
    assert(memory.penalty(0,15,0,dash::Mode::Cube,true,false,false)<priorRisk);
    // Early observed takeoff: penalize pressing, not the preceding waits.
    dash::PredictLearner early(42);
    early.mistakes.begin();
    early.mistakes.observe(s,0,15,0,true,false,false,0,0);
    early.mistakes.observe(s,18,15,0,true,false,true,28,0);
    early.mistakes.observe(s,20,20,2.7f,false,false,true,30,0);
    early.mistakes.observe(s,125,25,-2.4f,false,false,false,190,0);
    early.mistakes.finish(130,20,dash::Mode::Cube,200,false,0,8);
    assert(early.mistakes.penalty(18,15,0,dash::Mode::Cube,true,false,true)>=3.5f);
    assert(early.mistakes.penalty(0,15,0,dash::Mode::Cube,true,false,false)==0);
    early.prediction.valid=true;early.prediction.safeTicks=180;early.prediction.held=false;
    assert(early.rejectDemo(s,18,15,0,true,false,true,false));
    // Actual ship decisions are learned separately from cube approaches.
    auto flying=s;flying.mode=dash::Mode::Ship;flying.input[10]=0;
    for(int attempt=0;attempt<4;++attempt){
        memory.begin();memory.observe(flying,0,45,0,false,false,true,0,80);
        memory.observe(flying,15,48,.8f,false,false,true,20,80);
        memory.finish(20,50,dash::Mode::Ship,24,false,1,1);
    }
    assert(memory.penalty(0,45,0,dash::Mode::Ship,false,false,true)>2);
    auto cleanShip=dash::FlightPlanner::plan(dash::Mode::Ship,0,45,0,.9f,false,true,1,{});
    auto adaptedShip=dash::FlightPlanner::plan(dash::Mode::Ship,0,45,0,.9f,false,true,1,{},.075f,.055f,0,&memory);
    assert(adaptedShip.valid&&!adaptedShip.held);
    // Interactives are not walls; a cube may choose to activate or skip them.
    using I=dash::Interactive;
    assert(dash::interactionFor(36)==I::YellowOrb&&dash::interactionFor(35)==I::YellowPad);
    assert(dash::interactionFor(13)==I::Portal&&dash::interactionFor(1)==I::None);
    dash::Rect orb{-3,3,47,53,false};orb.interactive=I::YellowOrb;
    dash::Rect pad{-3,3,10,20,false};pad.interactive=I::YellowPad;
    dash::Rect portal{30,45,0,90,false};portal.interactive=I::Portal;
    dash::SensorMap interactions;interactions.set({orb,pad,portal});
    auto sensing=interactions.sample(0,50,-8,.9f,false,false,false,dash::Mode::Cube);
    assert(sensing.hazardDistance==300&&sensing.solidDistance==300&&sensing.interactive==I::YellowOrb&&sensing.canActivate);
    auto arcModel=p;arcModel.velocity=-2.f;
    auto skip=planner.plan(0,50,false,false,arcModel,{orb,portal});
    assert(!skip.held&&skip.safeTicks==skip.horizon);
    auto activate=planner.plan(0,50,false,false,arcModel,{orb,{10,75,0,45,true}});
    assert(activate.held&&activate.safeTicks>activate.rejectedTicks&&activate.path[1].y>50);
    arcModel.velocity=0;
    auto jumpPad=planner.plan(0,15,true,false,arcModel,{pad});
    assert(!jumpPad.held&&jumpPad.safeTicks==jumpPad.horizon&&jumpPad.path[1].y>22);
    // Flight modes must not collide with the portal's activation rectangle.
    auto portalFlight=dash::FlightPlanner::plan(dash::Mode::Ship,0,45,0,.9f,false,false,1,{portal});
    assert(portalFlight.safeTicks==portalFlight.horizon);
    dash::MistakeMemory orbMemory;
    orbMemory.begin();orbMemory.observe(sensing,0,50,-2,false,false,false,0,0);
    orbMemory.finish(15,35,dash::Mode::Cube,22,false,0,8);
    assert(orbMemory.penalty(0,50,-2,dash::Mode::Cube,false,false,false)>=3.5f);
    // Empty corners in a circle/diamond AABB must not be false collision hits.
    dash::Rect saw{0,40,0,40,true};saw.circle(20,20,20);
    assert(!saw.overlaps(2,2,1,1)&&saw.overlaps(20,20,2,2));
    assert(saw.high(20,20)==40&&saw.high(0,0)==20);
    dash::Rect diamond{0,40,0,40,false};
    diamond.polygon({{{20,0},{40,20},{20,40},{0,20}}});
    assert(!diamond.overlaps(2,2,1,1)&&diamond.overlaps(20,20,2,2));
    assert(std::abs(diamond.high(5,5)-25)<.001f);
    // A checkpoint completion never counts as a full completion or replaces records.
    dash::PredictLearner segment(42);
    segment.begin();segment.finish({12,100,.4},false,100);
    auto oldBest=segment.best.percent;
    segment.begin(true);segment.drive(map,s,0,15,true,false,false,0,0,0,.9f);
    segment.finish({40,160,.6},true,200);
    assert(segment.best.percent==oldBest&&segment.wins==0&&segment.burstBonus==0&&segment.positive==45);
    // A new level inherits relative-state preferences, but not scores.
    auto dir=std::filesystem::temp_directory_path()/"dash-transfer-test";
    std::filesystem::remove_all(dir);
    auto a=dir/"level-aaaaaaaaaaaaaaaa-predict1.brain",b=dir/"level-bbbbbbbbbbbbbbbb-predict1.brain";
    dash::PredictLearner teacher(1),student(2);
    teacher.begin();
    for(int i=0;i<40;++i)teacher.planDecision(s,i*10.f,i*4,true);
    teacher.mistakes=memory;
    assert(teacher.save(a));student.importKnowledge(b);
    assert(student.mistakes.importedSize()>0&&student.mistakes.size()==0);
    assert(student.mistakes.generalPenalty(flying,true)>0);
    dash::PredictLearner restored(3);assert(restored.load(a));
    assert(restored.mistakes.corrections==memory.corrections&&restored.mistakes.size()==memory.size());
    assert(student.importedCount()>0&&student.attempts==0&&student.best.percent<0);
    assert(student.transferValue(s,dash::LocalAction::HoldShort)>0);
    auto different=s;different.mode=dash::Mode::Wave;
    assert(student.transferValue(different,dash::LocalAction::HoldShort)==0);
    std::filesystem::remove_all(dir);
    std::cout<<"Normal jump height "<<empty.jumpHeight<<"u range "<<empty.jumpRange<<"u; synthetic course passed with "<<jumps<<" jumps\n";
}
