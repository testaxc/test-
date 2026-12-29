#include <Geode/Geode.hpp>
#include <Geode/modify/PlayLayer.hpp>
#include <Geode/modify/PauseLayer.hpp>
#include <Geode/modify/GJBaseGameLayer.hpp>
#include <Geode/binding/GJGameLevel.hpp>
#include <Geode/binding/PlayerObject.hpp>
#include <Geode/binding/GameObject.hpp>
#include <Geode/binding/LevelSettingsObject.hpp>
#include <Geode/binding/UILayer.hpp>
#include <Geode/ui/GeodeUI.hpp>
#include <array>
#include <functional>
#include "Learner.hpp"
#include "Neuro.hpp"
#include "History.hpp"
#include "Sessions.hpp"
#include <Geode/ui/Popup.hpp>

using namespace geode::prelude;

namespace {
    // Gameplay, pause and command hooks all run on the game thread.
    PlayLayer* activeLayer = nullptr;
    constexpr float panelWidth=178.f;
    constexpr float panelHeight=110.f;

    CCLabelBMFont* makeLabel(char const* text, float scale, CCPoint position, CCPoint anchor) {
        auto label=CCLabelBMFont::create(text,"bigFont.fnt");
        label->setScale(scale);label->setAnchorPoint(anchor);label->setPosition(position);
        return label;
    }
}

class $modify(DashLearnerLayer, PlayLayer) {
    struct Fields {
        dash::Learner learner;
        dash::NeuroLearner neuro;
        dash::LocalLearner local;
        dash::PredictLearner predict;
        dash::SensorMap sensors;
        dash::Sense sense;
        dash::History neuroHistory, timingHistory, localHistory, predictHistory;
        dash::SessionStore sessions;
        unsigned slot=1;
        std::uint64_t neuroRun=0,timingRun=0,localRun=0,predictRun=0;
        unsigned training=3; // 0 Timing, 1 Neuro V1, 2 Local reward V2, 3 Predictive V3
        bool armed=false, ready=false, held=false;
        dash::Tick origin=0, tick=0;
        double elapsed=0, hudDelay=0;
        float peak=0;
        std::uint64_t pulses=0;
        CCLayerColor* panel=nullptr;
        CCLabelBMFont* title=nullptr;
        std::array<CCLabelBMFont*,8> values{};
        std::filesystem::path savePath, neuroPath, localPath,predictPath;
        bool visuals=false;
        CCDrawNode* visualNode=nullptr;
        std::array<CCLabelBMFont*,12> visualLabels{};
        CCLabelBMFont* brainLabel=nullptr;
        ~Fields(){if(visualNode)visualNode->release();}
        std::string message="Idle";
    };

