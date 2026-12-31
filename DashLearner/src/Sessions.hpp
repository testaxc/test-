#pragma once
#include "History.hpp"
#include "Hybro.hpp"
#include <chrono>
#include <set>

namespace dash {
constexpr unsigned sessionCount=6;
struct SessionPaths {
    std::filesystem::path timing,neuro,timingHistory,neuroHistory,local,localHistory,predict,predictHistory,hybro,hybroHistory;
};
class SessionStore {
    std::filesystem::path root;
    std::string prefix;
public:
    SessionStore()=default;
    SessionStore(std::filesystem::path dir,std::string level):root(std::move(dir)),prefix(std::move(level)){}
    SessionPaths paths(unsigned slot)const{
        auto base=prefix+(slot==1?std::string{}:"-s"+std::to_string(slot));
        return {root/(base+"-v031.brain"),root/(base+"-neuro1.brain"),root/(base+"-timing.history"),root/(base+"-neuro.history"),root/(base+"-local2.brain"),root/(base+"-local2.history"),root/(base+"-predict1.brain"),root/(base+"-predict1.history"),root/(base+"-hybro1.brain"),root/(base+"-hybro1.history")};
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
private:
    std::vector<std::filesystem::path> fileBases(unsigned slot,int mode)const{
        auto p=paths(slot);std::vector<std::filesystem::path> bases;
        auto add=[&](int m,std::filesystem::path const& brain,std::filesystem::path const& history){
            if(mode!=-1&&mode!=m)return;
            bases.push_back(brain);bases.push_back(history);
            if(m>=2){auto q=brain;q+=".general";bases.push_back(q);}
            if(m>=3)for(auto suffix:{".physics",".teach",".practice",".mistakes",".dual1.mistakes",".dual2.mistakes",".world"}){
                auto q=brain;q+=suffix;bases.push_back(q);
            }
        };
        add(0,p.timing,p.timingHistory);add(1,p.neuro,p.neuroHistory);add(2,p.local,p.localHistory);add(3,p.predict,p.predictHistory);add(4,p.hybro,p.hybroHistory);
        if(mode==-1||mode==4){auto n=p.hybro;n+=".neural";bases.push_back(n);}
        return bases;
    }
    bool collect(unsigned slot,int mode,std::vector<std::filesystem::path>& files)const{
        std::error_code ec;
        for(auto const& base:fileBases(slot,mode))for(auto suffix:{"",".tmp",".bak"}){
            auto file=base;file+=suffix;
            if(std::filesystem::exists(file,ec)){
                if(!std::filesystem::is_regular_file(file,ec)||ec)return false;
                files.push_back(file);
            }
            if(ec)return false;
        }
        return true;
    }
    bool archive(std::vector<std::filesystem::path> const& files,std::string const& label)const{
        if(files.empty())return true;
        auto stamp=std::chrono::system_clock::now().time_since_epoch().count();
        auto backupRoot=root/"cleared-training";std::error_code ec;
        std::filesystem::create_directories(backupRoot,ec);if(ec)return false;
        auto backup=backupRoot/(label+"-"+std::to_string(stamp));
        if(!std::filesystem::create_directory(backup,ec)||ec)return false;
        std::vector<std::filesystem::path> moved;
        for(auto const& file:files){
            std::filesystem::rename(file,backup/file.filename(),ec);
            if(ec){
                for(auto it=moved.rbegin();it!=moved.rend();++it){
                    std::error_code rollback;std::filesystem::rename(backup/it->filename(),*it,rollback);
                }
                return false;
            }
            moved.push_back(file);
        }
        return true;
    }
public:
    // Clear only the current level, leaving a recovery archive.
    bool clear(unsigned slot,int mode=-1)const{
        if(slot<1||slot>sessionCount||mode< -1||mode>4)return false;
        std::vector<std::filesystem::path> files;
        return collect(slot,mode,files)&&archive(files,prefix+"-s"+std::to_string(slot));
    }
    // All levels in one selected slot, not all six slots. Only recognise the
    // mod's level hash and known save filenames; never recurse into archives.
    bool clearAcrossLevels(unsigned slot)const{
        if(slot<1||slot>sessionCount)return false;
        std::error_code ec;if(!std::filesystem::exists(root,ec))return !ec;
        std::set<std::string> levels{prefix};
        for(std::filesystem::directory_iterator it(root,ec),end;!ec&&it!=end;it.increment(ec)){
            auto name=it->path().filename().string();
            if(name.size()<=22||!name.starts_with("level-")||name[22]!='-')continue;
            auto hash=name.substr(6,16);
            if(hash.find_first_not_of("0123456789abcdefABCDEF")!=std::string::npos)continue;
            levels.insert(name.substr(0,22));
        }
        if(ec)return false;
        std::vector<std::filesystem::path> files;
        for(auto const& level:levels)if(!SessionStore(root,level).collect(slot,-1,files))return false;
        return archive(files,"all-levels-s"+std::to_string(slot));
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
    PredictLearner predict;
    HybroLearner hybro;
    History timingHistory,neuroHistory,localHistory,predictHistory,hybroHistory;
    bool load(SessionPaths const& p){
        if(!SessionStore::loadBrain(timing,p.timing)||!SessionStore::loadBrain(neuro,p.neuro)||!SessionStore::loadBrain(local,p.local)||!SessionStore::loadBrain(predict,p.predict)||!SessionStore::loadBrain(hybro,p.hybro))return false;
        if(!timingHistory.load(p.timingHistory)||!neuroHistory.load(p.neuroHistory)||!localHistory.load(p.localHistory)||!predictHistory.load(p.predictHistory)||!hybroHistory.load(p.hybroHistory))return false;
        if(!timingHistory.trials.empty())timing.attempts=std::max(timing.attempts,timingHistory.trials.back().attempt);
        if(!neuroHistory.trials.empty())neuro.attempts=std::max(neuro.attempts,neuroHistory.trials.back().attempt);
        if(!localHistory.trials.empty())local.attempts=std::max(local.attempts,localHistory.trials.back().attempt);
        if(!predictHistory.trials.empty())predict.attempts=std::max(predict.attempts,predictHistory.trials.back().attempt);
        if(!hybroHistory.trials.empty())hybro.attempts=std::max(hybro.attempts,hybroHistory.trials.back().attempt);
        return true;
    }
};
struct SessionSummary {
    unsigned slot=1;
    bool valid=true;
    std::uint64_t timingAttempts=0,neuroAttempts=0;
    float timingBest=-1,neuroBest=-1;
    std::uint64_t localAttempts=0;float localBest=-1;
    std::uint64_t predictAttempts=0;float predictBest=-1;
    std::uint64_t hybroAttempts=0;float hybroBest=-1;
};
inline SessionSummary sessionSummary(SessionStore const& store,unsigned slot){
    SessionSummary s;s.slot=slot;
    auto p=store.paths(slot);Learner t;NeuroLearner n;LocalLearner l;PredictLearner v;HybroLearner h;
    s.valid=SessionStore::loadBrain(t,p.timing)&&SessionStore::loadBrain(n,p.neuro)&&SessionStore::loadBrain(l,p.local)&&SessionStore::loadBrain(v,p.predict)&&SessionStore::loadBrain(h,p.hybro);
    s.timingAttempts=t.attempts;s.neuroAttempts=n.attempts;s.timingBest=t.best.percent;s.neuroBest=n.best.percent;s.localAttempts=l.attempts;s.localBest=l.best.percent;s.predictAttempts=v.attempts;s.predictBest=v.best.percent;s.hybroAttempts=h.attempts;s.hybroBest=h.best.percent;
    return s;
}
}
