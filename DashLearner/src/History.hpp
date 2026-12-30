#pragma once
#include "Neuro.hpp"
#include <sstream>

namespace dash {
enum class Outcome:unsigned { Hazard, Solid, Other, Complete };
inline const char* outcomeName(Outcome t){
    switch(t){
        case Outcome::Hazard:return "Hazard";
        case Outcome::Solid:return "Solid / slope";
        case Outcome::Complete:return "Complete";
        default:return "Unknown / other";
    }
}
struct Trial {
    std::uint64_t attempt=0;
    float percent=0, x=0, y=0, velocity=0, hazard=300;
    double seconds=0;
    int objectId=-1;
    Mode mode=Mode::Cube;
    Outcome outcome=Outcome::Other;
    bool held=false, grounded=false, flipped=false;
    std::uint64_t inputs=0;
    float reward=0,penalty=0,startPercent=0;
    unsigned player=1;bool dual=false;
    unsigned runKind=0; // 0 full, 1 practice, 2 startpos, 3 noclip learning
    bool valid()const{
        return attempt>0 && std::isfinite(percent)&&percent>=0&&percent<=100
            &&std::isfinite(seconds)&&seconds>=0
            &&std::isfinite(x)&&std::isfinite(y)&&std::isfinite(velocity)&&std::isfinite(hazard)
            &&player>=1&&player<=2&&runKind<=3&&std::isfinite(startPercent)&&startPercent>=0&&startPercent<=100
            &&std::isfinite(reward)&&reward>=0&&std::isfinite(penalty)&&penalty>=0
            &&static_cast<unsigned>(mode)<modes&&static_cast<unsigned>(outcome)<4;
    }
};
class History {
    std::filesystem::path path;
public:
    std::vector<Trial> trials;
    bool load(std::filesystem::path p){
        path=std::move(p);trials.clear();
        std::ifstream in(path);
        if(!in)return !std::filesystem::exists(path);
        std::string line;
        while(std::getline(in,line)){
            Trial t;unsigned mode=0,cause=0;
            std::istringstream row(line);
            if(!(row>>t.attempt>>t.percent>>t.seconds>>t.x>>t.y>>t.velocity>>t.hazard
                 >>t.objectId>>mode>>cause>>t.held>>t.grounded>>t.flipped>>t.inputs))continue;
            // Older history rows do not contain reward totals.
            if(!(row>>t.reward>>t.penalty)){t.reward=0;t.penalty=0;}
            if(!(row>>t.runKind>>t.startPercent)){t.runKind=0;t.startPercent=0;}
            if(!(row>>t.player>>t.dual)){t.player=1;t.dual=false;}
            t.mode=static_cast<Mode>(mode);t.outcome=static_cast<Outcome>(cause);
            if(t.valid()&&(trials.empty()||t.attempt>trials.back().attempt))trials.push_back(t);
        }
        return !in.bad();
    }
    bool append(Trial t){
        if(!t.valid()||(!trials.empty()&&t.attempt<=trials.back().attempt))return false;
        trials.push_back(t);
        std::error_code ec;std::filesystem::create_directories(path.parent_path(),ec);
        std::ofstream out(path,std::ios::app);
        if(!out)return false;
        out.precision(10);
        out<<t.attempt<<' '<<t.percent<<' '<<t.seconds<<' '<<t.x<<' '<<t.y<<' '<<t.velocity<<' '<<t.hazard
           <<' '<<t.objectId<<' '<<static_cast<unsigned>(t.mode)<<' '<<static_cast<unsigned>(t.outcome)
           <<' '<<t.held<<' '<<t.grounded<<' '<<t.flipped<<' '<<t.inputs<<' '<<t.reward<<' '<<t.penalty<<' '<<t.runKind<<' '<<t.startPercent<<' '<<t.player<<' '<<t.dual<<'\n';
        out.flush();return static_cast<bool>(out);
    }
};
}