    bool eligible() {
        return m_level && m_level->m_levelType == GJLevelType::Editor &&
            m_levelSettings && !m_levelSettings->m_platformerMode &&
            !m_levelSettings->m_twoPlayerMode && !m_isPracticeMode;
    }
    bool isArmed(){return m_fields->armed;}
    bool canTrain(){return m_fields->ready && eligible();}
    unsigned trainingMode(){return m_fields->training;}
    char const* trainingLabel(){switch(trainingMode()){case 0:return "Timing";case 1:return "Neuro";case 2:return "V2";default:return "V3";}}
    char const* modeButton(){switch(trainingMode()){case 0:return "T";case 1:return "N";case 2:return "V2";default:return "V3";}}
    unsigned currentSlot(){return m_fields->slot;}
    dash::SessionSummary summary(unsigned slot){
        auto f=m_fields.self();
        if(slot==f->slot)return {slot,true,f->learner.attempts,f->neuro.attempts,f->learner.best.percent,f->neuro.best.percent,f->local.attempts,f->local.best.percent,f->predict.attempts,f->predict.best.percent};
        return dash::sessionSummary(f->sessions,slot);
    }
    void applySession(unsigned slot,dash::SessionData&& loaded){
        auto f=m_fields.self();auto paths=f->sessions.paths(slot);
        f->slot=slot;f->savePath=paths.timing;f->neuroPath=paths.neuro;f->localPath=paths.local;f->predictPath=paths.predict;
        f->learner=std::move(loaded.timing);f->neuro=std::move(loaded.neuro);f->local=std::move(loaded.local);f->predict=std::move(loaded.predict);
        f->timingHistory=std::move(loaded.timingHistory);f->neuroHistory=std::move(loaded.neuroHistory);f->localHistory=std::move(loaded.localHistory);f->predictHistory=std::move(loaded.predictHistory);
        f->timingRun=0;f->neuroRun=0;f->localRun=0;f->predictRun=0;f->peak=0;f->elapsed=0;f->tick=0;f->pulses=0;f->sense={};
    }
    bool switchSession(unsigned slot){
        auto f=m_fields.self();
        if(!canTrain()||slot<1||slot>dash::sessionCount)return false;
        if(slot==f->slot)return true;
        // Load target before changing current paths; never overwrite a malformed save.
        dash::SessionData loaded;
        if(!loaded.load(f->sessions.paths(slot)))return false;
        f->armed=false;abortEpisode();sendButton(false);f->message="Stopped";
        if(!persist()||!f->sessions.select(slot)){refreshHud();return false;}
        applySession(slot,std::move(loaded));f->message="Loaded";refreshHud();return true;
    }
    dash::History& history(){auto f=m_fields.self();return f->training==3?f->predictHistory:f->training==2?f->localHistory:f->training==1?f->neuroHistory:f->timingHistory;}
    dash::Trial captureTrial(PlayerObject* player, GameObject* object, bool complete){
        auto f=m_fields.self();dash::Trial t;
        t.attempt=f->training==3?f->predict.attempts:f->training==2?f->local.attempts:f->training==1?f->neuro.attempts:f->learner.attempts;
        t.percent=std::clamp(f->peak,0.f,100.f);t.seconds=f->elapsed;
        t.mode=playerMode();t.held=f->held;t.inputs=f->pulses;
        t.hazard=f->training!=0?f->sense.hazardDistance:300.f;
        if(player){auto pos=player->getPosition();t.x=pos.x;t.y=pos.y;
            t.velocity=static_cast<float>(player->m_yVelocity);t.grounded=player->m_isOnGround;t.flipped=player->m_isUpsideDown;}
        if(complete)t.outcome=dash::Outcome::Complete;
        else if(object){
            t.objectId=object->m_objectID;auto type=object->m_objectType;
            if(type==GameObjectType::Hazard||type==GameObjectType::AnimatedHazard)t.outcome=dash::Outcome::Hazard;
            else if(type==GameObjectType::Solid||type==GameObjectType::Slope)t.outcome=dash::Outcome::Solid;
        }
        return t;
    }
    void recordTrial(dash::Trial trial){
        if(trainingMode()==3){trial.reward=m_fields->predict.positive;trial.penalty=m_fields->predict.negative;}
        if(trainingMode()==2){trial.reward=m_fields->local.positive;trial.penalty=m_fields->local.negative;}
        if(!history().append(trial))log::warn("Dash Learner: could not append trial history");
    }
    bool running(){auto f=m_fields.self();return f->training==3?f->predict.running:f->training==2?f->local.running:f->training==1?f->neuro.running:f->learner.running;}
    void abortEpisode(){auto f=m_fields.self();f->learner.abort();f->neuro.abort();f->local.abort();f->predict.abort();}
    dash::Mode playerMode() {
        auto p=m_player1;
        if(!p)return dash::Mode::Cube;
        if(p->m_isShip)return dash::Mode::Ship;
        if(p->m_isBall)return dash::Mode::Ball;
        if(p->m_isBird)return dash::Mode::Ufo;
        if(p->m_isDart)return dash::Mode::Wave;
        if(p->m_isRobot)return dash::Mode::Robot;
        if(p->m_isSpider)return dash::Mode::Spider;
        if(p->m_isSwing)return dash::Mode::Swing;
        return dash::Mode::Cube;
    }
    void indexSensors(){
        std::vector<dash::Rect> objects;
        if(m_objects){
            for(unsigned i=0;i<m_objects->count();++i){
                auto obj=static_cast<GameObject*>(m_objects->objectAtIndex(i));
                if(!obj)continue;
                auto t=obj->m_objectType;
                bool hazard=t==GameObjectType::Hazard || t==GameObjectType::AnimatedHazard;
                bool solid=t==GameObjectType::Solid || t==GameObjectType::Slope;
                if(!hazard && !solid)continue;
                auto r=obj->getObjectRect();
                objects.push_back({r.origin.x,r.origin.x+r.size.width,r.origin.y,r.origin.y+r.size.height,hazard});
            }
        }
        m_fields->sensors.set(std::move(objects));
    }
    void toggleMode(){
        auto f=m_fields.self();
        if(f->armed)stopTraining("Stopped");
        f->training=(f->training+1)%4;
        refreshHud();
    }
    bool finishEpisode(bool success,float x){
        auto f=m_fields.self();
        dash::Score score{f->peak,f->tick,f->elapsed};
        return f->training==3?f->predict.finish(score,success,x):f->training==2?f->local.finish(score,success,x):f->training==1?f->neuro.finish(score,success):f->learner.finish(score,success);
    }

    bool init(GJGameLevel* level, bool useReplay, bool dontCreateObjects) {
        if(!PlayLayer::init(level,useReplay,dontCreateObjects))return false;
        activeLayer=this;
        if(!eligible() || useReplay)return true;
        auto f=m_fields.self();
        auto key=dash::hashLevel(level->m_levelString.c_str());
        f->sessions=dash::SessionStore(Mod::get()->getSaveDir(),fmt::format("level-{:016x}",key));
        auto slot=f->sessions.selected();dash::SessionData loaded;
        if(!loaded.load(f->sessions.paths(slot))){
            log::warn("Dash Learner: selected session could not be read; leaving its files unchanged");
            return true;
        }
        applySession(slot,std::move(loaded));
        auto screen=CCDirector::sharedDirector()->getWinSize();
        auto parent=m_uiLayer ? static_cast<CCNode*>(m_uiLayer):static_cast<CCNode*>(this);
        auto panel=CCLayerColor::create({13,15,18,205},panelWidth,panelHeight);
        panel->setPosition({screen.width-panelWidth-7.f,7.f});
        panel->setID("dash-learner-stats"_spr);
        parent->addChild(panel,1000);
        f->panel=panel;
        f->title=makeLabel("AI TRAINER",.31f,{8.f,panelHeight-5.f},{0.f,1.f});
        f->title->setColor({126,230,157});
        panel->addChild(f->title);
        char const* names[]={"Run / total","Deaths / wins","Progress / best","Time / last","Inputs sent","Sensor hazard","Action / mode","Reward / penalty"};
        for(std::size_t i=0;i<f->values.size();++i){
            float y=panelHeight-17.f-static_cast<float>(i)*10.3f;
            auto keyLabel=makeLabel(names[i],.24f,{8.f,y},{0.f,1.f});
            keyLabel->setColor({184,191,201});panel->addChild(keyLabel);
            f->values[i]=makeLabel("-",.24f,{panelWidth-8.f,y},{1.f,1.f});
            panel->addChild(f->values[i]);
        }
        panel->setVisible(false);
        f->ready=true;refreshHud();return true;
    }

