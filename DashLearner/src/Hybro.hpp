#pragma once
#include "PredictLearner.hpp"

namespace dash {
// Neuro's evolved sensor network can break ties between plausible V3 routes.
// No unmodelled route or imminent collision is accepted merely on a neural vote.
class HybroLearner : public PredictLearner {
public:
    NeuroLearner neural;
    unsigned overrides=0;
    bool choseNeural=false;
    float neuralOutput=0;
    Mode lastOverrideMode=Mode::Cube;
    // A non-aggregate constructor explicitly initializes the base and member.
    // MSVC rejects HybroLearner{} when its explicit constructors would
    // otherwise be selected by implicit aggregate initialization.
    explicit HybroLearner(std::uint32_t seed=std::random_device{}())
        : PredictLearner(seed), neural(seed ^ 0x9e3779b9u) {}
    void begin(bool partial=false){
        PredictLearner::begin(partial);overrides=0;choseNeural=false;neuralOutput=0;
        if(!partial)neural.begin();else neural.abort();
    }
    bool advise(Sense const& first,Prediction const& p,bool planned,int commitment=1,Sense const* second=nullptr){
        choseNeural=false;
        auto const& genome=neural.running?neural.candidate:neural.bestGenome;
        neural.current=first.mode;
        neuralOutput=genome.decision(first);
        if(second){
            float other=genome.decision(*second);
            if((other>0)!=(neuralOutput>0)){neuralOutput=0;return planned;}
            if(std::abs(other)<std::abs(neuralOutput))neuralOutput=other;
        }
        bool vote=neuralOutput>0;
        int selected=p.held==planned?p.safeTicks:p.rejectedTicks;
        int alternative=p.held==planned?p.rejectedTicks:p.safeTicks;
        int minimum=std::max(18,commitment*3);
        if(!p.valid||std::abs(neuralOutput)<.65f||vote==planned||selected<minimum||alternative<minimum||alternative+10<selected)return planned;
        return vote;
    }
    void accepted(bool neuralChoice){choseNeural=neuralChoice;if(neuralChoice){++overrides;lastOverrideMode=neural.current;}}
    bool finish(Score score,bool won,float x){
        if(!running)return false;
        if(neural.running){
            if(!segmentRun&&overrides){neural.current=lastOverrideMode;neural.finish(score,won);}
            else {neural.abort();if(!segmentRun)++neural.stale;}
        }
        return PredictLearner::finish(score,won,x);
    }
    void abort(){neural.abort();PredictLearner::abort();choseNeural=false;}
    bool save(std::filesystem::path const& path)const{
        auto n=path;n+=".neural";return PredictLearner::save(path)&&neural.save(n);
    }
    bool load(std::filesystem::path const& path){
        auto n=path;n+=".neural";std::error_code ec;bool found=std::filesystem::exists(n,ec);
        return !ec&&PredictLearner::load(path)&&(!found||neural.load(n));
    }
};
}
