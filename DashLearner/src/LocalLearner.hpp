#pragma once
#include "Neuro.hpp"
#include <unordered_map>
#include <deque>

namespace dash {
// A spatially-local, sensor-driven action-value controller. Never stores click timestamps.
enum class LocalAction:unsigned { Wait,Tap,HoldShort,HoldLong,Release,Count };
constexpr unsigned actionCount=static_cast<unsigned>(LocalAction::Count);
inline char const* actionName(LocalAction a){
    constexpr char const* names[]={"Wait","Tap","Hold","Long hold","Release"};
    return names[static_cast<unsigned>(a)];
}
struct LocalState {
    std::array<float,actionCount> value{};
    std::array<unsigned,actionCount> visits{};
};
class LocalLearner {
    struct Decision{std::uint64_t key;LocalAction action;float x;Tick tick;std::uint64_t general=0;};
    std::mt19937 rng;
    std::unordered_map<std::uint64_t,LocalState> states, general, imported, importedCoarse;
    std::deque<Decision> transferable;
    std::vector<Decision> demoPending;
    Tick demoTick=-100;
    Tick lastPlanRecord=-100;
    bool boosted=false;
    Tick boostTick=-1000;
    std::deque<Decision> recent;
    bool pending=false,startedHeld=false;
    Decision active{};
    Tick releaseUntil=0,pressUntil=0;
    float lastDeathX=0,paidProgress=0;
    unsigned repeated=0;
    static constexpr std::size_t stateLimit=100000;
    static unsigned idx(LocalAction a){return static_cast<unsigned>(a);}
    static int segment(float x){return static_cast<int>(std::clamp(std::floor(x/90.f),-100000.f,100000.f));}
    static unsigned distanceBin(float d){return d<16?0:d<34?1:d<55?2:d<80?3:d<120?4:5;}
    bool frontier(float x)const{return segmentRun||!knownFrontier||x>=furthestX-180.f||(repeated>=3&&std::abs(x-lastDeathX)<150.f);}
public:
    Score best,last;
    std::uint64_t attempts=0,deaths=0,wins=0;
    float furthestX=0,positive=0,negative=0,burstBonus=0;
    bool knownFrontier=false,running=false,held=false,segmentRun=false;
    Mode current=Mode::Cube;
    LocalAction action=LocalAction::Wait;
    Tick nextDecision=0;
    explicit LocalLearner(std::uint32_t seed=std::random_device{}()):rng(seed){}
    static std::uint64_t key(Sense const& s,float x){
        auto const& a=s.input;
        // Spatial cells PLUS immediate sensory state; not elapsed time or a click replay.
        std::uint64_t k=static_cast<std::uint64_t>(segment(x)+100000);
        k=k*8+static_cast<unsigned>(s.mode);
        k=k*6+distanceBin(std::min(s.hazardDistance,s.solidDistance));
        k=k*2+(a[10]>.5f);k=k*2+(a[12]>.5f);k=k*2+(a[11]>.5f);
        k=k*3+(a[8]<-.12f?0:a[8]>.12f?2:1);
        k=k*2+(a[1]>.65f||a[4]>.65f);
        if(s.interactive!=Interactive::None&&s.interactiveDistance<75)
            k|=(std::uint64_t(static_cast<unsigned>(s.interactive)*8+distanceBin(s.interactiveDistance)+1)<<48);
        return k;
    }
    // No world coordinate, elapsed time or level identity in the transfer key.
    static std::uint64_t generalKey(Sense const& s){
        auto const& a=s.input;
        std::uint64_t k=static_cast<unsigned>(s.mode)+1;
        auto bin=[&](float v){k=k*4+static_cast<unsigned>(std::clamp(v*4,0.f,3.f));};
        k=k*6+distanceBin(s.hazardDistance);k=k*6+distanceBin(s.solidDistance);
        for(int i:{1,2,4,5,6,7,9,13,14})bin(a[i]);
        k=k*3+(a[8]<-.12f?0:a[8]>.12f?2:1);
        for(int i:{10,11,12})k=k*2+(a[i]>.5f);
        if(s.interactive!=Interactive::None&&s.interactiveDistance<75)
            k|=(std::uint64_t(static_cast<unsigned>(s.interactive)*8+distanceBin(s.interactiveDistance)+1)<<48);
        return k;
    }
    // Derive a second, less brittle context from the legacy exact key. Keep
    // mode, velocity, gravity, held/ground, exact distance bins, speed, and
    // interaction identity. Group only neighbouring geometry bins.
    static std::uint64_t coarseKey(std::uint64_t exact){
        auto interactive=exact>>48;auto k=exact&((std::uint64_t(1)<<48)-1);
        auto flags=k%8;k/=8;auto velocity=k%3;k/=3;
        std::array<unsigned,9> bins{};
        for(int i=8;i>=0;--i){bins[i]=static_cast<unsigned>(k%4);k/=4;}
        auto solid=k%6;k/=6;auto hazard=k%6;k/=6;
        std::uint64_t out=(k*6+hazard)*6+solid;
        for(unsigned i=0;i<bins.size();++i)out=out*4+(i==6?bins[i]:bins[i]/2);
        return (((out*3+velocity)*8+flags)&((std::uint64_t(1)<<48)-1))|(interactive<<48);
    }
    std::size_t importedCount()const{return imported.size();}
    std::size_t similarCount()const{return importedCoarse.size();}
    float transferValue(Sense const& s,LocalAction a)const{
        auto k=generalKey(s);auto i=idx(a);
        auto score=[&](auto const& table,std::uint64_t key,float weight,float visits){
            auto it=table.find(key);if(it==table.end())return 0.f;
            float confidence=std::min(1.f,it->second.visits[i]/visits);
            return std::clamp(it->second.value[i],-4.f,4.f)*confidence*weight;
        };
        float exact=score(imported,k,1.05f,5.f);
        auto match=imported.find(k);
        // Only fall back to similar geometry when exact evidence is scarce.
        float trust=match==imported.end()?0.f:std::min(1.f,match->second.visits[i]/5.f);
        return score(general,k,.55f,4.f)+exact+(1.f-trust)*score(importedCoarse,coarseKey(k),.65f,12.f);
    }
    float binaryTransferBias(Sense const& s)const{
        float hold=std::max({transferValue(s,LocalAction::HoldShort),transferValue(s,LocalAction::HoldLong),.8f*transferValue(s,LocalAction::Tap)});
        float up=std::max(transferValue(s,LocalAction::Wait),transferValue(s,LocalAction::Release));
        return std::clamp(hold-up,-6.f,6.f);
    }
    void learnGeneral(Decision const& d,float reward){
        if(!d.general)return;
        if(general.size()>=stateLimit&&!general.contains(d.general))return;
        auto& st=general[d.general];auto i=idx(d.action);
        if(st.visits[i]<1000000)++st.visits[i];
        st.value[i]=std::clamp(st.value[i]+.20f*(reward-st.value[i]),-8.f,8.f);
    }
    // Credit actions only after surviving enough distance to provide evidence.
    void observeSuccess(float x){
        while(!transferable.empty()&&x-transferable.front().x>=45.f){
            learnGeneral(transferable.front(),2.f);transferable.pop_front();
        }
    }
    void remember(Decision const& d){
        if(transferable.size()>=64)transferable.pop_front();
        transferable.push_back(d);
    }
    void observeDemo(Sense const& s,float x,Tick tick,bool down){
        auto a=down?LocalAction::HoldShort:LocalAction::Wait;
        if(!demoPending.empty()&&tick-demoTick<8&&demoPending.back().action==a)return;
        demoTick=tick;
        if(demoPending.size()<stateLimit)demoPending.push_back({key(s,x),a,x,tick,generalKey(s)});
    }
    void commitDemo(float reached,bool complete){
        std::unordered_map<std::uint64_t,unsigned> seen;
        for(auto const& d:demoPending)if(complete||reached-d.x>=40.f){
            auto mask=1u<<idx(d.action);auto& n=seen[d.general];
            if(!(n&mask)){learnGeneral(d,6.f);n|=mask;}
        }
        demoPending.clear();demoTick=-100;
    }
    void clearDemo(){demoPending.clear();demoTick=-100;}
    void noteBest(float percent,Tick tick,bool terminal=false){
        if(segmentRun||boosted||percent<=std::max(0.f,best.percent)+.05f)return;
        boosted=true;boostTick=tick;burstBonus=20.f;positive+=burstBonus;
        // Terminal-only breakthroughs still get a recorded reward, but do not
        // positively reinforce the fatal decision.
        if(!terminal&&pending){learn(active,12.f);learnGeneral(active,5.f);}
        if(!recent.empty()){learn(recent.back(),8.f);learnGeneral(recent.back(),4.f);}
    }
    bool burstActive(Tick tick)const{return boosted&&tick-boostTick<288;}
    void planDecision(Sense const& s,float x,Tick tick,bool down){
        observeSuccess(x);
        if(tick-lastPlanRecord<4)return;
        lastPlanRecord=tick;
        if(pending){recent.push_back(active);if(recent.size()>3)recent.pop_front();}
        current=s.mode;action=down?LocalAction::HoldShort:LocalAction::Wait;
        active={key(s,x),action,x,tick,generalKey(s)};pending=true;remember(active);
    }
    void resetAction(){pending=false;recent.clear();transferable.clear();held=false;lastPlanRecord=-100;}
    static bool readGeneral(std::filesystem::path const& path,std::unordered_map<std::uint64_t,LocalState>& out){
        std::ifstream in(path);std::string magic;std::size_t n;
        if(!(in>>magic>>n)||magic!="DASHGENERAL1"||n>stateLimit)return false;
        std::unordered_map<std::uint64_t,LocalState> data;
        for(std::size_t j=0;j<n;++j){
            std::uint64_t k;LocalState st;if(!(in>>k))return false;
            for(unsigned i=0;i<actionCount;++i)if(!(in>>st.value[i]>>st.visits[i])||!std::isfinite(st.value[i])||std::abs(st.value[i])>8.f||st.visits[i]>1000000)return false;
            if(!data.emplace(k,st).second)return false;
        }
        out=std::move(data);return true;
    }
    bool saveGeneral(std::filesystem::path path)const{
        path+=".general";auto tmp=path;tmp+=".tmp";auto bak=path;bak+=".bak";
        std::ofstream out(tmp,std::ios::trunc);if(!out)return false;
        out.precision(8);out<<"DASHGENERAL1 "<<general.size()<<'\n';
        for(auto const& [k,s]:general){out<<k;for(unsigned i=0;i<actionCount;++i)out<<' '<<s.value[i]<<' '<<s.visits[i];out<<'\n';}
        out.close();if(!out)return false;
        std::error_code ec;std::filesystem::remove(bak,ec);ec.clear();
        bool had=std::filesystem::exists(path,ec);if(ec)return false;
        if(had){std::filesystem::rename(path,bak,ec);if(ec)return false;}
        std::filesystem::rename(tmp,path,ec);if(ec){if(had){std::error_code restore;std::filesystem::rename(bak,path,restore);}return false;}
        std::filesystem::remove(bak,ec);return true;
    }
    void importKnowledge(std::filesystem::path own){
        imported.clear();importedCoarse.clear();own+=".general";
        auto filename=own.filename().string();
        // level- + sixteen hex digits; the remainder determines slot and model.
        if(filename.size()<22)return;
        auto suffix=filename.substr(22);
        std::error_code ec;
        for(std::filesystem::directory_iterator it(own.parent_path(),ec),end;!ec&&it!=end;it.increment(ec)){
            auto file=it->path();auto name=file.filename().string();
            if(file==own||!name.starts_with("level-")||name.size()<22||name.substr(22)!=suffix)continue;
            std::unordered_map<std::uint64_t,LocalState> other;
            if(!readGeneral(file,other))continue;
            for(auto const& [k,s]:other){
                if(imported.size()>=stateLimit&&!imported.contains(k))continue;
                auto& d=imported[k];
                for(unsigned i=0;i<actionCount;++i){
                    unsigned n=std::min(s.visits[i],1000u),prev=d.visits[i];
                    if(n){d.value[i]=(d.value[i]*prev+s.value[i]*n)/(prev+n);d.visits[i]=std::min(1000000u,prev+n);}
                }
            }
        }
        // Build a transient similarity index after exact imports; never write
        // another level's imported votes back as if they were fresh experience.
        for(auto const& [k,st]:imported){
            auto key=coarseKey(k);if(importedCoarse.size()>=stateLimit&&!importedCoarse.contains(key))continue;
            auto& dest=importedCoarse[key];
            for(unsigned i=0;i<actionCount;++i){
                unsigned n=std::min(st.visits[i],1000u),prev=dest.visits[i];if(!n)continue;
                dest.value[i]=(dest.value[i]*prev+st.value[i]*n)/(prev+n);dest.visits[i]=std::min(1000000u,prev+n);
            }
        }
    }
    std::size_t stateCount()const{return states.size();}
    float value(std::uint64_t k,LocalAction a)const{
        auto it=states.find(k);return it==states.end()?0.f:it->second.value[idx(a)];
    }
    // Relative preferences provide a weak starting point, not a fixed jump schedule.
    static std::array<float,actionCount> prior(Sense const& s){
        auto const& a=s.input;
        float d=std::min(s.hazardDistance,s.solidDistance);
        bool ground=a[10]>.5f;
        if(s.mode==Mode::Ship||s.mode==Mode::Wave||s.mode==Mode::Swing){
            float want=2.7f*(a[6]-a[7])-.9f*a[8]+1.2f*(a[0]-a[1])-.15f;
            if(want>0)return {-.45f,.1f,.65f,.15f,-.55f};
            return {.65f,-.45f,-.55f,-.65f,.35f};
        }
        if(s.mode==Mode::Ufo||s.mode==Mode::Ball||s.mode==Mode::Spider){
            if(d<65&&(ground||s.mode==Mode::Ufo))return {-.45f,.8f,.15f,-.15f,-.55f};
            return {.65f,-.2f,-.3f,-.45f,.25f};
        }
        if(ground&&d<66)return {-.55f,.85f,.35f,.15f,-.65f};
        if(!ground&&d<50)return {.15f,-.2f,.35f,.25f,.25f};
        return {.75f,-.3f,-.45f,-.65f,.3f};
    }
    void learn(Decision const& d,float reward){
        auto it=states.find(d.key);
        if(it==states.end()){
            if(states.size()>=stateLimit)return;
            it=states.try_emplace(d.key).first;
        }
        auto& st=it->second;auto i=idx(d.action);
        auto& n=st.visits[i];if(n<1000000)++n;
        float rate=n<5?.35f:.18f;
        st.value[i]=std::clamp(st.value[i]+rate*(reward-st.value[i]),-30.f,15.f);
    }
    LocalAction choose(Sense const& s,float x){
        auto k=key(s,x);auto p=prior(s);
        auto it=states.find(k);
        bool explore=frontier(x);
        float d=std::min(s.hazardDistance,s.solidDistance);
        bool flying=s.mode==Mode::Ship||s.mode==Mode::Wave||s.mode==Mode::Swing||s.mode==Mode::Ufo;
        // Avoid randomly jumping in long empty grounded stretches. Explore at obstacles or in flight.
        float first=-100.f,second=-100.f;
        for(unsigned i=0;i<actionCount;++i){float v=transferValue(s,static_cast<LocalAction>(i));if(v>first){second=first;first=v;}else second=std::max(second,v);}
        bool familiar=first>.65f&&first-second>.35f;
        unsigned exploreRate=repeated>=6?(familiar?22:40):(familiar?8:25);
        if(explore&&(d<130||flying)&&rng()%100<exploreRate)return static_cast<LocalAction>(rng()%actionCount);
        unsigned chosen=0;float score=-100.f;
        for(unsigned i=0;i<actionCount;++i){
            unsigned visits=it==states.end()?0:it->second.visits[i];
            float learned=it==states.end()?0.f:it->second.value[i];
            float v=p[i]+learned+transferValue(s,static_cast<LocalAction>(i))+(explore&&visits==0&&d<130?.12f:0.f);
            if(v>score){score=v;chosen=i;}
        }
        return static_cast<LocalAction>(chosen);
    }
    // One point per newly reached percentage point; no survival/tick farming.
    static float deathPenalty(float percent){return 3.f+.4f*std::clamp(percent,0.f,100.f);}
    float rewardProgress(float percent){
        float now=std::clamp(percent,0.f,100.f);
        float gain=std::max(0.f,now-paidProgress);
        paidProgress=std::max(paidProgress,now);positive+=gain;return gain;
    }
    void begin(bool partial=false){
        segmentRun=partial;++attempts;running=true;held=false;nextDecision=0;current=Mode::Cube;pending=false;recent.clear();positive=negative=burstBonus=0;paidProgress=0;boosted=false;boostTick=-1000;resetAction();
    }
    bool sampleDue(Tick tick,Mode mode)const{return !pending||tick>=nextDecision||mode!=current;}
    bool decide(Sense const& s,float x,Tick tick,float percent){
        if(!running)return false;
        observeSuccess(x);noteBest(percent,tick);
        if(sampleDue(tick,s.mode)){
            if(pending){
                float gain=rewardProgress(percent);
                if(frontier(active.x)&&gain>0.f)learn(active,gain);
                recent.push_back(active);if(recent.size()>3)recent.pop_front();
            }else paidProgress=std::clamp(percent,0.f,100.f);
            if(current!=s.mode)held=false;
            current=s.mode;
            action=choose(s,x);active={key(s,x),action,x,tick,generalKey(s)};pending=true;remember(active);
            startedHeld=held;releaseUntil=tick;pressUntil=tick;
            switch(action){
                case LocalAction::Wait:nextDecision=tick+8;break;
                case LocalAction::Release:nextDecision=tick+16;break;
                case LocalAction::Tap:
                    releaseUntil=tick+(startedHeld?4:0);pressUntil=releaseUntil+8;nextDecision=pressUntil+4;break;
                case LocalAction::HoldShort:pressUntil=tick+24;nextDecision=pressUntil;break;
                case LocalAction::HoldLong:pressUntil=tick+72;nextDecision=pressUntil;break;
                default:nextDecision=tick+8;break;
            }
        }
        held=tick>=releaseUntil&&tick<pressUntil;return held;
    }
    bool finish(Score score,bool won,float x){
        if(!running)return false;
        running=false;held=false;last=score;
        if(won&&!segmentRun)score.percent=100.f;
        observeSuccess(x);noteBest(score.percent,score.tick,!won);
        if(pending){float gain=rewardProgress(score.percent);if(gain>0.f&&frontier(active.x))learn(active,gain);}
        if(won){
            if(!segmentRun)++wins;float bonus=segmentRun?5.f:15.f;positive+=bonus;if(pending)learn(active,bonus);
        }else{
            ++deaths;
            // Single escalating terminal penalty, distributed across recent actions.
            // This is a fixed total, NOT a separate full penalty for every action.
            negative=deathPenalty(score.percent);
            if(pending){
                std::array<Decision,4> credit{};std::array<float,4> weights{.60f,.25f,.10f,.05f};
                credit[0]=active;std::size_t count=1;float total=weights[0];
                for(auto it=recent.rbegin();it!=recent.rend()&&count<credit.size();++it){
                    if(std::abs(x-it->x)<=150.f){credit[count]=*it;total+=weights[count];++count;}
                }
                for(std::size_t i=0;i<count;++i){learn(credit[i],-negative*weights[i]/total);learnGeneral(credit[i],-std::min(8.f,negative*weights[i]/total));}
            }
            if(std::abs(x-lastDeathX)<40.f)++repeated;else repeated=1;
            lastDeathX=x;
        }
        pending=false;recent.clear();transferable.clear();
        if(!segmentRun&&(!knownFrontier||x>furthestX)){furthestX=x;knownFrontier=true;}
        bool better=score.percent>best.percent+.0001f||(std::abs(score.percent-best.percent)<=.0001f&&score.tick>best.tick);
        if(!segmentRun&&(better||won)){best=score;return true;}return false;
    }
    void abort(){running=false;resetAction();}
    bool save(std::filesystem::path const& path)const{
        auto tmp=path;tmp+=".tmp";auto bak=path;bak+=".bak";
        std::error_code ec;std::filesystem::create_directories(path.parent_path(),ec);if(ec)return false;
        std::ofstream out(tmp,std::ios::trunc);if(!out)return false;
        out.precision(10);
        out<<"DASHLOCAL2\n"<<best.percent<<' '<<best.tick<<' '<<best.seconds<<' '<<attempts<<' '<<deaths<<' '<<wins<<' '<<furthestX<<' '<<knownFrontier<<' '<<lastDeathX<<' '<<repeated<<' '<<states.size()<<'\n';
        for(auto const& [k,s]:states){out<<k;for(unsigned i=0;i<actionCount;++i)out<<' '<<s.value[i]<<' '<<s.visits[i];out<<'\n';}
        out.close();if(!out)return false;
        std::filesystem::remove(bak,ec);ec.clear();bool exists=std::filesystem::exists(path,ec);if(ec)return false;
        if(exists){std::filesystem::rename(path,bak,ec);if(ec)return false;}
        std::filesystem::rename(tmp,path,ec);if(ec){if(exists){std::error_code restore;std::filesystem::rename(bak,path,restore);}return false;}
        std::filesystem::remove(bak,ec);return saveGeneral(path);
    }
    bool load(std::filesystem::path const& path){
        std::ifstream in(path);std::string magic;Score s;std::uint64_t a,d,w;float fx,lx;bool known;unsigned rep;std::size_t count;
        if(!(in>>magic>>s.percent>>s.tick>>s.seconds>>a>>d>>w>>fx>>known>>lx>>rep>>count)||magic!="DASHLOCAL2"||count>stateLimit||
            !std::isfinite(s.percent)||s.percent< -1.f||s.percent>100.f||s.tick<0||!std::isfinite(s.seconds)||s.seconds<0||
            !std::isfinite(fx)||!std::isfinite(lx))return false;
        std::unordered_map<std::uint64_t,LocalState> loaded;
        for(std::size_t j=0;j<count;++j){
            std::uint64_t k;LocalState st;if(!(in>>k))return false;
            for(unsigned i=0;i<actionCount;++i)if(!(in>>st.value[i]>>st.visits[i])||!std::isfinite(st.value[i])||st.value[i]<-30||st.value[i]>15||st.visits[i]>1000000)return false;
            if(!loaded.emplace(k,st).second)return false;
        }
        auto gp=path;gp+=".general";if(std::filesystem::exists(gp)&&!readGeneral(gp,general))return false;
        states=std::move(loaded);best=s;attempts=a;deaths=d;wins=w;furthestX=fx;knownFrontier=known;lastDeathX=lx;repeated=rep;return true;
    }
};
}