    void sendButton(bool down) {
        auto f=m_fields.self();
        if(f->held==down)return;
        if(!m_player1){f->held=false;return;}
        if(down){
            if(m_player1->m_isDead)return;
            // Direct native player command, avoiding the game-layer P1/P2 routing
            // and the queued-input path that could discard render-frame commands.
            m_player1->pushButton(PlayerButton::Jump);
            f->held=true;++f->pulses;
        }else{
            m_player1->releaseButton(PlayerButton::Jump);
            f->held=false;
        }
    }

    bool persist() {
        auto f=m_fields.self();bool ok=true;
        if(!f->savePath.empty() && !f->learner.save(f->savePath)){
            log::warn("Dash Learner: could not save brain");ok=false;
        }
        if(!f->neuroPath.empty() && !f->neuro.save(f->neuroPath)){
            log::warn("Dash Learner: could not save neuro brain");ok=false;
        }
        if(!f->localPath.empty() && !f->local.save(f->localPath)){log::warn("Dash Learner: could not save V2 brain");ok=false;}
        if(!f->predictPath.empty() && !f->predict.save(f->predictPath)){log::warn("Dash Learner: could not save V3 brain");ok=false;}
        return ok;
    }

    void stopTraining(std::string message) {
        auto f=m_fields.self();
        f->armed=false;abortEpisode();sendButton(false);
        f->message=std::move(message);persist();refreshHud();
    }

    bool armTraining() {
        auto f=m_fields.self();
        if(!canTrain())return false;
        f->armed=true;f->message="Restarting";f->pulses=0;
        refreshHud();return true;
    }

    std::string pauseStats() {
        auto f=m_fields.self();
        return fmt::format("Mode: {}",trainingLabel());
    }

    void refreshHud() {
        auto f=m_fields.self();
        if(!f->panel)return;
        f->panel->setVisible(f->armed && !m_isPaused);
        if(!f->armed)return;
        auto& l=f->learner;auto& n=f->neuro;auto& v=f->training==3?static_cast<dash::LocalLearner&>(f->predict):f->local;bool ex=f->training!=0;bool v2=f->training>=2;
        auto title=fmt::format("S{} | {} | {}",f->slot,trainingLabel(),f->message);
        f->title->setString(title.c_str());
        f->title->setScale(.29f);
        if(f->title->getContentSize().width*.29f>panelWidth-16.f)
            f->title->setScale((panelWidth-16.f)/f->title->getContentSize().width);
        auto best=v2?v.best:ex?n.best:l.best;auto last=v2?v.last:ex?n.last:l.last;
        auto distance=ex?(f->sense.hazardDistance>=299.f?std::string("Clear"):fmt::format("{:.0f}u",f->sense.hazardDistance)):std::string("-");
        std::array<std::string,8> rows={
            fmt::format("{} / {}",f->training==3?f->predictRun:v2?f->localRun:ex?f->neuroRun:f->timingRun,v2?v.attempts:ex?n.attempts:l.attempts),
            fmt::format("{} / {}",v2?v.deaths:ex?n.deaths:l.deaths,v2?v.wins:ex?n.wins:l.wins),
            fmt::format("{:.1f}% / {:.1f}%",f->peak,std::max(0.f,best.percent)),
            fmt::format("{:.2f}s / {:.2f}s",f->elapsed,last.seconds),
            fmt::format("{}",f->pulses),
            distance,
            fmt::format("{} / {}",f->training==3&&f->predict.planning?(f->held?"PLAN HOLD":"PLAN UP"):v2?dash::actionName(v.action):f->held?"HOLD":"UP",dash::modeName(playerMode())),
            v2?fmt::format("+{:.1f} / -{:.1f}",v.positive,v.negative):std::string("-")
        };
        for(std::size_t i=0;i<rows.size();++i){
            auto node=f->values[i];node->setString(rows[i].c_str());node->setScale(.24f);
            auto width=node->getContentSize().width*.24f;
            if(width>76.f)node->setScale(.24f*76.f/width);
        }
    }

    void resetLevel() {
        auto f=m_fields.self();
        if(f->ready){sendButton(false);abortEpisode();}
        PlayLayer::resetLevel();
        if(!f->ready)return;
        f->peak=0;f->elapsed=0;f->tick=0;f->pulses=0;
        if(f->armed && eligible()){
            f->origin=static_cast<dash::Tick>(m_gameState.m_currentProgress);
            if(f->training==3){indexSensors();f->predict.begin();++f->predictRun;f->sense={};}
            else if(f->training==2){indexSensors();f->local.begin();++f->localRun;f->sense={};}
            else if(f->training==1){indexSensors();f->neuro.begin();++f->neuroRun;f->sense={};}
            else {f->learner.begin();++f->timingRun;}
            f->message="TRAINING";
        }else if(f->armed){stopTraining("Unsupported mode");}
        refreshHud();
    }

