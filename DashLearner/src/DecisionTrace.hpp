#pragma once
#include "PredictLearner.hpp"
#include <deque>
namespace dash {
enum class DecisionReason { Sensor, LongerSurvival, RouteScore, Demonstration, Practice, MistakeVeto, NeuralVote };
inline const char* reasonName(DecisionReason r){
    switch(r){
        case DecisionReason::LongerSurvival:return "Longer estimated survival";
        case DecisionReason::RouteScore:return "Planner route score / tie-break";
        case DecisionReason::Demonstration:return "Matched manual lesson";
        case DecisionReason::Practice:return "Successful practice memory";
        case DecisionReason::NeuralVote:return "Neural vote among safe routes";
        case DecisionReason::MistakeVeto:return "Rejected by mistake memory";
        default:return "Local sensor policy";
    }
}
struct DecisionFrame {
    std::uint64_t run=0;
    Tick tick=0;
    float percent=0,x=0,y=0,vy=0,hazard=300,solid=300;
    Mode mode=Mode::Cube,mode2=Mode::Cube;
    bool dual=false,chosen=false,planned=false,previous=false,valid=false;
    int demo=0; // 0 no match, 1 accepted, 2 rejected
    DecisionReason reason=DecisionReason::Sensor;
    int safe=0,other=0,horizon=0;
    float holdRisk=0,releaseRisk=0;
    std::vector<PPoint> path,alternative,actual,second,secondAlternative,actual2;
    bool died=false,completed=false;
    unsigned deadPlayer=1;
    int object=-1;
    std::string outcome;
    std::size_t newStates=0;
    unsigned newCorrections=0;
};
class DecisionTrace {
    static constexpr std::size_t capacity=192,fatalCapacity=32;
    std::deque<DecisionFrame> records;
    std::vector<DecisionFrame> failure;
    std::size_t active=0;
public:
    void clear(){records.clear();failure.clear();active=0;}
    void segment(){active=0;}
    bool due(std::uint64_t run,Tick tick,Mode mode,bool dual,bool down,int demo,DecisionReason reason)const{
        if(!active||records.empty())return true;
        auto const& last=records.back();
        return last.run!=run||last.mode!=mode||last.dual!=dual||last.chosen!=down||last.demo!=demo||last.reason!=reason||tick-last.tick>=12;
    }
    void observe(Tick tick,PPoint p,bool dual=false,PPoint second={}){
        // Track actual movement only over the short following interval, never across attempts.
        for(std::size_t i=0;i<std::min<std::size_t>(active,16);++i){
            auto& f=records[records.size()-1-i];
            if(tick<f.tick||tick-f.tick>160||f.actual.size()>=82)continue;
            if(f.actual.empty()||std::abs(p.x-f.actual.back().x)>.4f||std::abs(p.y-f.actual.back().y)>.4f){
                f.actual.push_back(p);
                if(dual&&f.dual)f.actual2.push_back(second);
            }
        }
    }
    void push(DecisionFrame f){
        if(records.size()==capacity){records.pop_front();active=std::min(active,records.size());}
        records.push_back(std::move(f));++active;
    }
    void finish(bool won,unsigned player,int object,std::string outcome,std::size_t newStates,unsigned newCorrections){
        if(!active||records.empty())return;
        auto& f=records.back();f.died=!won;f.completed=won;f.deadPlayer=player;f.object=object;f.outcome=std::move(outcome);f.newStates=newStates;f.newCorrections=newCorrections;
        if(!won){auto count=std::min(active,fatalCapacity);failure.assign(records.end()-count,records.end());}
        active=0;
    }
    std::vector<DecisionFrame> recent()const{return {records.begin(),records.end()};}
    std::vector<DecisionFrame> const& lastFailure()const{return failure;}
    DecisionFrame const* latest()const{return records.empty()?nullptr:&records.back();}
};
}
