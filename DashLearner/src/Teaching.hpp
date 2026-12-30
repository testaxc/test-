#pragma once
#include "Neuro.hpp"
#include <unordered_map>
#include <optional>
#include <unordered_set>
namespace dash {
struct Example {float x=0,y=0,vy=0; Mode mode=Mode::Cube; bool ground=false,flipped=false,held=false;bool dual=false;float x2=0,y2=0,vy2=0;Mode mode2=Mode::Cube;bool ground2=false,flipped2=false;};
// A deliberately local demonstration memory. It cannot claim to know what a
// human intended: it returns a held/released input only near an observed state.
class TeachingMemory {
    static constexpr std::size_t limit=160000;
    struct Record{Example state;unsigned hold=0,release=0;};
    std::unordered_map<int,std::vector<Record>> cells;
    std::vector<Example> pending;
    std::size_t count=0;
    mutable bool dirty=false;
    static int cell(float x){return static_cast<int>(std::clamp(std::floor(x/2.f),-10000000.f,10000000.f));}
    static bool valid(Example const& e){return std::isfinite(e.x)&&std::isfinite(e.y)&&std::isfinite(e.vy)&&std::abs(e.x)<20000000.f&&std::abs(e.y)<1000000.f&&std::abs(e.vy)<100000.f&&static_cast<unsigned>(e.mode)<modes&&(!e.dual||(std::isfinite(e.x2)&&std::isfinite(e.y2)&&std::isfinite(e.vy2)&&std::abs(e.x2)<20000000.f&&std::abs(e.y2)<1000000.f&&std::abs(e.vy2)<100000.f&&static_cast<unsigned>(e.mode2)<modes));}
    static bool context(Example const&a,Example const&b){return a.mode==b.mode&&a.ground==b.ground&&a.flipped==b.flipped&&a.dual==b.dual&&(!a.dual||(a.mode2==b.mode2&&a.ground2==b.ground2&&a.flipped2==b.flipped2));}
    void insert(Example e,std::unordered_set<std::uint64_t>& seen){
        int c=cell(e.x);auto& bucket=cells[c];std::size_t i=0;
        for(;i<bucket.size();++i){
            auto const& v=bucket[i].state;
            if(context(v,e)&&std::abs(v.y-e.y)<3.f&&std::abs(v.vy-e.vy)<.6f&&(!e.dual||(std::abs(v.x2-e.x2)<3.f&&std::abs(v.y2-e.y2)<3.f&&std::abs(v.vy2-e.vy2)<.6f)))break;
        }
        if(i==bucket.size()){
            if(count>=limit||bucket.size()>=12)return;
            bucket.push_back({e,0,0});++count;
        }
        // One vote per nearby state/action per demonstration, not per rendered frame.
        auto k=(static_cast<std::uint64_t>(c+10000000)*16+i)*2+e.held;
        if(!seen.insert(k).second)return;
        auto& r=bucket[i];auto& votes=e.held?r.hold:r.release;
        if(votes<1000000)++votes;
        dirty=true;
    }
public:
    std::size_t size()const{return count;}
    std::size_t queued()const{return pending.size();}
    void clearPending(){pending.clear();}
    void observe(Example e){
        if(!valid(e))return;
        if(!pending.empty()&&std::abs(pending.back().x-e.x)<.01f&&context(pending.back(),e)){pending.back()=e;return;}
        if(pending.size()<limit)pending.push_back(e);
    }
    // A jump that ends in death is not a successful demonstration, even if
    // the takeoff was more than 40 units before the collision.
    float provenReached(float reached,bool completed=false)const{
        if(completed||pending.empty())return reached;
        auto const& last=pending.back();
        if(last.dual)return reached-65.f;
        if(last.mode!=Mode::Cube||last.ground)return reached;
        for(auto i=pending.rbegin();i!=pending.rend();++i){
            if(i->mode!=last.mode)break;
            if(i->flipped!=last.flipped)break;
            if(i->ground){
                if(i->held)return std::min(reached,i->x+39.f);
                break;
            }
        }
        return reached;
    }
    std::size_t commit(float reached,bool completed=false,bool keepTail=false){
        reached=provenReached(reached,completed);
        std::size_t accepted=0;std::unordered_set<std::uint64_t> seen;
        std::vector<Example> tail;
        for(auto e:pending) if(completed||reached-e.x>=40.f){insert(e,seen);++accepted;}else if(keepTail)tail.push_back(e);
        pending=std::move(tail);return accepted;
    }
    std::optional<bool> advise(Example q)const {
        if(!valid(q))return {};
        float hold=0,release=0;
        for(int k=cell(q.x)-2;k<=cell(q.x)+2;++k){
            auto it=cells.find(k);if(it==cells.end())continue;
            for(auto const&r:it->second){
                auto const& e=r.state;if(!context(e,q))continue;
                float dx=std::abs(e.x-q.x),dy=std::abs(e.y-q.y),dv=std::abs(e.vy-q.vy);
                if(dx>3.2f||dy>7.f||dv>2.0f)continue;
                float d=dx+dy*.6f+dv*1.8f;
                if(q.dual){float x2=std::abs(e.x2-q.x2),y2=std::abs(e.y2-q.y2),v2=std::abs(e.vy2-q.vy2);if(x2>3.2f||y2>7.f||v2>2.f)continue;d+=x2+y2*.6f+v2*1.8f;}
                float weight=1.f/((1.f+d)*(1.f+d));
                float n=static_cast<float>(r.hold+r.release);
                if(n>0){float confidence=std::min(n,8.f);hold+=weight*confidence*r.hold/n;release+=weight*confidence*r.release/n;}
            }
        }
        if(hold+release<.0001f||std::abs(hold-release)<.20f*(hold+release))return {};
        return hold>release;
    }
    // Independent observations, not a stitched replay: display only confident samples.
    std::vector<Example> nearby(float x,Mode mode,bool flipped,bool dual=false)const{
        std::vector<Example> samples;
        for(int k=cell(x-55);k<=cell(x+285);++k){
            auto it=cells.find(k);if(it==cells.end())continue;
            for(auto const& r:it->second){
                if(r.state.dual!=dual||r.state.mode!=mode||r.state.flipped!=flipped||r.hold==r.release)continue;
                auto e=r.state;e.held=r.hold>r.release;samples.push_back(e);
                if(samples.size()>=100)return samples;
            }
        }
        return samples;
    }
    bool save(std::filesystem::path target)const{
        if(!dirty)return true;
        auto tmp=target;tmp+=".tmp";auto bak=target;bak+=".bak";
        std::ofstream out(tmp,std::ios::trunc);if(!out)return false;
        out.precision(9);out<<"DASHTEACH3 "<<count<<'\n';
        for(auto const&[key,bucket]:cells)for(auto const&r:bucket){auto const& e=r.state;out<<e.x<<' '<<e.y<<' '<<e.vy<<' '<<static_cast<unsigned>(e.mode)<<' '<<e.ground<<' '<<e.flipped<<' '<<r.hold<<' '<<r.release<<' '<<e.dual<<' '<<e.x2<<' '<<e.y2<<' '<<e.vy2<<' '<<static_cast<unsigned>(e.mode2)<<' '<<e.ground2<<' '<<e.flipped2<<'\n';}
        out.close();if(!out)return false;
        std::error_code ec;std::filesystem::remove(bak,ec);ec.clear();bool had=std::filesystem::exists(target,ec);if(ec)return false;
        if(had){std::filesystem::rename(target,bak,ec);if(ec)return false;}
        std::filesystem::rename(tmp,target,ec);if(ec){if(had){std::error_code restore;std::filesystem::rename(bak,target,restore);}return false;}
        std::filesystem::remove(bak,ec);dirty=false;return true;
    }
    bool load(std::filesystem::path target){
        std::ifstream in(target);if(!in)return !std::filesystem::exists(target);
        std::string magic;std::size_t n;if(!(in>>magic>>n)||(magic!="DASHTEACH1"&&magic!="DASHTEACH2"&&magic!="DASHTEACH3")||n>limit)return false;
        TeachingMemory tmp;
        for(std::size_t i=0;i<n;++i){
            Example e;unsigned mode,g,f,h=0,r=0;
            if(!(in>>e.x>>e.y>>e.vy>>mode>>g>>f>>h)||mode>=modes||g>1||f>1)return false;
            if(magic=="DASHTEACH1"){if(h>1)return false;r=1-h;}
            else if(!(in>>r)||h>1000000||r>1000000||h+r==0)return false;
            if(magic=="DASHTEACH3"){unsigned d,m2,g2,f2;if(!(in>>d>>e.x2>>e.y2>>e.vy2>>m2>>g2>>f2)||d>1||m2>=modes||g2>1||f2>1)return false;e.dual=d;e.mode2=static_cast<Mode>(m2);e.ground2=g2;e.flipped2=f2;}
            e.mode=static_cast<Mode>(mode);e.ground=g;e.flipped=f;e.held=h>r;if(!valid(e))return false;
            auto& bucket=tmp.cells[cell(e.x)];if(bucket.size()>=12)return false;
            bucket.push_back({e,h,r});++tmp.count;
        }
        *this=std::move(tmp);return true;
    }
};
}