    // Called immediately before the game's physics command-processing step.
    void drivePhysics(float dt) {
        auto f=m_fields.self();
        if(!f->ready || !f->armed || !running() || dt<=0 || m_isPaused)return;
        if(!eligible() || m_gameState.m_isDualMode){stopTraining("Unsupported mode");return;}
        if(!m_player1 || m_player1->m_isDead){sendButton(false);return;}
        f->tick=std::max<dash::Tick>(0,static_cast<dash::Tick>(m_gameState.m_currentProgress)-f->origin);
        f->elapsed=std::max(0.,static_cast<double>(m_attemptTime));
        f->peak=std::max(f->peak,static_cast<float>(getCurrentPercent()));
        if(f->training==3){
            auto mode=playerMode();auto p=m_player1->getPosition();
            f->sense=f->sensors.sample(p.x,p.y,static_cast<float>(m_player1->m_yVelocity),m_player1->m_playerSpeed,m_player1->m_isOnGround,m_player1->m_isUpsideDown,f->held,mode);
            sendButton(f->predict.drive(f->sensors,f->sense,p.x,p.y,m_player1->m_isOnGround,m_player1->m_isUpsideDown,f->held,f->tick,f->peak));
        }else if(f->training==2){
            auto mode=playerMode();auto p=m_player1->getPosition();
            if(mode!=f->local.current){sendButton(false);f->local.held=false;}
            if(f->local.sampleDue(f->tick,mode))
                f->sense=f->sensors.sample(p.x,p.y,static_cast<float>(m_player1->m_yVelocity),
                    m_player1->m_playerSpeed,m_player1->m_isOnGround,m_player1->m_isUpsideDown,f->held,mode);
            sendButton(f->local.decide(f->sense,p.x,f->tick,f->peak));
        }else if(f->training==1){
            auto mode=playerMode();
            if(mode!=f->neuro.current){
                sendButton(false);f->neuro.held=false;f->neuro.nextDecision=f->tick;
            }
            if(f->tick>=f->neuro.nextDecision){
                auto p=m_player1->getPosition();
                f->sense=f->sensors.sample(p.x,p.y,static_cast<float>(m_player1->m_yVelocity),
                    m_player1->m_playerSpeed,m_player1->m_isOnGround,m_player1->m_isUpsideDown,f->held,mode);
            }
            sendButton(f->neuro.decide(f->sense,f->tick));
        }else sendButton(f->learner.buttonAt(f->tick));
    }

    bool showVisuals(){return m_fields->visuals;}
    void toggleVisuals(){m_fields->visuals=!m_fields->visuals;updateVisuals();}
    void updateVisuals(){
        auto f=m_fields.self();
        if(!f->visuals||!f->armed||m_isPaused||!m_player1||f->training!=3){
            if(f->visualNode)f->visualNode->setVisible(false);
            return;
        }
        auto playerParent=m_player1->getParent();if(!playerParent)return;
        if(!f->visualNode){
            f->visualNode=CCDrawNode::create();f->visualNode->retain();
            for(auto& label:f->visualLabels){
                label=makeLabel("",.34f,{0,0},{.5f,0});f->visualNode->addChild(label);
            }
            f->brainLabel=makeLabel("",.31f,{0,0},{0,0});f->visualNode->addChild(f->brainLabel);
        }
        auto draw=f->visualNode;
        if(draw->getParent()!=playerParent){draw->removeFromParent();playerParent->addChild(draw,100);}
        draw->setVisible(true);draw->clear();
        for(auto label:f->visualLabels)label->setVisible(false);
        auto pos=m_player1->getPosition();auto& v=f->predict;
        ccColor4F red{1.f,.22f,.24f,.9f},blue{.18f,.55f,1.f,.9f},green{.2f,1.f,.45f,.95f};
        auto line=[&](float x,float y,float x2,float y2,ccColor4F c,float w=1.f){draw->drawSegment({x,y},{x2,y2},w,c);};
        unsigned i=0;
        for(auto const& r:v.visible){
            if(r.right<pos.x-60||r.left>pos.x+400||r.top<pos.y-130||r.bottom>pos.y+160)continue;
            auto c=r.hazard?red:blue;
            line(r.left,r.bottom,r.right,r.bottom,red);
            line(r.left,r.bottom,r.left,r.top,red);line(r.right,r.bottom,r.right,r.top,red);
            line(r.left,r.top,r.right,r.top,r.hazard?red:green,1.4f);
            if(!r.hazard){line(r.left+2,r.bottom,r.left+2,r.top,c,.6f);line(r.right-2,r.bottom,r.right-2,r.top,c,.6f);}
            if(i<f->visualLabels.size()){
                auto label=f->visualLabels[i++];label->setVisible(true);
                label->setPosition({(r.left+r.right)*.5f,r.top+4});
                label->setColor(r.hazard?ccColor3B{255,90,90}:ccColor3B{95,170,255});
                auto text=r.right<pos.x?fmt::format("{} CLEARED",r.hazard?"Hazard":"Solid"):fmt::format("{} {:.0f}u",r.hazard?"Hazard":"Solid",std::max(0.f,r.left-pos.x));
                label->setString(text.c_str());
            }
        }
        auto path=[&](std::vector<dash::PPoint> const& points,ccColor4F c){
            for(unsigned j=1;j<points.size();++j)line(points[j-1].x,points[j-1].y,points[j].x,points[j].y,c,1.3f);
            if(points.size()>1)draw->drawDot({points.back().x,points.back().y},2.6f,c);
        };
        if(v.prediction.valid){
            path(v.prediction.rejected,v.prediction.rejectedTicks>=110?ccColor4F{.4f,.7f,1.f,.45f}:ccColor4F{1.f,.3f,.25f,.55f});
            path(v.prediction.path,v.prediction.safeTicks>=110?green:ccColor4F{1.f,.76f,.2f,.95f});
        }
        f->brainLabel->setPosition({pos.x-25,pos.y+76});
        f->brainLabel->setString(fmt::format("{} | {} ticks | J {:.2f} G {:.2f} | jumps {} / missed {}",v.planning?(f->held?"HOLD":"WAIT"):"V2 fallback",v.prediction.safeTicks,v.physics.jump,v.physics.gravity,v.physics.takeoffs,v.physics.missed).c_str());
    }
    void postUpdate(float dt) {
        PlayLayer::postUpdate(dt);
        auto f=m_fields.self();if(!f->ready)return;
        f->hudDelay+=std::max(0.f,dt);
        if(f->hudDelay>=.10){f->hudDelay=0;refreshHud();updateVisuals();}
    }

