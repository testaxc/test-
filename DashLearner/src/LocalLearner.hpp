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
    struct Decision{std::uint64_t key;LocalAction action;float x;Tick tick;};
    std::mt19937 rng;
    std::unordered_map<std::uint64_t,LocalState> states;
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
    bool frontier(float x)const{return !knownFrontier||x>=furthestX-180.f||(repeated>=3&&std::abs(x-lastDeathX)<150.f);}
public:
    Score best,last;
    std::uint64_t attempts=0,deaths=0,wins=0;
    float furthestX=0,positive=0,negative=0;
    bool knownFrontier=false,running=false,held=false;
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
        return k;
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
        if(explore&&(d<130||flying)&&rng()%100<(repeated>=6?40:25))return static_cast<LocalAction>(rng()%actionCount);
        unsigned chosen=0;float score=-100.f;
        for(unsigned i=0;i<actionCount;++i){
            unsigned visits=it==states.end()?0:it->second.visits[i];
            float learned=it==states.end()?0.f:it->second.value[i];
            float v=p[i]+learned+(explore&&visits==0&&d<130?.12f:0.f);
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
    void begin(){
        ++attempts;running=true;held=false;nextDecision=0;current=Mode::Cube;pending=false;recent.clear();positive=negative=0;paidProgress=0;
    }
    bool sampleDue(Tick tick,Mode mode)const{return !pending||tick>=nextDecision||mode!=current;}
    bool decide(Sense const& s,float x,Tick tick,float percent){
        if(!running)return false;
        if(sampleDue(tick,s.mode)){
            if(pending){
                float gain=rewardProgress(percent);
                if(frontier(active.x)&&gain>0.f)learn(active,gain);
                recent.push_back(active);if(recent.size()>3)recent.pop_front();
            }else paidProgress=std::clamp(percent,0.f,100.f);
            if(current!=s.mode)held=false;
            current=s.mode;
            action=choose(s,x);active={key(s,x),action,x,tick};pending=true;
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
        if(won)score.percent=100.f;
        if(pending){float gain=rewardProgress(score.percent);if(gain>0.f&&frontier(active.x))learn(active,gain);}
        if(won){
            ++wins;positive+=15.f;if(pending)learn(active,15.f);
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
                for(std::size_t i=0;i<count;++i)learn(credit[i],-negative*weights[i]/total);
            }
            if(std::abs(x-lastDeathX)<40.f)++repeated;else repeated=1;
            lastDeathX=x;
        }
        pending=false;recent.clear();
        if(!knownFrontier||x>furthestX){furthestX=x;knownFrontier=true;}
        bool better=score.percent>best.percent+.0001f||(std::abs(score.percent-best.percent)<=.0001f&&score.tick>best.tick);
        if(better||won){best=score;return true;}return false;
    }
    void abort(){running=false;held=false;pending=false;recent.clear();}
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
        std::filesystem::remove(bak,ec);return true;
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
        states=std::move(loaded);best=s;attempts=a;deaths=d;wins=w;furthestX=fx;knownFrontier=known;lastDeathX=lx;repeated=rep;return true;
    }
};
}
