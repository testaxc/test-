#pragma once
#include "History.hpp"
#include "LocalLearner.hpp"

namespace dash {
constexpr unsigned sessionCount=6;
struct SessionPaths {
    std::filesystem::path timing,neuro,timingHistory,neuroHistory,local,localHistory;
};
class SessionStore {
    std::filesystem::path root;
    std::string prefix;
public:
    SessionStore()=default;
    SessionStore(std::filesystem::path dir,std::string level):root(std::move(dir)),prefix(std::move(level)){}
    SessionPaths paths(unsigned slot)const{
        auto base=prefix+(slot==1?std::string{}:"-s"+std::to_string(slot));
        return {root/(base+"-v031.brain"),root/(base+"-neuro1.brain"),root/(base+"-timing.history"),root/(base+"-neuro.history"),root/(base+"-local2.brain"),root/(base+"-local2.history")};
    }
    unsigned selected()const{
        std::ifstream in(root/(prefix+"-selected.session"));unsigned n=1;
        if(!(in>>n)||n<1||n>sessionCount)return 1;
        return n;
    }
    bool select(unsigned n)const{
        if(n<1||n>sessionCount)return false;
        std::error_code ec;std::filesystem::create_directories(root,ec);if(ec)return false;
        auto target=root/(prefix+"-selected.session"),tmp=target,backup=target;
        tmp+=".tmp";backup+=".bak";
        std::ofstream out(tmp,std::ios::trunc);if(!out)return false;
        out<<n<<'\n';out.close();if(!out)return false;
        std::filesystem::remove(backup,ec);ec.clear();
        bool had=std::filesystem::exists(target,ec);if(ec)return false;
        if(had){std::filesystem::rename(target,backup,ec);if(ec)return false;}
        std::filesystem::rename(tmp,target,ec);
        if(ec){if(had){std::error_code restore;std::filesystem::rename(backup,target,restore);}return false;}
        std::filesystem::remove(backup,ec);return true;
    }
    template<class Brain> static bool loadBrain(Brain& brain,std::filesystem::path const& p){
        std::error_code ec;bool found=std::filesystem::exists(p,ec);
        if(ec)return false;
        return !found||brain.load(p);
    }
};
struct SessionData {
    Learner timing;
    NeuroLearner neuro;
    LocalLearner local;
    History timingHistory,neuroHistory,localHistory;
    bool load(SessionPaths const& p){
        if(!SessionStore::loadBrain(timing,p.timing)||!SessionStore::loadBrain(neuro,p.neuro)||!SessionStore::loadBrain(local,p.local))return false;
        if(!timingHistory.load(p.timingHistory)||!neuroHistory.load(p.neuroHistory)||!localHistory.load(p.localHistory))return false;
        if(!timingHistory.trials.empty())timing.attempts=std::max(timing.attempts,timingHistory.trials.back().attempt);
        if(!neuroHistory.trials.empty())neuro.attempts=std::max(neuro.attempts,neuroHistory.trials.back().attempt);
        if(!localHistory.trials.empty())local.attempts=std::max(local.attempts,localHistory.trials.back().attempt);
        return true;
    }
};
struct SessionSummary {
    unsigned slot=1;
    bool valid=true;
    std::uint64_t timingAttempts=0,neuroAttempts=0;
    float timingBest=-1,neuroBest=-1;
    std::uint64_t localAttempts=0;float localBest=-1;
};
inline SessionSummary sessionSummary(SessionStore const& store,unsigned slot){
    SessionSummary s;s.slot=slot;
    auto p=store.paths(slot);Learner t;NeuroLearner n;LocalLearner l;
    s.valid=SessionStore::loadBrain(t,p.timing)&&SessionStore::loadBrain(n,p.neuro)&&SessionStore::loadBrain(l,p.local);
    s.timingAttempts=t.attempts;s.neuroAttempts=n.attempts;s.timingBest=t.best.percent;s.neuroBest=n.best.percent;s.localAttempts=l.attempts;s.localBest=l.best.percent;
    return s;
}
}