    void destroyPlayer(PlayerObject* player, GameObject* object) {
        auto f=m_fields.self();
        bool candidate=f->ready && running() && player && player==m_player1 && !player->m_isDead;
        if(candidate){
            f->peak=std::max(f->peak,static_cast<float>(getCurrentPercent()));
            f->tick=std::max<dash::Tick>(0,static_cast<dash::Tick>(m_gameState.m_currentProgress)-f->origin);
            f->elapsed=std::max(0.,static_cast<double>(m_attemptTime));
        }
        auto trial=candidate?captureTrial(player,object,false):dash::Trial{};
        PlayLayer::destroyPlayer(player,object);
        if(candidate && player->m_isDead && running()){
            sendButton(false);
            bool improved=finishEpisode(false,trial.x);
            recordTrial(trial);
            f->message=improved?"NEW BEST":"RETRYING";
            persist();refreshHud();
        }
    }

    void levelComplete() {
        auto f=m_fields.self();
        if(f->ready && running()){
            f->peak=100;f->elapsed=std::max(0.,static_cast<double>(m_attemptTime));
            f->tick=std::max<dash::Tick>(0,static_cast<dash::Tick>(m_gameState.m_currentProgress)-f->origin);
            auto trial=captureTrial(m_player1,nullptr,true);
            sendButton(false);finishEpisode(true,trial.x);recordTrial(trial);
            f->armed=false;f->message="COMPLETE";persist();refreshHud();
        }
        PlayLayer::levelComplete();
    }

    void pauseGame(bool unfocused) {
        auto f=m_fields.self();
        if(f->ready){
            if(f->panel)f->panel->setVisible(false);
            if(f->visualNode)f->visualNode->setVisible(false);
            if(running()){
                sendButton(false);abortEpisode();f->message="RESTART TO TRAIN";persist();
            }
        }
        PlayLayer::pauseGame(unfocused);
    }

    void onQuit() {
        auto f=m_fields.self();
        if(f->ready){sendButton(false);abortEpisode();persist();f->ready=false;}
        if(f->visualNode)f->visualNode->removeFromParent();
        if(activeLayer==this)activeLayer=nullptr;
        PlayLayer::onQuit();
    }
};

class $modify(DashLearnerCommands, GJBaseGameLayer) {
    void processCommands(float dt,bool isHalfTick,bool isLastTick) {
        if(activeLayer && static_cast<GJBaseGameLayer*>(activeLayer)==this)
            static_cast<DashLearnerLayer*>(activeLayer)->drivePhysics(dt);
        GJBaseGameLayer::processCommands(dt,isHalfTick,isLastTick);
    }
};

