#pragma once
#include <algorithm>
#include <cmath>
#include <cstdint>
#include <filesystem>
#include <fstream>
#include <random>
#include <string>
#include <vector>

namespace dash {
using Tick = std::int64_t;
struct Jump { Tick at; Tick duration; };
struct Score { float percent = -1.f; Tick tick = 0; double seconds = 0.; };
class Learner {
    std::mt19937 rng;
    static constexpr Tick limits = 24*60*60*240;
    Tick rand(Tick lo, Tick hi) { return std::uniform_int_distribution<Tick>(lo,hi)(rng); }
    static bool better(Score a,Score b) {
        return a.percent>b.percent+.0001f ||
            (std::abs(a.percent-b.percent)<=.0001f && a.tick>b.tick);
    }
    void normalize(std::vector<Jump>& plan) {
        for(auto& j:plan){j.at=std::clamp<Tick>(j.at,0,limits);j.duration=std::clamp<Tick>(j.duration,6,18);}
        std::sort(plan.begin(),plan.end(),[](auto a,auto b){return a.at<b.at;});
        std::vector<Jump> result;
        for(auto j:plan)
            if(result.empty() || j.at>=result.back().at+result.back().duration+8)result.push_back(j);
        plan=std::move(result);
    }
public:
    std::vector<Jump> bestPlan, candidate;
    Score best, last;
    std::uint64_t attempts=0, deaths=0, wins=0, improvements=0;
    bool running=false;
    explicit Learner(std::uint32_t seed=std::random_device{}()):rng(seed){}
    void begin() {
        running=true;++attempts;candidate=bestPlan;
        if(best.percent<0 && attempts==1){candidate={{2,12}};return;}
        Tick center=std::max<Tick>(0,best.tick);
        // Every 12th attempt re-examines an earlier segment; most mutations stay near the frontier.
        Tick window=attempts%12==0?960:300;
        Tick low=std::max<Tick>(0,center-window);
        Tick high=std::min<Tick>(limits,center+160);
        if(best.percent<0){low=0;high=280;}
        std::vector<std::size_t> nearby;
        for(std::size_t i=0;i<candidate.size();++i)
            if(candidate[i].at>=low && candidate[i].at<=high)nearby.push_back(i);
        int operation=static_cast<int>(rand(0,99));
        if(!nearby.empty() && operation<60){
            auto i=nearby[static_cast<std::size_t>(rand(0,static_cast<Tick>(nearby.size())-1))];
            if(operation<15)candidate.erase(candidate.begin()+i);
            else candidate[i].at+=rand(-64,64);
        }else{
            candidate.push_back({rand(low,high),rand(8,16)});
            if(operation>=94)candidate.push_back({rand(low,high),rand(8,16)});
        }
        normalize(candidate);
    }
    bool buttonAt(Tick tick) const {
        auto it=std::upper_bound(candidate.begin(),candidate.end(),tick,[](Tick a,Jump b){return a<b.at;});
        if(it==candidate.begin())return false;
        --it;return tick<it->at+it->duration;
    }
    bool finish(Score s,bool won) {
        if(!running)return false;
        running=false;
        s.tick=std::clamp<Tick>(s.tick,0,limits);
        s.percent=std::isfinite(s.percent)?std::clamp(s.percent,0.f,100.f):0.f;
        s.seconds=std::isfinite(s.seconds)?std::max(0.,s.seconds):0.;
        if(won)s.percent=100;
        last=s;won?++wins:++deaths;
        if(better(s,best)||won){
            best=s;bestPlan=candidate;
            std::erase_if(bestPlan,[&](auto j){return j.at>s.tick;});
            ++improvements;return true;
        }
        return false;
    }
    void abort(){ running=false; }
    bool save(std::filesystem::path const& path) const {
        auto tmp=path;tmp+=".tmp";
        std::error_code ec;
        std::filesystem::create_directories(path.parent_path(),ec);
        std::ofstream out(tmp,std::ios::trunc);
        if(!out)return false;
        out.precision(12);
        out<<"DASHLEARNER2\n"<<best.percent<<' '<<best.tick<<' '<<best.seconds<<' '<<attempts<<' '<<deaths<<' '<<wins<<' '<<improvements<<'\n';
        out<<bestPlan.size()<<'\n';
        for(auto j:bestPlan)out<<j.at<<' '<<j.duration<<'\n';
        out.close();if(!out)return false;
        // Windows rename won't overwrite an existing file; use backup and restore on failure.
        auto backup=path;backup+=".bak";
        std::filesystem::remove(backup,ec);ec.clear();
        bool existed=std::filesystem::exists(path,ec);ec.clear();
        if(existed){std::filesystem::rename(path,backup,ec);if(ec)return false;}
        std::filesystem::rename(tmp,path,ec);
        if(ec){if(existed){std::error_code restore;std::filesystem::rename(backup,path,restore);}return false;}
        std::filesystem::remove(backup,ec);return true;
    }
    bool load(std::filesystem::path const& path){
        std::ifstream in(path);std::string magic;Score data;std::uint64_t a,d,w,i;std::size_t n;
        if(!(in>>magic>>data.percent>>data.tick>>data.seconds>>a>>d>>w>>i>>n)||magic!="DASHLEARNER2"||
           n>100000||!std::isfinite(data.percent)||data.percent < -1||data.percent>100||
           !std::isfinite(data.seconds)||data.seconds<0||data.tick<0||data.tick>limits)return false;
        std::vector<Jump> plan(n);
        for(auto& j:plan)if(!(in>>j.at>>j.duration)||j.at<0||j.at>limits||j.duration<6||j.duration>18)return false;
        normalize(plan);bestPlan=std::move(plan);best=data;attempts=a;deaths=d;wins=w;improvements=i;return true;
    }
};
inline std::uint64_t hashLevel(char const* text) {
    std::uint64_t h=14695981039346656037ull;
    for(auto p=reinterpret_cast<unsigned char const*>(text);*p;++p){h^=*p;h*=1099511628211ull;}
    return h;
}
}
