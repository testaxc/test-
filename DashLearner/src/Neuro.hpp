#pragma once
#include "Learner.hpp"
#include <array>
#include <limits>
#include <optional>
#include <unordered_map>

namespace dash {
constexpr std::size_t channels=18, hidden=10, modes=8;
enum class Mode:std::size_t {Cube,Ship,Ball,Ufo,Wave,Robot,Spider,Swing};
inline char const* modeName(Mode m){
    constexpr char const* names[]={"Cube","Ship","Ball","UFO","Wave","Robot","Spider","Swing"};
    return names[static_cast<std::size_t>(m)];
}
// Gameplay interactions are neither collisions nor landing surfaces.
enum class Interactive:unsigned {None,YellowOrb,PinkOrb,RedOrb,BlackOrb,BlueOrb,GreenOrb,DashOrb,ReverseDashOrb,TriggerOrb,SpiderOrb,TeleportOrb,YellowPad,PinkPad,RedPad,BluePad,SpiderPad,Portal};
inline Interactive interactionFor(int id){
    using I=Interactive;
    switch(id){
    case 36:return I::YellowOrb;case 141:return I::PinkOrb;case 1333:return I::RedOrb;
    case 1330:return I::BlackOrb;case 84:return I::BlueOrb;case 1022:return I::GreenOrb;
    case 1704:return I::DashOrb;case 1751:return I::ReverseDashOrb;case 1594:return I::TriggerOrb;
    case 3004:return I::SpiderOrb;case 3027:return I::TeleportOrb;
    case 35:return I::YellowPad;case 140:return I::PinkPad;case 1332:return I::RedPad;
    case 67:return I::BluePad;case 3005:return I::SpiderPad;
    case 10:case 11:case 12:case 13:case 45:case 46:case 47:case 99:case 101:case 111:
    case 200:case 201:case 202:case 203:case 286:case 287:case 660:case 745:case 747:case 749:
    case 1331:case 1334:case 1933:return I::Portal;
    default:return I::None;
    }
}
inline char const* interactionName(Interactive a,int id=0){
    using I=Interactive;
    switch(a){
    case I::YellowOrb:return "Yellow orb";case I::PinkOrb:return "Pink orb";
    case I::RedOrb:return "Red orb";case I::BlackOrb:return "Black orb";
    case I::BlueOrb:return "Gravity orb";case I::GreenOrb:return "Green orb";
    case I::DashOrb:return "Dash orb";case I::ReverseDashOrb:return "Reverse dash orb";
    case I::TriggerOrb:return "Trigger orb";case I::SpiderOrb:return "Spider orb";
    case I::TeleportOrb:return "Teleport orb";case I::YellowPad:return "Yellow pad";
    case I::PinkPad:return "Pink pad";case I::RedPad:return "Red pad";
    case I::BluePad:return "Gravity pad";case I::SpiderPad:return "Spider pad";
    case I::Portal:
        switch(id){
        case 12:return "Cube portal";case 13:return "Ship portal";case 47:return "Ball portal";
        case 111:return "UFO portal";case 660:return "Wave portal";case 745:return "Robot portal";
        case 1331:return "Spider portal";case 1933:return "Swing portal";
        case 10:case 11:return "Gravity portal";case 99:case 101:return "Size portal";
        case 200:case 201:case 202:case 203:case 1334:return "Speed portal";
        case 45:case 46:return "Mirror portal";case 286:case 287:return "Dual portal";
        case 747:case 749:return "Teleport portal";default:return "Portal";
        }
    default:return "";
    }
}
inline bool isPad(Interactive a){return a>=Interactive::YellowPad&&a<=Interactive::SpiderPad;}
inline bool isOrb(Interactive a){return a>=Interactive::YellowOrb&&a<=Interactive::TeleportOrb;}
inline float cubeImpulse(Interactive a,float jump){
    // Initial estimates in world units / 240 Hz, not native constants.
    using I=Interactive;
    switch(a){
    case I::YellowOrb:return jump;case I::PinkOrb:return jump*.72f;
    case I::RedOrb:return jump*1.32f;case I::BlackOrb:return -jump*1.7f;
    case I::YellowPad:return jump*1.44f;case I::PinkPad:return jump*.82f;
    case I::RedPad:return jump*1.75f;default:return 0.f;
    }
}
// Gravity interactions change the direction of subsequent acceleration, not just velocity.
inline bool gravityInteraction(Interactive a){return a==Interactive::BlueOrb||a==Interactive::GreenOrb||a==Interactive::BluePad;}
inline bool modeledCubeInteraction(Interactive a){return gravityInteraction(a)||cubeImpulse(a,2.8f)!=0;}
inline float interactionVelocity(Interactive a,float jump,float gravitySign){
    if(a==Interactive::GreenOrb)return -gravitySign*jump;
    if(gravityInteraction(a))return -.8f*gravitySign;
    return cubeImpulse(a,jump)*gravitySign;
}
struct ShapePoint {float x=0,y=0;};
struct Rect {
    float left,right,bottom,top;
    bool hazard;
    bool slope=false, floorSlope=true;
    float leftY=0,rightY=0;
    float radius=0,cx=0,cy=0;
    std::array<ShapePoint,4> points{};
    unsigned corners=0;
    Interactive interactive=Interactive::None;
    int objectId=0;
    unsigned identity=0; // unique within one geometry index
    bool nativeInactive=false;
    bool inactive=false; // native No Touch, or this instance repeatedly failed to respond
    bool isInteractive()const{return interactive!=Interactive::None;}
    bool solid()const{return !hazard&&!isInteractive();}
    bool activation(float x,float y,float half=11.f)const{return isInteractive()&&!inactive&&overlaps(x,y,half,half);}
    bool shaped()const{return radius>0||corners>=3;}
    void circle(float x,float y,float r){
        cx=x;cy=y;radius=r;corners=0;slope=false;
        left=x-r;right=x+r;bottom=y-r;top=y+r;
    }
    void polygon(std::array<ShapePoint,4> p,unsigned count=4){
        if(count<3||count>4)return;
        cx=cy=0;for(unsigned i=0;i<count;++i){cx+=p[i].x;cy+=p[i].y;}cx/=count;cy/=count;
        std::sort(p.begin(),p.begin()+count,[&](auto a,auto b){return std::atan2(a.y-cy,a.x-cx)<std::atan2(b.y-cy,b.x-cx);});
        points=p;corners=count;radius=0;slope=false;
        left=right=p[0].x;bottom=top=p[0].y;
        for(unsigned i=1;i<count;++i){left=std::min(left,p[i].x);right=std::max(right,p[i].x);bottom=std::min(bottom,p[i].y);top=std::max(top,p[i].y);}
    }
    float surface(float x)const{
        return leftY+(rightY-leftY)*std::clamp((x-left)/std::max(.001f,right-left),0.f,1.f);
    }
    std::pair<float,float> verticalBounds(float a,float b)const{
        a=std::clamp(a,left,right);b=std::clamp(b,left,right);
        if(a>b)std::swap(a,b);
        if(radius>0){
            float dx=std::clamp(cx,a,b)-cx,dy=std::sqrt(std::max(0.f,radius*radius-dx*dx));
            return {cy-dy,cy+dy};
        }
        if(corners>=3){
            float lo=top,hi=bottom;
            auto add=[&](float y){lo=std::min(lo,y);hi=std::max(hi,y);};
            for(unsigned i=0;i<corners;++i){
                auto p=points[i],q=points[(i+1)%corners];
                if(p.x>=a&&p.x<=b)add(p.y);
                if(std::abs(q.x-p.x)>.00001f)for(float x:{a,b}){
                    float t=(x-p.x)/(q.x-p.x);
                    if(t>=0&&t<=1)add(p.y+t*(q.y-p.y));
                }
            }
            return lo<=hi?std::pair{lo,hi}:std::pair{bottom,top};
        }
        return {slope&&!floorSlope?std::min(surface(a),surface(b)):bottom,
                slope&&floorSlope?std::max(surface(a),surface(b)):top};
    }
    float low(float a,float b)const{return verticalBounds(a,b).first;}
    float high(float a,float b)const{return verticalBounds(a,b).second;}
    bool overlaps(float x,float y,float hx,float hy)const{
        float a=std::max(left,x-hx),b=std::min(right,x+hx);
        if(a>=b||y+hy<=bottom||y-hy>=top)return false;
        if(radius>0){
            float dx=std::max(0.f,std::abs(x-cx)-hx),dy=std::max(0.f,std::abs(y-cy)-hy);
            return dx*dx+dy*dy<radius*radius;
        }
        if(corners>=3){
            // AABB axes are covered by the broad phase; test every polygon edge normal.
            for(unsigned i=0;i<corners;++i){
                auto p=points[i],q=points[(i+1)%corners];
                float nx=q.y-p.y,ny=p.x-q.x;
                float lo=nx*p.x+ny*p.y,hi=lo;
                for(unsigned j=0;j<corners;++j){float d=nx*points[j].x+ny*points[j].y;lo=std::min(lo,d);hi=std::max(hi,d);}
                float c=nx*x+ny*y,r=std::abs(nx)*hx+std::abs(ny)*hy;
                if(c+r<=lo||c-r>=hi)return false;
            }
            return true;
        }
        auto [lo,hi]=verticalBounds(a,b);
        return y+hy>lo&&y-hy<hi;
    }
};
// Resolve only a gravity-facing support crossing. A newly entered solid
// cannot lift the player up its side; an already supported incline may rise.
inline std::optional<float> supportContact(Rect const& r,float ox,float oy,float x,float y,float gravity,float foot,float bodyHalf,bool wasGround){
    if(!r.solid()||(r.slope&&r.floorSlope!=(gravity>0))||x+foot<=r.left||x-foot>=r.right)return std::nullopt;
    bool oldOverlap=ox+foot>r.left&&ox-foot<r.right;
    auto height=[&](float cx){
        if(r.slope)return r.surface(cx);
        return gravity>0?r.high(cx-foot,cx+foot):r.low(cx-foot,cx+foot);
    };
    float target=height(x)*gravity+bodyHalf,previous=oldOverlap?height(ox)*gravity+bodyHalf:target;
    float oldFoot=oy*gravity,newFoot=y*gravity;
    bool follows=oldOverlap&&wasGround&&(r.slope||r.corners>=3)&&std::abs(oldFoot-previous)<=1.5f&&std::abs(target-previous)<=3.f*std::abs(x-ox)+1.5f;
    if(oldFoot<previous-1.5f||(!follows&&newFoot>target+.35f))return std::nullopt;
    if(oldFoot<target-1.5f&&!follows)return std::nullopt;
    return target;
}
struct Sense {
    std::array<float,channels> input{};
    Mode mode=Mode::Cube;
    float hazardDistance=300.f,solidDistance=300.f;
    float interactiveDistance=300.f;
    Interactive interactive=Interactive::None;
    bool canActivate=false;
};
// Static level geometry index. Query cost depends on nearby objects, not total level size.
class SensorMap {
    std::vector<Rect> objects;
    float maxWidth=0;
    std::unordered_map<unsigned,std::size_t> identities;
public:
    void set(std::vector<Rect> data) {
        objects=std::move(data);maxWidth=0;
        std::erase_if(objects,[](auto r){return !std::isfinite(r.left)||!std::isfinite(r.right)||
            !std::isfinite(r.top)||!std::isfinite(r.bottom)||r.right<r.left||r.top<r.bottom;});
        for(auto const& r:objects)maxWidth=std::max(maxWidth,r.right-r.left);
        std::sort(objects.begin(),objects.end(),[](auto a,auto b){return a.left<b.left;});
        identities.clear();for(std::size_t i=0;i<objects.size();++i)if(objects[i].identity)identities[objects[i].identity]=i;
    }
    void setInactive(unsigned id,bool inactive=true){if(auto it=identities.find(id);it!=identities.end())objects[it->second].inactive=objects[it->second].nativeInactive||inactive;}
    std::size_t size()const{return objects.size();}
    std::vector<Rect> nearby(float x,float behind,float ahead)const{
        std::vector<Rect> result;
        auto it=std::lower_bound(objects.begin(),objects.end(),x-behind-maxWidth,[](auto r,float a){return r.left<a;});
        for(;it!=objects.end()&&it->left<=x+ahead;++it)if(it->right>=x-behind)result.push_back(*it);
        return result;
    }
    Sense sample(float x,float y,float vertical,float speed,bool grounded,bool flipped,bool held,Mode mode) const {
        Sense s;s.mode=mode;
        // Distances in world units, with gravity-oriented three-lane obstacle proximity.
        // Input order: hazard near/mid/high, solid near/mid/high, floor, ceiling,
        // vertical velocity, speed, ground, gravity, held, hazard width, hazard height,
        // nearest obstacle delta-Y, player height, signed direction.
        std::array<float,3> h{240,240,240},b{240,240,240};
        float floor=180,ceiling=180,closest=300,width=0,height=0,dy=0;
        auto lo=std::lower_bound(objects.begin(),objects.end(),x-maxWidth-15.f,[](auto r,float a){return r.left<a;});
        for(auto it=lo;it!=objects.end()&&it->left<=x+260.f;++it){
            auto r=*it;if(r.right<x-12)continue;
            if(r.isInteractive()){
                if(r.inactive)continue;
                float dx=std::max(0.f,r.left-x),dy=std::max({0.f,r.bottom-y,y-r.top});
                float d=std::hypot(dx,dy);
                bool active=r.activation(x,y);
                bool orbNow=isOrb(r.interactive)&&active;
                bool existingOrb=isOrb(s.interactive)&&s.canActivate;
                if((orbNow&&!existingOrb)||(orbNow==existingOrb&&d<s.interactiveDistance)){
                    s.interactiveDistance=d;s.interactive=r.interactive;s.canActivate=active;
                }
                continue;
            }
            float dist=std::max(0.f,r.left-x-10.f);
            float probe=std::clamp(x+10.f,r.left,r.right);
            float edge=std::clamp(probe+14.f,r.left,r.right);
            float low=r.low(probe,edge),high=r.high(probe,edge);
            float bottom=flipped?y-high:low-y, top=flipped?y-low:high-y;
            if(r.left<x+75 && r.right>x-10){
                if(top<=-9)floor=std::min(floor,std::max(0.f,-top-10.f));
                if(bottom>=9)ceiling=std::min(ceiling,std::max(0.f,bottom-10.f));
            }
            // Low floor surfaces are boundaries, not hazards in the player's lane.
            if(!r.hazard && top<=-10.f)continue;
            // The slope currently supporting a walking avatar isn't a wall
            // simply because its forward edge rises into the sensor lanes.
            if(grounded&&r.slope&&(mode==Mode::Cube||mode==Mode::Ball||mode==Mode::Robot||mode==Mode::Spider)){
                float sign=flipped?-1.f:1.f;
                if(auto h=supportContact(r,x,y,x,y,sign,12.f,15.f,true);h&&std::abs(*h-y*sign)<=1.5f)continue;
            }
            for(int lane=0;lane<3;++lane){
                constexpr float lower[]={-16.f,17.f,48.f};
                constexpr float upper[]={17.f,48.f,100.f};
                if(bottom<upper[lane]&&top>lower[lane]){
                    auto& v=r.hazard?h[lane]:b[lane];v=std::min(v,dist);
                }
            }
            if(bottom<18.f&&top>-16.f){
                if(r.hazard)s.hazardDistance=std::min(s.hazardDistance,dist);
                else s.solidDistance=std::min(s.solidDistance,dist);
                if(dist<closest){closest=dist;width=r.right-r.left;height=r.top-r.bottom;dy=(bottom+top)*.5f;}
            }
        }
        auto proximity=[](float d,float max){return 1.f-std::clamp(d/max,0.f,1.f);};
        for(int i=0;i<3;++i){s.input[i]=proximity(h[i],240);s.input[i+3]=proximity(b[i],240);}
        s.input[6]=proximity(floor,180);s.input[7]=proximity(ceiling,180);
        s.input[8]=std::clamp((flipped?-vertical:vertical)/20.f,-1.f,1.f);
        s.input[9]=std::clamp(speed/3.f,-1.f,1.f);
        s.input[10]=grounded?1.f:0.f;s.input[11]=flipped?1.f:0.f;
        s.input[12]=held?1.f:0.f;s.input[13]=std::clamp(width/120.f,0.f,1.f);
        s.input[14]=std::clamp(height/120.f,0.f,1.f);s.input[15]=std::clamp(dy/100.f,-1.f,1.f);
        s.input[16]=std::clamp(y/600.f,-1.f,1.f);s.input[17]=speed>=0?1.f:-1.f;
        return s;
    }
};

struct Network {
    std::array<float,hidden*(channels+1)+hidden+1> weights{};
    // Learn nonlinear residual over a transparent sensor-based starting policy.
    float output(Sense const& s)const{
        float v=weights.back(); constexpr std::size_t offset=hidden*(channels+1);
        for(std::size_t j=0;j<hidden;++j){
            float h=weights[j*(channels+1)+channels];
            for(std::size_t i=0;i<channels;++i)h+=weights[j*(channels+1)+i]*s.input[i];
            v+=std::tanh(h)*weights[offset+j];
        }
        return v;
    }
};
struct Genome {
    std::array<Network,modes> brain{};
    std::array<float,modes> bias{};
    std::array<float,modes> releaseBias{};
    float decision(Sense const& s)const{
        auto k=static_cast<std::size_t>(s.mode);
        auto& a=s.input;
        float obstacleProximity=std::max(a[0],a[3]);
        float prior=0;
        switch(s.mode){
            case Mode::Cube:case Mode::Robot:
                // Grounded jump when a close collision enters the forward lane.
                prior=6.f*(obstacleProximity-.70f)+(a[10]>.5f?0.f:-2.f);
                break;
            case Mode::Ball:case Mode::Spider:
                prior=5.f*(obstacleProximity-.79f)+(a[10]>.5f?0.f:-2.f);
                break;
            case Mode::Ufo:
                prior=4.f*(obstacleProximity-.68f)+1.4f*(a[6]-a[7])-.7f*a[8];
                break;
            case Mode::Ship:case Mode::Wave:case Mode::Swing:
                // Relative vertical clearance and motion; never replay click times.
                prior=2.7f*(a[6]-a[7])-.9f*a[8]+1.2f*(a[0]-a[1])-.15f;
                break;
        }
        if(isOrb(s.interactive)&&s.canActivate&&a[12]<.5f)
            prior+=s.interactive==Interactive::YellowOrb||s.interactive==Interactive::PinkOrb||s.interactive==Interactive::RedOrb?1.25f:.35f;
        return prior+bias[k]+brain[k].output(s)+(a[12]>.5f?releaseBias[k]:0.f);
    }
};
class NeuroLearner {
    std::mt19937 rng;
    std::normal_distribution<float> gaussian{0.f,1.f};
    float noise(float s){return gaussian(rng)*s;}
public:
    Genome bestGenome,candidate;
    Score best,last;
    std::uint64_t attempts=0,deaths=0,wins=0,improvements=0,stale=0;
    Mode frontier=Mode::Cube, current=Mode::Cube;
    bool running=false, held=false;
    float lastOutput=0.f;
    Tick nextDecision=0;
    std::uint64_t decisions=0;
    explicit NeuroLearner(std::uint32_t seed=std::random_device{}()):rng(seed){
        for(auto& net:bestGenome.brain)for(auto& w:net.weights)w=noise(.08f);
    }
    void begin(){
        ++attempts;running=true;held=false;nextDecision=0;decisions=0;candidate=bestGenome;current=Mode::Cube;
        if(attempts==1||(stale>=6&&attempts%8==0))return; // Periodic unchanged elite retest distinguishes luck from mutation.
        std::size_t mode=static_cast<std::size_t>(frontier);
        float strength=stale>60?.75f:stale>18?.30f:.12f;
        if(attempts%11==0)strength*=2.2f;
        // Mutate actual policy weights and thresholds, mostly the mode at the last failure.
        for(auto& w:candidate.brain[mode].weights)
            if((rng()%4)==0)w=std::clamp(w+noise(strength),-5.f,5.f);
        candidate.bias[mode]=std::clamp(candidate.bias[mode]+noise(strength*.7f),-3.f,3.f);
        candidate.releaseBias[mode]=std::clamp(candidate.releaseBias[mode]+noise(strength*.7f),-3.f,3.f);
        if(stale>60&&attempts%9==0){
            // Plateau escape: re-seed a subset rather than slightly perturb everything forever.
            for(auto& w:candidate.brain[mode].weights)if(rng()%3==0)w=noise(.5f);
            candidate.bias[mode]=noise(.6f);
        }
    }
    bool decide(Sense const& s,Tick tick){
        current=s.mode;
        if(tick<nextDecision)return held;
        ++decisions;lastOutput=candidate.decision(s);
        nextDecision=tick+4; // Up to ~60 decisions per second at 240 game ticks.
        // Interactive inputs are edges, not just proximity to solids. Brake
        // incidental rapid reversals with a small mode-independent deadband.
        bool next=lastOutput>(held?-.20f:.20f);
        // For tap-based modes allow a press to be delivered before re-evaluation.
        bool tap=s.mode==Mode::Cube||s.mode==Mode::Ball||s.mode==Mode::Spider||s.mode==Mode::Ufo;
        if(next&&!held&&tap)nextDecision=tick+6;
        if(!next&&held&&tap)nextDecision=tick+4;
        held=next;return held;
    }
    bool finish(Score s,bool won){
        if(!running)return false;
        running=false;held=false;last=s;frontier=current;
        if(won){++wins;s.percent=100.f;}else ++deaths;
        // Do not reward merely surviving longer at an unchanged position.
        bool better=s.percent>best.percent+.0001f;
        if(better||won){best=s;bestGenome=candidate;++improvements;stale=0;return true;}
        ++stale;return false;
    }
    void abort(){running=false;held=false;}
    bool save(std::filesystem::path const& path)const{
        auto tmp=path;tmp+=".tmp";
        std::error_code ec;std::filesystem::create_directories(path.parent_path(),ec);
        std::ofstream out(tmp,std::ios::trunc);if(!out)return false;
        out.precision(10);out<<"DASHNEURO1\n"<<best.percent<<' '<<best.tick<<' '<<best.seconds<<' '<<attempts<<' '<<deaths<<' '<<wins<<' '<<improvements<<' '<<stale<<' '<<static_cast<std::size_t>(frontier)<<'\n';
        for(std::size_t m=0;m<modes;++m){
            out<<bestGenome.bias[m]<<' '<<bestGenome.releaseBias[m]<<' ';
            for(float v:bestGenome.brain[m].weights)out<<v<<' ';
            out<<'\n';
        }
        out.close();if(!out)return false;
        auto backup=path;backup+=".bak";std::filesystem::remove(backup,ec);ec.clear();
        bool exists=std::filesystem::exists(path,ec);ec.clear();
        if(exists){std::filesystem::rename(path,backup,ec);if(ec)return false;}
        std::filesystem::rename(tmp,path,ec);
        if(ec){if(exists){std::error_code restore;std::filesystem::rename(backup,path,restore);}return false;}
        std::filesystem::remove(backup,ec);return true;
    }
    bool load(std::filesystem::path const& path){
        std::ifstream in(path);std::string magic;Score s;Genome g;std::uint64_t a,d,w,i,t;std::size_t m;
        if(!(in>>magic>>s.percent>>s.tick>>s.seconds>>a>>d>>w>>i>>t>>m)||magic!="DASHNEURO1"||m>=modes||!std::isfinite(s.percent)||s.percent < -1||s.percent>100||s.tick<0||!std::isfinite(s.seconds)||s.seconds<0)return false;
        for(std::size_t k=0;k<modes;++k){
            if(!(in>>g.bias[k]>>g.releaseBias[k])||!std::isfinite(g.bias[k])||!std::isfinite(g.releaseBias[k]))return false;
            for(auto& v:g.brain[k].weights)if(!(in>>v)||!std::isfinite(v)||std::abs(v)>6.f)return false;
        }
        best=s;bestGenome=g;attempts=a;deaths=d;wins=w;improvements=i;stale=t;frontier=static_cast<Mode>(m);return true;
    }
};
}