class HistoryPopup : public geode::Popup {
    static constexpr std::size_t pageSize=40;
    static constexpr float W=340.f,H=250.f,L=43.f,R=322.f,B=93.f,T=201.f;
    std::vector<dash::Trial> data;
    std::size_t page=0,selected=0;
    bool fullScale=false;
    CCNode* chart=nullptr;
    CCDrawNode* selectionDraw=nullptr;
    CCLabelBMFont *rangeLabel=nullptr,*detail1=nullptr,*detail2=nullptr,*detail3=nullptr,*detail4=nullptr,*zoomLabel=nullptr;
    CCMenu* controls=nullptr;
    static ccColor4F color(dash::Outcome t){
        switch(t){
            case dash::Outcome::Hazard:return {1.f,.32f,.32f,1.f};
            case dash::Outcome::Solid:return {1.f,.72f,.24f,1.f};
            case dash::Outcome::Complete:return {.33f,.94f,.55f,1.f};
            default:return {.75f,.79f,.87f,1.f};
        }
    }
    void caption(CCNode* parent,std::string const& text,float x,float y,float scale=.26f,CCPoint anchor={.5f,.5f}){
        auto label=makeLabel(text.c_str(),scale,{x,y},anchor);
        parent->addChild(label);
    }
    CCLabelBMFont* button(char const* name,float x,float y,float width,SEL_MenuHandler handler){
        auto art=CCNode::create();art->setContentSize({width,20.f});
        auto bg=CCLayerColor::create({37,42,49,255},width,20.f);art->addChild(bg);
        auto label=makeLabel(name,.31f,{width/2.f,10.f},{.5f,.5f});art->addChild(label);
        auto btn=CCMenuItemSpriteExtra::create(art,this,handler);
        btn->setPosition({x,y});controls->addChild(btn);
        return label;
    }
    std::size_t pages()const{return std::max<std::size_t>(1,(data.size()+pageSize-1)/pageSize);}
    void detail(){
        if(data.empty()){detail1->setString("No recorded attempts yet.");detail2->setString("Train to record deaths and wins.");detail3->setString("Earlier versions did not log individual deaths.");if(detail4)detail4->setString("");return;}
        auto const& t=data[selected];
        auto id=t.objectId<0?std::string("-"):std::to_string(t.objectId);
        detail1->setString(fmt::format("#{} | {:.2f}% | {} | Object {}",t.attempt,t.percent,dash::outcomeName(t.outcome),id).c_str());
        auto c=color(t.outcome);detail1->setColor({static_cast<GLubyte>(c.r*255),static_cast<GLubyte>(c.g*255),static_cast<GLubyte>(c.b*255)});
        detail2->setString(fmt::format("{} | {} | {} | {} inputs | {:.2f}s",dash::modeName(t.mode),t.held?"HOLD":"RELEASE",t.grounded?"Ground":"Air",t.inputs,t.seconds).c_str());
        detail3->setString(fmt::format("X {:.0f} | Y {:.0f} | VY {:.2f} | Gravity {}",t.x,t.y,t.velocity,t.flipped?"Up":"Down").c_str());
        if(detail4)detail4->setString(fmt::format("Reward +{:.1f} | Penalty -{:.1f}",t.reward,t.penalty).c_str());
        for(auto label:{detail1,detail2,detail3}){
            auto width=label->getContentSize().width;
            float available=label==detail2?250.f:310.f;
            label->setScale(width>0?std::min(.30f,available/width):.30f);
        }
    }
    void redraw(){
        if(chart)chart->removeFromParent();
        chart=CCNode::create();m_mainLayer->addChild(chart,1);
        auto bg=CCLayerColor::create({16,20,25,255},R-L,T-B);
        bg->setPosition({L,B});chart->addChild(bg);
        auto lines=CCDrawNode::create();chart->addChild(lines,1);
        selectionDraw=CCDrawNode::create();chart->addChild(selectionDraw,2);
        auto menu=CCMenu::create();menu->setPosition({0,0});chart->addChild(menu,3);
        auto start=page*pageSize,end=std::min(data.size(),start+pageSize);
        float vmax=100.f;
        if(!fullScale&&start<end){
            float largest=0;
            for(auto i=start;i<end;++i)largest=std::max(largest,data[i].percent);
            vmax=std::clamp(std::ceil(largest/10.f)*10.f,10.f,100.f);
        }
        for(int i=0;i<=4;++i){
            auto y=B+(T-B)*i/4.f;
            lines->drawSegment({L,y},{R,y},.35f,{.25f,.30f,.35f,1.f});
            caption(chart,fmt::format("{:.1f}%",vmax*i/4.f),L-5.f,y,.23f,{1.f,.5f});
        }
        lines->drawSegment({L,B},{L,T},.55f,{.7f,.78f,.86f,1.f});
        lines->drawSegment({L,B},{R,B},.55f,{.7f,.78f,.86f,1.f});
        if(start<end){
            auto first=data[start].attempt,last=data[end-1].attempt;
            float span=static_cast<float>(last-first);
            auto pos=[&](dash::Trial const& t){return CCPoint{span>0?L+(R-L)*static_cast<float>(t.attempt-first)/span:(L+R)/2.f,B+(T-B)*t.percent/vmax};};
            caption(chart,std::to_string(first),span>0?L:(L+R)/2.f,B-8.f,.24f);
            if(last>first){caption(chart,std::to_string(last),R,B-8.f,.24f);if(last-first>2)caption(chart,std::to_string(first+(last-first)/2),(L+R)/2.f,B-8.f,.24f);}
            for(auto i=start;i<end;++i){
                auto at=pos(data[i]);auto c=color(data[i].outcome);
                if(i>start)lines->drawSegment(pos(data[i-1]),at,.5f,{.47f,.55f,.64f,.64f});
                if(i==selected){selectionDraw->drawDot(at,4.5f,{1.f,1.f,1.f,1.f});selectionDraw->drawDot(at,2.65f,c);}
                lines->drawDot(at,2.65f,c);
                // The visible point is also selectable; prev/next buttons handle tightly packed points.
                auto hit=CCNode::create();hit->setContentSize({9.f,9.f});
                auto item=CCMenuItemSpriteExtra::create(hit,this,menu_selector(HistoryPopup::onPoint));
                item->setPosition(at);item->setTag(static_cast<int>(i-start));menu->addChild(item);
            }
        }else caption(chart,"No training history yet", (L+R)/2.f,(B+T)/2.f,.35f);
        caption(chart,"Attempt number",(L+R)/2.f,B-19.f,.24f);
        rangeLabel->setString(fmt::format("Page {} / {} | {} recorded",page+1,pages(),data.size()).c_str());
        zoomLabel->setString(fullScale?"Full":"Auto");
        detail();
    }
    void onPoint(CCObject* sender){
        auto idx=page*pageSize+static_cast<std::size_t>(static_cast<CCNode*>(sender)->getTag());
        if(idx<data.size()){selected=idx;auto at=static_cast<CCNode*>(sender)->getPosition();
            selectionDraw->clear();selectionDraw->drawDot(at,4.5f,{1.f,1.f,1.f,1.f});
            selectionDraw->drawDot(at,2.65f,color(data[idx].outcome));detail();}
    }
    void onPrevPage(CCObject*){if(page>0){--page;selected=std::min(data.size()-1,(page+1)*pageSize-1);redraw();}}
    void onNextPage(CCObject*){if(page+1<pages()){++page;selected=std::min(data.size()-1,(page+1)*pageSize-1);redraw();}}
    void onPrev(CCObject*){if(!data.empty()&&selected>0){--selected;page=selected/pageSize;redraw();}}
    void onNext(CCObject*){if(!data.empty()&&selected+1<data.size()){++selected;page=selected/pageSize;redraw();}}
    void onZoom(CCObject*){fullScale=!fullScale;redraw();}
    bool init(std::vector<dash::Trial> const& trials,unsigned training,unsigned slot){
        if(!Popup::init(W,H))return false;
        setTitle(fmt::format("S{} - {} history",slot,training==3?"V3":training==2?"V2":training==1?"Neuro":"Timing"));
        data=trials;if(!data.empty()){selected=data.size()-1;page=selected/pageSize;}
        auto base=CCLayerColor::create({21,25,31,255},W-20.f,H-46.f);base->setPosition({10.f,10.f});m_mainLayer->addChild(base,0);
        auto add=[&](char const* txt,float x,float y,float scale){auto n=makeLabel(txt,scale,{x,y},{.5f,.5f});m_mainLayer->addChild(n,3);return n;};
        auto legend=[&](char const* txt,float x,dash::Outcome outcome){
            auto label=add(txt,x,214.f,.25f);auto c=color(outcome);
            label->setColor({static_cast<GLubyte>(c.r*255),static_cast<GLubyte>(c.g*255),static_cast<GLubyte>(c.b*255)});
        };
        legend("Hazard",53,dash::Outcome::Hazard);legend("Solid",124,dash::Outcome::Solid);
        legend("Other",195,dash::Outcome::Other);legend("Win",248,dash::Outcome::Complete);
        rangeLabel=add("",170.f,60.f,.26f);
        detail1=add("",170.f,46.f,.30f);detail2=add("",170.f,34.f,.28f);detail3=add("",170.f,22.f,.28f);if(training>=2)detail4=add("",170.f,12.f,.25f);
        controls=CCMenu::create();controls->setPosition({0,0});m_mainLayer->addChild(controls,4);
        button("<<",30.f,60.f,32.f,menu_selector(HistoryPopup::onPrevPage));
        button(">>",310.f,60.f,32.f,menu_selector(HistoryPopup::onNextPage));
        button("<",29.f,34.f,18.f,menu_selector(HistoryPopup::onPrev));
        button(">",311.f,34.f,18.f,menu_selector(HistoryPopup::onNext));
        zoomLabel=button("Auto",298.f,214.f,44.f,menu_selector(HistoryPopup::onZoom));
        redraw();return true;
    }
public:
    static HistoryPopup* create(std::vector<dash::Trial> const& trials,unsigned training,unsigned slot){
        auto p=new HistoryPopup;
        if(p->init(trials,training,slot)){p->autorelease();return p;}
        delete p;return nullptr;
    }
};

