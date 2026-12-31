#pragma once
#include "Neuro.hpp"
#include <unordered_set>
namespace dash {
// Physics is learned in 240 Hz units from actual consecutive native states.
// File contains only local observations. Imported observations are transient.
struct LearnedMean {
    float value=0;unsigned n=0;
    void add(float x){if(!std::isfinite(x)||std::abs(x)>1000)return;unsigned weight=std::min(n,255u);value=(value*weight+x)/(weight+1);n=std::min(n+1,1000000u);}
    void merge(LearnedMean const& other){if(!other.n)return;unsigned a=std::min(n,1000u),b=std::min(other.n,1000u);value=(value*a+other.value*b)/(a+b);n=std::min(1000000u,n+other.n);}
    float estimate(float prior,unsigned confidence=12)const{float w=static_cast<float>(n)/(n+confidence);return prior*(1-w)+value*w;}
};
struct WorldMotion {
    std::array<LearnedMean,5> speed;
    std::array<LearnedMean,2> acceleration,ratio;
    LearnedMean impulse,landing,flipImpulse;
    unsigned observations=0,flips=0,presses=0,landings=0;
    void merge(WorldMotion const& r){
        for(unsigned i=0;i<5;++i)speed[i].merge(r.speed[i]);
        for(unsigned i=0;i<2;++i){acceleration[i].merge(r.acceleration[i]);ratio[i].merge(r.ratio[i]);}
        impulse.merge(r.impulse);landing.merge(r.landing);flipImpulse.merge(r.flipImpulse);
        observations=std::min(1000000u,observations+r.observations);flips=std::min(1000000u,flips+r.flips);presses=std::min(1000000u,presses+r.presses);landings=std::min(1000000u,landings+r.landings);
    }
};
struct WorldEffect {
    unsigned events=0,flip=0,moved=0,speedChanged=0,sizeChanged=0;
    std::array<unsigned,modes> destination{};
    LearnedMean impulse,speed,size;
    void merge(WorldEffect const& r){events=std::min(1000000u,events+r.events);flip=std::min(1000000u,flip+r.flip);moved=std::min(1000000u,moved+r.moved);speedChanged=std::min(1000000u,speedChanged+r.speedChanged);sizeChanged=std::min(1000000u,sizeChanged+r.sizeChanged);
        for(unsigned i=0;i<modes;++i)destination[i]=std::min(1000000u,destination[i]+r.destination[i]);impulse.merge(r.impulse);speed.merge(r.speed);size.merge(r.size);}
    bool confirmed()const{return events>=2;}
    Mode target(Mode fallback)const{auto at=std::max_element(destination.begin(),destination.end());return confirmed()&&*at*4>=events*3?static_cast<Mode>(at-destination.begin()):fallback;}
    bool flips()const{return confirmed()&&flip*4>=events*3;}
};
struct WorldContact {unsigned supports=0,deaths=0;};
struct WorldSample {float x=0,y=0,v=0,setting=1,size=1;Mode mode=Mode::Cube;bool ground=false,flipped=false,held=false;Tick tick=0;};
class WorldKnowledge {
    static constexpr unsigned maxEntries=16000;
    using Motion=std::array<WorldMotion,modes*2>;
    struct Data {Motion motion{};std::unordered_map<std::uint64_t,WorldEffect> effects;std::unordered_map<std::uint64_t,WorldContact> contacts;};
    Data local,imported;
    struct Instance {unsigned hits=0,misses=0;};
    std::unordered_map<std::uint64_t,Instance> instances;
    struct Track {bool valid=false;WorldSample last;std::optional<Rect> pending;Tick pendingTick=0;WorldSample before;std::unordered_set<std::uint64_t> seen,supports;};
    std::array<Track,2> tracks{};
    static unsigned bucket(Mode m,float size){return static_cast<unsigned>(m)*2+(size<.8f);}
    static unsigned band(float setting){return setting<.8f?0:setting<1?1:setting<1.2f?2:setting<1.45f?3:4;}
    static std::uint64_t typeKey(int id,Mode m,float size){return static_cast<std::uint64_t>(std::max(0,id))*16+bucket(m,size);}
    static std::uint64_t instanceKey(Rect const& r){
        // Native ID + quantized world location: never imported across levels.
        auto q=[](float a){return static_cast<std::uint64_t>(static_cast<std::int64_t>(std::llround(std::clamp(a,-1e8f,1e8f)*4)));};
        auto h=q((r.left+r.right)*.5f)*0x9e3779b97f4a7c15ull;
        h^=q((r.bottom+r.top)*.5f)+0x517cc1b727220a95ull+(h<<6)+(h>>2);
        h^=static_cast<unsigned>(r.objectId)+0x9e3779b9u+(h<<6)+(h>>2);return h;
    }
    static void bump(unsigned& n){n=std::min(1000000u,n+1);}
    static float sign(bool flip){return flip?-1.f:1.f;}
    static bool walks(Mode m){return m==Mode::Cube||m==Mode::Ball||m==Mode::Robot||m==Mode::Spider;}
    static void measure(Data& data,Rect const& r,WorldSample const& a,WorldSample const& b,bool jump){
        auto key=typeKey(r.objectId,a.mode,a.size);if(data.effects.size()>=maxEntries&&!data.effects.contains(key))return;
        auto& e=data.effects[key];bump(e.events);bump(e.destination[static_cast<unsigned>(b.mode)]);
        if(a.flipped!=b.flipped)bump(e.flip);
        if(std::abs(b.x-a.x)>30||std::abs(b.y-a.y)>30)bump(e.moved);
        if(std::abs(b.setting-a.setting)>.04f){bump(e.speedChanged);e.speed.add(b.setting);}
        if(std::abs(b.size-a.size)>.08f){bump(e.sizeChanged);e.size.add(b.size);}
        if(jump&&std::abs(b.v)<12)e.impulse.add(b.v*sign(b.flipped));
    }
    static bool readMean(std::istream& in,LearnedMean& m){return bool(in>>m.value>>m.n)&&std::isfinite(m.value)&&std::abs(m.value)<=1000&&m.n<=1000000;}
    static void writeMean(std::ostream& out,LearnedMean const& m){out<<m.value<<' '<<m.n<<' ';}
    static bool readCount(std::istream& in,unsigned& n){return bool(in>>n)&&n<=1000000;}
    static bool read(std::filesystem::path const& path,Data& data,std::unordered_map<std::uint64_t,Instance>& inst){
        std::ifstream in(path);if(!in)return !std::filesystem::exists(path);
        std::string magic;if(!(in>>magic)||magic!="DASHWORLD1")return false;
        for(auto& m:data.motion){
            for(auto& v:m.speed)if(!readMean(in,v))return false;
            for(auto& v:m.acceleration)if(!readMean(in,v))return false;
            for(auto& v:m.ratio)if(!readMean(in,v))return false;
            if(!readMean(in,m.impulse)||!readMean(in,m.landing)||!readMean(in,m.flipImpulse)||!readCount(in,m.observations)||!readCount(in,m.flips)||!readCount(in,m.presses)||!readCount(in,m.landings))return false;
        }
        std::size_t n=0;if(!(in>>n)||n>maxEntries)return false;
        for(std::size_t i=0;i<n;++i){std::uint64_t k;WorldEffect e;if(!(in>>k)||!readCount(in,e.events)||!readCount(in,e.flip)||!readCount(in,e.moved)||!readCount(in,e.speedChanged)||!readCount(in,e.sizeChanged))return false;
            for(auto& v:e.destination)if(!readCount(in,v))return false;
            if(!readMean(in,e.impulse)||!readMean(in,e.speed)||!readMean(in,e.size)||!data.effects.emplace(k,e).second)return false;}
        if(!(in>>n)||n>maxEntries)return false;
        for(std::size_t i=0;i<n;++i){std::uint64_t k;WorldContact c;if(!(in>>k)||!readCount(in,c.supports)||!readCount(in,c.deaths)||!data.contacts.emplace(k,c).second)return false;}
        if(!(in>>n)||n>maxEntries)return false;
        for(std::size_t i=0;i<n;++i){std::uint64_t k;Instance a;if(!(in>>k)||!readCount(in,a.hits)||!readCount(in,a.misses)||!inst.emplace(k,a).second)return false;}
        return true;
    }
public:
    WorldMotion motion(Mode m,float size)const{auto k=bucket(m,size);auto result=local.motion[k];result.merge(imported.motion[k]);return result;}
    WorldEffect effect(int id,Mode m,float size)const{auto k=typeKey(id,m,size);WorldEffect e;
        if(auto it=local.effects.find(k);it!=local.effects.end())e=it->second;if(auto it=imported.effects.find(k);it!=imported.effects.end())e.merge(it->second);return e;}
    WorldContact contact(int id,Mode m,float size)const{auto k=typeKey(id,m,size);WorldContact c;
        for(auto d:{&local,&imported})if(auto it=d->contacts.find(k);it!=d->contacts.end()){c.supports=std::min(1000000u,c.supports+it->second.supports);c.deaths=std::min(1000000u,c.deaths+it->second.deaths);}return c;}
    bool fake(Rect const& r)const{if(!isOrb(r.interactive))return false;auto it=instances.find(instanceKey(r));return it!=instances.end()&&it->second.hits==0&&it->second.misses>=3;}
    std::size_t fakeCount()const{std::size_t n=0;for(auto const& [k,v]:instances)if(!v.hits&&v.misses>=3)++n;return n;}
    std::size_t objectCount()const{return local.effects.size()+local.contacts.size();}
    void resetTrack(){tracks={};}
    void death(int object,Mode m,float size){if(object<0)return;auto k=typeKey(object,m,size);if(local.contacts.size()<maxEntries||local.contacts.contains(k))bump(local.contacts[k].deaths);}
    // Current input is the action applied since the previous observation.
    void observe(SensorMap& map,WorldSample b,unsigned player=0,bool manual=false){
        if(player>=tracks.size()||!std::isfinite(b.x)||!std::isfinite(b.y)||!std::isfinite(b.v)||!std::isfinite(b.setting)||!std::isfinite(b.size))return;
        auto& t=tracks[player];if(!t.valid){t.last=b;t.valid=true;return;}
        auto a=t.last;if(b.tick<=a.tick)return;t.last=b;
        float dt=(b.tick-a.tick)*.5f;if(dt<.5f||dt>8){t.pending.reset();return;}
        float dx=(b.x-a.x)/dt,dy=(b.y-a.y)/dt;
        bool press=b.held&&!a.held;
        bool change=a.mode!=b.mode||a.flipped!=b.flipped||std::abs(a.setting-b.setting)>.04f||std::abs(a.size-b.size)>.08f;
        bool impulse=std::abs(b.v-a.v)>.55f+dt*.16f&&std::abs(b.v)<12;
        bool moved=std::abs(b.x-a.x)>25+dt*3||std::abs(b.y-a.y)>25+dt*3;
        // Only attribute a transition to an unambiguous nearby interactive.
        auto nearby=map.nearby(a.x,25,35);
        if(!t.pending){
            std::optional<Rect> choice;unsigned candidates=0;
            for(auto const& r:nearby){
                if(!r.isInteractive()||r.nativeInactive||(r.inactive&&!manual)||t.seen.contains(instanceKey(r)))continue;
                if(isOrb(r.interactive)&&!press&&!(b.held&&!r.overlaps(a.x,a.y,5,5)&&r.overlaps(b.x,b.y,5,5)))continue;
                if(!r.overlaps(a.x,a.y,5,5)&&!r.overlaps(b.x,b.y,5,5))continue;
                ++candidates;choice=r;
            }
            if(candidates==1){t.pending=choice;t.pendingTick=a.tick;t.before=a;}
        }
        bool interaction=t.pending.has_value();
        if(t.pending){
            auto r=*t.pending;auto key=instanceKey(r);
            bool action=change||moved||(r.interactive!=Interactive::Portal&&impulse);
            // A normal grounded jump or ball switch is ambiguous with nearby
            // orb activation; do not identify it as an orb effect.
            bool ambiguous=isOrb(r.interactive)&&(t.before.ground||t.before.mode==Mode::Ufo||t.before.mode==Mode::Swing||
                ((t.before.mode==Mode::Ship||t.before.mode==Mode::Wave)&&!change));
            if(isPad(r.interactive)&&t.before.ground&&b.held&&!t.before.held&&!change)ambiguous=true;
            if(action&&!ambiguous){
                measure(local,r,t.before,b,impulse);if(isOrb(r.interactive)&&(instances.size()<maxEntries||instances.contains(key))){bump(instances[key].hits);map.setInactive(r.identity,false);}
                t.seen.insert(key);t.pending.reset();
            }else if(b.tick-t.pendingTick>=16||ambiguous||moved){
                // Misses count at most once per instance per attempt, and
                // only for airborne presses inside the core of an orb.
                if(!action&&!ambiguous&&isOrb(r.interactive)&&!t.before.held&&r.overlaps(t.before.x,t.before.y,3,3)&&
                    (instances.size()<maxEntries||instances.contains(key))){
                    auto& e=instances[key];bump(e.misses);
                    if(fake(r))map.setInactive(r.identity);
                }
                t.seen.insert(key);t.pending.reset();
            }
        }
        auto& m=local.motion[bucket(a.mode,a.size)];
        bool smooth=!change&&!moved&&dx>.15f&&dx<4.5f;
        if(smooth&&!interaction){
            m.speed[band(a.setting)].add(dx);bump(m.observations);
            if(a.mode==Mode::Wave&&std::abs(dy)<8&&std::abs(dy)>.15f)m.ratio[b.held].add(std::abs(dy/dx));
            if(!a.ground&&!b.ground&&!press&&std::abs(b.v-a.v)<.25f*dt+.05f){
                float acc=(b.v-a.v)*sign(a.flipped)/dt;
                if(std::abs(acc)<=.25f)m.acceleration[b.held].add(acc);
            }
            if((a.ground&&!b.ground&&b.held)||(a.mode==Mode::Ufo&&press)){
                float v=b.v*sign(b.flipped);if(v>.4f&&v<7)m.impulse.add(v);
            }
        }
        if(!interaction&&press){bump(m.presses);if(a.flipped!=b.flipped&&a.mode==b.mode){bump(m.flips);if(std::abs(b.v)<8)m.flipImpulse.add(b.v*sign(b.flipped));}}
        if(b.ground&&walks(b.mode)&&!change&&!moved){
            auto& current=local.motion[bucket(b.mode,b.size)];
            for(auto const& r:map.nearby(b.x,18*b.size,18*b.size)){
                if(!r.solid()||(r.slope&&r.floorSlope==b.flipped))continue;
                float g=sign(b.flipped),surface=r.slope?r.surface(b.x):g>0?r.high(b.x-10*b.size,b.x+10*b.size):r.low(b.x-10*b.size,b.x+10*b.size);
                float offset=(b.y-surface)*g;
                if(std::abs(offset-15*b.size)>5*b.size)continue;
                auto k=instanceKey(r);if(t.supports.insert(k).second){bump(current.landings);current.landing.add(offset);auto type=typeKey(r.objectId,b.mode,b.size);if(local.contacts.size()<maxEntries||local.contacts.contains(type))bump(local.contacts[type].supports);}
                break;
            }
        }
    }
    bool save(std::filesystem::path path)const{
        path+=".world";auto tmp=path;tmp+=".tmp";auto bak=path;bak+=".bak";
        std::ofstream out(tmp,std::ios::trunc);if(!out)return false;out.precision(10);out<<"DASHWORLD1\n";
        for(auto const& m:local.motion){for(auto const& v:m.speed)writeMean(out,v);for(auto const& v:m.acceleration)writeMean(out,v);for(auto const& v:m.ratio)writeMean(out,v);writeMean(out,m.impulse);writeMean(out,m.landing);writeMean(out,m.flipImpulse);out<<m.observations<<' '<<m.flips<<' '<<m.presses<<' '<<m.landings<<'\n';}
        out<<local.effects.size()<<'\n';for(auto const& [k,e]:local.effects){out<<k<<' '<<e.events<<' '<<e.flip<<' '<<e.moved<<' '<<e.speedChanged<<' '<<e.sizeChanged<<' ';for(auto v:e.destination)out<<v<<' ';writeMean(out,e.impulse);writeMean(out,e.speed);writeMean(out,e.size);out<<'\n';}
        out<<local.contacts.size()<<'\n';for(auto const& [k,c]:local.contacts)out<<k<<' '<<c.supports<<' '<<c.deaths<<'\n';
        out<<instances.size()<<'\n';for(auto const& [k,i]:instances)out<<k<<' '<<i.hits<<' '<<i.misses<<'\n';
        out.close();if(!out)return false;std::error_code ec;std::filesystem::remove(bak,ec);ec.clear();bool exists=std::filesystem::exists(path,ec);if(ec)return false;
        if(exists){std::filesystem::rename(path,bak,ec);if(ec)return false;}std::filesystem::rename(tmp,path,ec);if(ec){if(exists){std::error_code restore;std::filesystem::rename(bak,path,restore);}return false;}
        std::filesystem::remove(bak,ec);return true;
    }
    bool load(std::filesystem::path brain){brain+=".world";Data d;decltype(instances) i;if(!read(brain,d,i))return false;local=std::move(d);instances=std::move(i);resetTrack();return true;}
    void import(std::filesystem::path brain){imported={};auto filename=brain.filename().string();if(filename.size()<22)return;auto suffix=filename.substr(22)+".world";auto own=brain;own+=".world";
        std::error_code ec;for(std::filesystem::directory_iterator it(brain.parent_path(),ec),end;!ec&&it!=end;it.increment(ec)){auto file=it->path();auto n=file.filename().string();
            if(file==own||!n.starts_with("level-")||n.size()<22||n.substr(22)!=suffix)continue;Data d;decltype(instances) ignored;if(!read(file,d,ignored))continue;
            for(unsigned j=0;j<d.motion.size();++j)imported.motion[j].merge(d.motion[j]);
            for(auto const& [k,e]:d.effects)if(imported.effects.size()<maxEntries||imported.effects.contains(k))imported.effects[k].merge(e);
            for(auto const& [k,c]:d.contacts)if(imported.contacts.size()<maxEntries||imported.contacts.contains(k)){auto& v=imported.contacts[k];v.supports=std::min(1000000u,v.supports+c.supports);v.deaths=std::min(1000000u,v.deaths+c.deaths);}
        }
    }
};
}
