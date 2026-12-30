#pragma once
#include "LocalLearner.hpp"
#include <unordered_set>
namespace dash {
// Actual outcome evidence, separate from optimistic simulator scores. Positions
// are local to a level; the context map contains no absolute position.
class MistakeMemory {
    struct Evidence {float failures[2]{},passes[2]{},target[2]{};};
    struct Zone {float x=0,y=0;unsigned mode=0,cause=0;int object=-1;unsigned deaths=0,misses=0;};
    struct Sample {std::uint64_t key,context;float x,y,v;Tick tick;Mode mode;bool held,ground,flipped,edge,orb;int safe;};
    std::unordered_map<std::uint64_t,Evidence> local,shared,imported;
    std::unordered_map<std::uint64_t,Zone> zones;
    std::deque<Sample> trace;
    std::unordered_set<std::uint64_t> passed,passedShared;
    static constexpr std::size_t limit=100000;
    static unsigned bin(float v,float width,int offset,int max){
        return static_cast<unsigned>(std::clamp(std::floor(v/width)+offset,0.f,float(max)));
    }
    static std::uint64_t zoneKey(float x,Mode m){return std::uint64_t(bin(x,30.f,1000000,2000000))*8+static_cast<unsigned>(m);}
    static float risk(Evidence const& e,bool down){
        unsigned a=down;return std::clamp((e.failures[a]-1.4f*e.passes[a])/(1.f+.15f*e.passes[a]),0.f,12.f);
    }
    static float lookup(std::unordered_map<std::uint64_t,Evidence> const& table,std::uint64_t k,bool down){
        auto i=table.find(k);return i==table.end()?0.f:risk(i->second,down);
    }
    static void fail(std::unordered_map<std::uint64_t,Evidence>& table,std::uint64_t k,bool down,float x,float weight){
        if(table.size()>=limit&&!table.contains(k))return;
        auto& e=table[k];unsigned a=down;
        e.failures[a]=std::min(100.f,e.failures[a]+weight);e.target[a]=x;
    }
    void markPassed(Sample const&s){
        auto it=local.find(s.key);
        if(it==local.end()||it->second.failures[s.held]<=0||!passed.insert(s.key*2+s.held).second)return;
        auto& e=it->second;auto a=unsigned(s.held);
        e.passes[a]=std::min(100.f,e.passes[a]+1.2f);
        auto q=shared.find(s.context);
        if(q!=shared.end()&&passedShared.insert(s.context*2+a).second)q->second.passes[a]=std::min(100.f,q->second.passes[a]+.8f);
    }
    void confirm(float x,bool won=false){
        for(auto const& s:trace){
            auto it=local.find(s.key);
            if(it!=local.end()&&(won||x>it->second.target[s.held]+25.f)&&x>s.x+25.f)markPassed(s);
        }
        // The rolling trace spans the longest planned jump plus a clearance margin.
        while(!trace.empty()&&(x-trace.front().x>240.f||trace.size()>200))trace.pop_front();
    }
    static bool readTable(std::istream& in,std::unordered_map<std::uint64_t,Evidence>& table){
        std::size_t n=0;if(!(in>>n)||n>limit)return false;
        for(std::size_t i=0;i<n;++i){
            std::uint64_t k;Evidence e;if(!(in>>k))return false;
            for(unsigned a=0;a<2;++a)if(!(in>>e.failures[a]>>e.passes[a]>>e.target[a])||
                !std::isfinite(e.failures[a])||!std::isfinite(e.passes[a])||!std::isfinite(e.target[a])||
                e.failures[a]<0||e.failures[a]>100||e.passes[a]<0||e.passes[a]>100)return false;
            if(!table.emplace(k,e).second)return false;
        }
        return true;
    }
    static void writeTable(std::ostream& out,std::unordered_map<std::uint64_t,Evidence> const& table){
        out<<table.size()<<'\n';
        for(auto const& [k,e]:table){out<<k;for(unsigned a=0;a<2;++a)out<<' '<<e.failures[a]<<' '<<e.passes[a]<<' '<<e.target[a];out<<'\n';}
    }
public:
    unsigned corrections=0,avoided=0;
    static std::uint64_t key(float x,float y,float v,Mode mode,bool ground,bool flipped){
        std::uint64_t k=bin(x,6.f,1000000,2000000);
        k=k*262144+bin(y,8.f,131072,262143);
        k=k*64+bin(v,.4f,32,63);
        return ((k*8+static_cast<unsigned>(mode))*2+ground)*2+flipped;
    }
    void begin(){trace.clear();passed.clear();passedShared.clear();avoided=0;}
    std::size_t size()const{return local.size();}
    std::size_t importedSize()const{return imported.size();}
    float penalty(float x,float y,float v,Mode m,bool ground,bool flipped,bool down)const{
        if(local.empty())return 0;
        return std::max({lookup(local,key(x,y,v,m,ground,flipped),down),
            .55f*lookup(local,key(x-3.f,y,v,m,ground,flipped),down),
            .55f*lookup(local,key(x+3.f,y,v,m,ground,flipped),down)});
    }
    float generalPenalty(Sense const& s,bool down)const{
        auto k=LocalLearner::generalKey(s);
        return .45f*lookup(shared,k,down)+.30f*lookup(imported,k,down);
    }
    float margin(float x,float y,Mode mode)const{
        if(zones.empty())return 0;
        float r=0;
        for(float dx:{-30.f,0.f,30.f}){
            auto it=zones.find(zoneKey(x+dx,mode));if(it==zones.end())continue;
            auto const& z=it->second;
            if(std::abs(x-z.x)<38.f&&std::abs(y-z.y)<45.f)
                r=std::max(r,std::min(2.5f,.35f*z.misses));
        }
        return r;
    }
    void observe(Sense const& s,float x,float y,float v,bool ground,bool flipped,bool down,Tick tick,int safe){
        if(!std::isfinite(x)||!std::isfinite(y)||!std::isfinite(v))return;
        bool edge=trace.empty()||trace.back().held!=down||trace.back().mode!=s.mode||trace.back().ground!=ground||trace.back().flipped!=flipped||trace.back().orb!=(s.canActivate&&isOrb(s.interactive));
        if(!trace.empty()&&!edge&&tick-trace.back().tick<4)return;
        confirm(x);
        trace.push_back({key(x,y,v,s.mode,ground,flipped),LocalLearner::generalKey(s),x,y,v,tick,s.mode,down,ground,flipped,edge,s.canActivate&&isOrb(s.interactive),safe});
    }
    void finish(float x,float y,Mode mode,Tick tick,bool won,unsigned cause=2,int object=-1){
        confirm(x,won);
        if(won||trace.empty()){trace.clear();return;}
        auto zk=zoneKey(x,mode);
        if(zones.size()<limit||zones.contains(zk)){
            auto& z=zones[zk];z.x=x;z.y=y;z.mode=static_cast<unsigned>(mode);z.cause=cause;z.object=object;
            z.deaths=std::min(1000000u,z.deaths+1);
            auto const& last=trace.back();
            // Only count a false-safe claim close to the crash; not an obsolete prediction.
            if(last.mode==mode&&tick>=last.tick&&tick-last.tick<=16&&last.safe>(tick-last.tick)/2+5){
                z.misses=std::min(1000000u,z.misses+1);++corrections;
            }
        }
        // Airborne orb decisions are actionable, unlike ordinary midair cube
        // clicks. Attribute the crash to the latest orb opportunity before
        // blaming a much earlier normal jump.
        if(mode==Mode::Cube){
            Sample const* orb=nullptr;
            for(auto i=trace.rbegin();i!=trace.rend();++i){
                auto const& s=*i;
                if(s.mode!=mode||x-s.x>180.f||tick<s.tick||tick-s.tick>320)break;
                if(s.orb){if(!orb||s.held)orb=&s;if(s.held)break;}
                else if(orb||s.ground)break;
            }
            if(orb){
                fail(local,orb->key,orb->held,x,3.5f);
                fail(shared,orb->context,orb->held,0,1.f);
                trace.clear();return;
            }
        }
        // If the cube died in flight, blame the actual takeoff rather than
        // the preceding waits. Otherwise the learner tends to jump even earlier.
        if(mode==Mode::Cube&&!trace.back().ground){
            for(auto i=trace.rbegin();i!=trace.rend();++i){
                auto const& s=*i;
                if(s.mode!=mode||x-s.x>180.f||tick<s.tick||tick-s.tick>320)break;
                if(!s.ground)continue;
                if(s.held){
                    fail(local,s.key,true,x,3.5f);
                    fail(shared,s.context,true,0,1.f);
                    trace.clear();return;
                }
                break;
            }
        }
        std::unordered_set<std::uint64_t> seen,seenShared;
        for(auto i=trace.rbegin();i!=trace.rend();++i){
            auto const& s=*i;float d=x-s.x;
            if(d>160.f)break;
            if(d< -5.f||s.mode!=mode||tick<s.tick||tick-s.tick>300)continue;
            // A cube's meaningful choice is normally the takeoff/ground decision.
            // Airborne input cannot change an ordinary cube's ballistic trajectory.
            if(mode==Mode::Cube&&!s.ground)continue;
            float w=(d<25?1.7f:d<75?1.25f:.65f)*(s.edge?1.35f:1.f);
            if(seen.insert(s.key*2+s.held).second)fail(local,s.key,s.held,x,w);
            if(seenShared.insert(s.context*2+s.held).second)fail(shared,s.context,s.held,0,w*.65f);
        }
        trace.clear();
    }
    bool save(std::filesystem::path path)const{
        path+=".mistakes";auto tmp=path;tmp+=".tmp";auto bak=path;bak+=".bak";
        std::ofstream out(tmp,std::ios::trunc);if(!out)return false;
        out.precision(9);out<<"DASHMISTAKES1 "<<corrections<<'\n';writeTable(out,local);writeTable(out,shared);
        out<<zones.size()<<'\n';
        for(auto const& [k,z]:zones)out<<k<<' '<<z.x<<' '<<z.y<<' '<<z.mode<<' '<<z.cause<<' '<<z.object<<' '<<z.deaths<<' '<<z.misses<<'\n';
        out.close();if(!out)return false;
        std::error_code ec;std::filesystem::remove(bak,ec);ec.clear();bool had=std::filesystem::exists(path,ec);if(ec)return false;
        if(had){std::filesystem::rename(path,bak,ec);if(ec)return false;}
        std::filesystem::rename(tmp,path,ec);if(ec){if(had){std::error_code e;std::filesystem::rename(bak,path,e);}return false;}
        std::filesystem::remove(bak,ec);return true;
    }
    bool load(std::filesystem::path path){
        path+=".mistakes";std::ifstream in(path);if(!in)return !std::filesystem::exists(path);
        MistakeMemory m;std::string magic;std::size_t n;
        if(!(in>>magic>>m.corrections)||magic!="DASHMISTAKES1"||!readTable(in,m.local)||!readTable(in,m.shared)||!(in>>n)||n>limit)return false;
        for(std::size_t i=0;i<n;++i){std::uint64_t k;Zone z;
            if(!(in>>k>>z.x>>z.y>>z.mode>>z.cause>>z.object>>z.deaths>>z.misses)||!std::isfinite(z.x)||!std::isfinite(z.y)||z.mode>=modes||z.cause>3||z.deaths>1000000||z.misses>z.deaths)return false;
            if(!m.zones.emplace(k,z).second)return false;
        }
        *this=std::move(m);return true;
    }
    void import(std::filesystem::path own){
        imported.clear();auto name=own.filename().string();if(name.size()<22)return;
        auto suffix=name.substr(22)+".mistakes";auto ownFile=own;ownFile+=".mistakes";
        std::error_code ec;
        for(std::filesystem::directory_iterator it(own.parent_path(),ec),end;!ec&&it!=end;it.increment(ec)){
            auto p=it->path();auto n=p.filename().string();
            if(p==ownFile||!n.starts_with("level-")||n.size()<22||n.substr(22)!=suffix)continue;
            auto brain=p;brain.replace_extension();MistakeMemory m;if(!m.load(brain))continue;
            for(auto const& [k,e]:m.shared){
                if(imported.size()>=limit&&!imported.contains(k))continue;
                auto& dest=imported[k];
                for(unsigned a=0;a<2;++a){dest.failures[a]=std::min(100.f,dest.failures[a]+e.failures[a]);dest.passes[a]=std::min(100.f,dest.passes[a]+e.passes[a]);}
            }
        }
    }
};
}