class SessionsPopup : public geode::Popup {
    std::array<CCLabelBMFont*,dash::sessionCount> names{},neuroStats{},timingStats{},localStats{},predictStats{};
    CCLabelBMFont* status=nullptr;
    std::function<void()> changed;
    DashLearnerLayer* layer(){return activeLayer?static_cast<DashLearnerLayer*>(activeLayer):nullptr;}
    static std::string stats(std::uint64_t attempts,float best){
        return fmt::format("{} | {}",attempts,best<0?std::string("-"):fmt::format("{:.1f}%",best));
    }
    void refresh(){
        auto l=layer();if(!l||!l->canTrain())return;
        for(unsigned i=0;i<dash::sessionCount;++i){
            auto s=l->summary(i+1);bool active=s.slot==l->currentSlot();
            auto name=fmt::format("S{} {}",s.slot,active?"ACTIVE":s.slot==1?"Original":(!s.timingAttempts&&!s.neuroAttempts&&!s.localAttempts&&!s.predictAttempts?"Empty":"Saved"));
            if(!s.valid)name=fmt::format("S{} ERROR",s.slot);
            names[i]->setString(name.c_str());
            names[i]->setColor(active?ccColor3B{125,245,142}:s.valid?ccColor3B{240,240,240}:ccColor3B{255,110,110});
            neuroStats[i]->setString(s.valid?stats(s.neuroAttempts,s.neuroBest).c_str():"Cannot read");
            timingStats[i]->setString(s.valid?stats(s.timingAttempts,s.timingBest).c_str():"Cannot read");
            localStats[i]->setString(s.valid?stats(s.localAttempts,s.localBest).c_str():"Error");
            predictStats[i]->setString(s.valid?stats(s.predictAttempts,s.predictBest).c_str():"Error");
            for(auto n:{neuroStats[i],timingStats[i],localStats[i],predictStats[i]}){
                auto w=n->getContentSize().width;n->setScale(w>0?std::min(.25f,62.f/w):.28f);
            }
        }
    }
    void onSelect(CCObject* sender){
        auto l=layer();if(!l||!l->canTrain())return;
        auto slot=static_cast<unsigned>(static_cast<CCNode*>(sender)->getTag());
        if(slot==l->currentSlot())return;
        if(l->switchSession(slot)){
            status->setString("Loaded. Press AI in pause menu to train.");
            status->setColor({125,245,142});
        }else{
            status->setString("Could not switch - current save kept.");
            status->setColor({255,132,132});
        }
        if(changed&&!l->isArmed())changed();
        refresh();
    }
    bool init(std::function<void()> onChanged){
        if(!Popup::init(400.f,242.f))return false;
        changed=std::move(onChanged);setTitle("Saved training sessions");
        auto panel=CCLayerColor::create({21,25,31,255},380.f,195.f);
        panel->setPosition({10.f,10.f});m_mainLayer->addChild(panel);
        auto header=[&](char const* text,float x){auto n=makeLabel(text,.28f,{x,197.f},{.5f,.5f});m_mainLayer->addChild(n,1);};
        header("Session",52.f);header("V3",130.f);header("V2",205.f);header("Neuro",275.f);header("Timing",345.f);
        auto menu=CCMenu::create();menu->setPosition({0.f,0.f});m_mainLayer->addChild(menu,2);
        for(unsigned i=0;i<dash::sessionCount;++i){
            auto art=CCNode::create();art->setContentSize({369.f,24.f});
            auto row=CCLayerColor::create({37,42,49,255},369.f,24.f);art->addChild(row);
            names[i]=makeLabel("",.26f,{8.f,12.f},{0.f,.5f});art->addChild(names[i]);
            predictStats[i]=makeLabel("",.25f,{114.5f,12.f},{.5f,.5f});art->addChild(predictStats[i]);
            localStats[i]=makeLabel("",.25f,{189.5f,12.f},{.5f,.5f});art->addChild(localStats[i]);
            neuroStats[i]=makeLabel("",.25f,{259.5f,12.f},{.5f,.5f});art->addChild(neuroStats[i]);
            timingStats[i]=makeLabel("",.25f,{329.5f,12.f},{.5f,.5f});art->addChild(timingStats[i]);
            auto item=CCMenuItemSpriteExtra::create(art,this,menu_selector(SessionsPopup::onSelect));
            item->setPosition({200.f,180.f-i*25.f});item->setTag(static_cast<int>(i+1));menu->addChild(item);
        }
        status=makeLabel("Select a slot to switch. Existing saves stay intact.",.25f,{200.f,23.f},{.5f,.5f});
        m_mainLayer->addChild(status,3);refresh();return true;
    }
public:
    static SessionsPopup* create(std::function<void()> onChanged){
        auto p=new SessionsPopup;
        if(p->init(std::move(onChanged))){p->autorelease();return p;}
        delete p;return nullptr;
    }
};

class $modify(DashLearnerPause, PauseLayer) {
    struct Fields {
        CCLabelBMFont* aiText=nullptr;
        CCLabelBMFont* modeText=nullptr;
        CCLabelBMFont* graphText=nullptr;
        CCLabelBMFont* sessionText=nullptr;
        CCLabelBMFont* visualText=nullptr;
    };

    CCMenuItemSpriteExtra* roundButton(char const* text, CCLabelBMFont*& label, SEL_MenuHandler callback, bool active){
        auto art=CCNode::create();art->setContentSize({32.f,32.f});
        auto circle=CCDrawNode::create();
        circle->drawDot({16.f,16.f},16.f,{.95f,.96f,.98f,1.f});
        circle->drawDot({16.f,16.f},14.2f,{.06f,.08f,.1f,1.f});
        circle->drawDot({16.f,16.f},11.9f,{.16f,.20f,.24f,1.f});
        art->addChild(circle);
        label=makeLabel(text,.44f,{16.f,16.f},{.5f,.5f});
        label->setColor(active?ccColor3B{125,245,142}:ccColor3B{240,240,240});
        art->addChild(label);
        return CCMenuItemSpriteExtra::create(art,this,callback);
    }

    void customSetup() {
        PauseLayer::customSetup();
        auto f=m_fields.self();
        auto layer=activeLayer ? static_cast<DashLearnerLayer*>(activeLayer):nullptr;
        bool armed=layer && layer->canTrain() && layer->isArmed();
        bool ex=!layer || layer->trainingMode()!=0;
        auto button=roundButton("AI",f->aiText,menu_selector(DashLearnerPause::onAI),armed);
        button->setID("dash-learner-button"_spr);
        auto mode=roundButton(layer?layer->modeButton():"V3",f->modeText,menu_selector(DashLearnerPause::onMode),ex);
        mode->setID("dash-learner-mode"_spr);
        auto graph=roundButton("G",f->graphText,menu_selector(DashLearnerPause::onGraph),false);
        graph->setID("dash-learner-graph"_spr);
        auto sessions=roundButton("S",f->sessionText,menu_selector(DashLearnerPause::onSessions),false);
        sessions->setID("dash-learner-sessions"_spr);
        auto visual=roundButton("V",f->visualText,menu_selector(DashLearnerPause::onVisual),layer&&layer->showVisuals());
        visual->setID("dash-learner-visuals"_spr);
        auto menu=dynamic_cast<CCMenu*>(this->getChildByID("right-button-menu"));
        if(menu && menu->getLayout()){
            menu->addChild(button);menu->addChild(mode);menu->addChild(graph);menu->addChild(sessions);menu->addChild(visual);menu->updateLayout();
        }else{
            auto screen=CCDirector::sharedDirector()->getWinSize();
            auto fallback=CCMenu::create();
            fallback->setPosition({screen.width-26.f,screen.height-110.f});
            fallback->addChild(button);mode->setPosition({0.f,-36.f});fallback->addChild(mode);graph->setPosition({0.f,-72.f});fallback->addChild(graph);sessions->setPosition({0.f,-108.f});fallback->addChild(sessions);visual->setPosition({0.f,-144.f});fallback->addChild(visual);
            this->addChild(fallback,100);
        }
    }

    void onVisual(CCObject*) {
        auto layer=activeLayer?static_cast<DashLearnerLayer*>(activeLayer):nullptr;
        if(!layer||!layer->canTrain())return;
        layer->toggleVisuals();
        m_fields->visualText->setColor(layer->showVisuals()?ccColor3B{125,245,142}:ccColor3B{240,240,240});
    }
    void onSessions(CCObject*) {
        auto layer=activeLayer?static_cast<DashLearnerLayer*>(activeLayer):nullptr;
        if(!layer||!layer->canTrain()){
            FLAlertLayer::create("Dash Learner","Open a local classic level with a readable save.","OK")->show();return;
        }
        if(auto popup=SessionsPopup::create([this]{
            auto f=m_fields.self();if(f->aiText)f->aiText->setColor({240,240,240});
        }))popup->show();
    }
    void onGraph(CCObject*) {
        auto layer=activeLayer ? static_cast<DashLearnerLayer*>(activeLayer):nullptr;
        if(!layer||!layer->canTrain()){
            FLAlertLayer::create("Dash Learner","Open a local classic level to view its training history.","OK")->show();return;
        }
        if(auto popup=HistoryPopup::create(layer->history().trials,layer->trainingMode(),layer->currentSlot()))popup->show();
    }
    void onMode(CCObject*) {
        auto f=m_fields.self();
        auto layer=activeLayer ? static_cast<DashLearnerLayer*>(activeLayer):nullptr;
        if(!layer || !layer->canTrain())return;
        layer->toggleMode();bool ex=layer->trainingMode()!=0;
        if(f->modeText){f->modeText->setString(layer->modeButton());f->modeText->setColor(ex?ccColor3B{125,245,142}:ccColor3B{240,240,240});}
        if(f->aiText)f->aiText->setColor({240,240,240});
    }

    void onAI(CCObject* sender) {
        auto f=m_fields.self();
        auto layer=activeLayer ? static_cast<DashLearnerLayer*>(activeLayer):nullptr;
        if(!layer || !layer->canTrain()){
            FLAlertLayer::create("Dash Learner","Open a local editor classic level in normal mode to train.","OK")->show();
            return;
        }
        if(layer->isArmed()){
            layer->stopTraining("Stopped");
            if(f->aiText)f->aiText->setColor({240,240,240});
            return;
        }
        if(layer->armTraining()){
            // Same native action as the pause-menu restart button. No extra click required.
            this->onRestart(sender);
        }
    }
};
