#include <Geode/Geode.hpp>
#include <Geode/modify/PlayLayer.hpp>
#include <Geode/modify/PauseLayer.hpp>
#include <Geode/modify/GJBaseGameLayer.hpp>
#include <Geode/modify/PlayerObject.hpp>
#include <Geode/binding/GJGameLevel.hpp>
#include <Geode/binding/PlayerObject.hpp>
#include <Geode/binding/GameObject.hpp>
#include <Geode/binding/OBB2D.hpp>
#include <Geode/binding/LevelSettingsObject.hpp>
#include <Geode/binding/UILayer.hpp>
#include <Geode/ui/GeodeUI.hpp>
#include <array>
#include <functional>
#include "Learner.hpp"
#include "Neuro.hpp"
#include "History.hpp"
#include "Sessions.hpp"
#include "DecisionTrace.hpp"
#include "NoclipGuard.hpp"
#include "TrainingControl.hpp"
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

    // Fixed-size controls: GD's default press animation grows the entire sprite.
    // That is particularly disruptive for wide clickable rows and chart points.
    CCMenuItemSpriteExtra* fixedButton(CCNode* art,CCObject* target,SEL_MenuHandler callback){
        auto item=CCMenuItemSpriteExtra::create(art,target,callback);
        item->m_scaleMultiplier=1.f;
        item->m_animationEnabled=false;
        return item;
    }
    CCLayerColor* uiRect(CCNode* parent,ccColor4B color,float x,float y,float w,float h){
        auto rect=CCLayerColor::create(color,w,h);rect->setPosition({x,y});parent->addChild(rect);return rect;
    }
    void uiFrame(CCNode* parent,float w,float h){
        auto frame=CCNode::create();frame->setContentSize({w,h});parent->addChild(frame,-1);
        uiRect(frame,{8,12,17,255},0,0,w,h);
        uiRect(frame,{91,113,133,255},2,2,w-4,h-4);
        uiRect(frame,{17,24,32,255},4,4,w-8,h-8);
        uiRect(frame,{33,47,60,255},5,h-34,w-10,29);
        uiRect(frame,{95,179,170,255},5,h-35,w-10,1);
    }
    void fitLabel(CCLabelBMFont* label,float width,float scale){
        auto w=label->getContentSize().width;label->setScale(w>0?std::min(scale,width/w):scale);
    }
    CCNode* uiButtonArt(float w,float h,bool danger=false){
        auto art=CCNode::create();art->setContentSize({w,h});
        uiRect(art,{9,13,19,255},0,0,w,h);
        uiRect(art,danger?ccColor4B{146,73,81,255}:ccColor4B{63,79,96,255},1,1,w-2,h-2);
        uiRect(art,danger?ccColor4B{72,35,43,255}:ccColor4B{31,43,55,255},2,2,w-4,h-4);
        // Subtle diagonal striping, clipped mathematically to the inner face.
        auto stripes=CCDrawNode::create();
        for(float x=-h+4;x<w-2;x+=8){
            float a=std::max(0.f,2.f-x),b=std::min(h-4.f,w-2.f-x);
            if(b>a)stripes->drawSegment({x+a,2+a},{x+b,2+b},.25f,{.74f,.82f,.92f,.075f});
        }
        art->addChild(stripes);
        return art;
    }
}

class $modify(DashLearnerLayer, PlayLayer) {
    struct Fields {
        dash::Learner learner;
        dash::NeuroLearner neuro;
        dash::LocalLearner local;
        dash::PredictLearner predict;
        dash::HybroLearner hybro;
        dash::PredictLearner& planner(){return training==4?static_cast<dash::PredictLearner&>(hybro):predict;}
        std::uint64_t& plannerRun(){return training==4?hybroRun:predictRun;}
        dash::SensorMap sensors;
        dash::Sense sense;
        dash::DecisionTrace decisions;dash::NoclipGuard noclip;dash::PhysicsClock clock;dash::AutoPractice autoPractice;
        bool commandCovered=false,autoSwitching=false,autoQueued=false;unsigned uncovered=0;float lastDriveX=0,lastDriveY=0;
        bool liveDecision=false;
        CCLabelBMFont* liveText=nullptr;
        dash::History neuroHistory, timingHistory, localHistory, predictHistory,hybroHistory;
        dash::SessionStore sessions;
        unsigned slot=1;
        std::uint64_t neuroRun=0,timingRun=0,localRun=0,predictRun=0,hybroRun=0;
        unsigned training=3; // 0 Timing, 1 Neuro V1, 2 Local reward V2, 3 Predictive V3, 4 Hybro; legacy 0/2 hidden
        bool armed=false, ready=false, held=false,dualHeld=false,resolvingDeath=false,deathRecorded=false;
        PlayerObject* dualTarget=nullptr;
        dash::Tick origin=0, tick=0;
        double elapsed=0, hudDelay=0;
        float peak=0,startPercent=0;
        double startTime=0;
        unsigned runKind=0;
        bool needSegment=false,pausedByHook=false;
        float practiceReached=0,practiceBankX=0,safeProgress=0,lastProgress=0;
        std::uint64_t pulses=0;
        CCLayerColor* panel=nullptr;
        CCLabelBMFont* title=nullptr;
        std::array<CCLabelBMFont*,8> values{};
        std::filesystem::path savePath, neuroPath, localPath,predictPath,hybroPath;
        bool visuals=false, teaching=false,manualHeld=false,demonstrating=false;
        float teachReached=0;
        struct VisualSnapshot {
            bool valid=false,planning=false,held=false,manual=false,demo=false;
            CCPoint pos{},pos2{};
            bool dual=false;dash::Mode mode2=dash::Mode::Cube;dash::Prediction second;
            dash::Prediction prediction;
            dash::PhysicsEstimate physics;
            dash::Mode mode=dash::Mode::Cube;
            std::vector<dash::Rect> rects;
            std::vector<dash::Example> memories;
        } snapshot;
        bool frozenVisual=false;
        CCNode* visualNode=nullptr;
        std::vector<CCLayerColor*> visualLines;
        std::array<CCLabelBMFont*,12> visualLabels{};
        CCLabelBMFont* brainLabel=nullptr;
        ~Fields(){if(visualNode)visualNode->release();}
        std::string message="Idle";
    };

    bool eligible() {
        return m_level && m_level->m_levelType == GJLevelType::Editor &&
            m_levelSettings && !m_levelSettings->m_platformerMode &&
            !m_levelSettings->m_twoPlayerMode;
    }
    unsigned runKind(){return m_fields->noclip.invalid()?3u:m_isPracticeMode?1u:m_startPosObject?2u:0u;}
    bool partialMode(){return runKind()!=0;}
    bool autoPracticeEnabled(){return m_fields->autoPractice.enabled;}
    bool toggleAutoPractice(){auto f=m_fields.self();bool enabled=!f->autoPractice.enabled;f->autoPractice.reset();f->autoPractice.enabled=enabled;return enabled;}
    bool noclipLearning(){return m_fields->noclip.manual;}
    bool toggleNoclipLearning(){auto f=m_fields.self();if(f->teaching)stopTeaching();if(f->armed)stopTraining("Noclip mode changed");f->noclip.manual=!f->noclip.manual;f->noclip.reset();if(f->noclip.manual&&f->training<3)f->training=3;refreshHud();return f->noclip.manual;}
    float runProgress(){auto f=m_fields.self();return f->runKind==3?f->safeProgress:std::max(0.f,f->peak-f->startPercent);}
    bool isArmed(){return m_fields->armed;}
    bool canTrain(){return m_fields->ready && eligible();}
    unsigned trainingMode(){return m_fields->training;}
    char const* trainingLabel(){switch(trainingMode()){case 0:return "Timing";case 1:return "Neuro";case 2:return "V2";case 4:return "Hybro";default:return "V3";}}
    char const* modeButton(){switch(trainingMode()){case 0:return "T";case 1:return "Neuro";case 2:return "V2";case 4:return "Hybro";default:return "V3";}}
    unsigned currentSlot(){return m_fields->slot;}
    dash::SessionSummary summary(unsigned slot){
        auto f=m_fields.self();
        if(slot==f->slot)return {slot,true,f->learner.attempts,f->neuro.attempts,f->learner.best.percent,f->neuro.best.percent,f->local.attempts,f->local.best.percent,f->predict.attempts,f->predict.best.percent,f->hybro.attempts,f->hybro.best.percent};
        return dash::sessionSummary(f->sessions,slot);
    }
    void applySession(unsigned slot,dash::SessionData&& loaded){
        auto f=m_fields.self();auto paths=f->sessions.paths(slot);
        f->autoPractice.reset();f->decisions.clear();f->snapshot={};f->frozenVisual=false;f->slot=slot;f->savePath=paths.timing;f->neuroPath=paths.neuro;f->localPath=paths.local;f->predictPath=paths.predict;f->hybroPath=paths.hybro;
        f->learner=std::move(loaded.timing);f->neuro=std::move(loaded.neuro);f->local=std::move(loaded.local);f->predict=std::move(loaded.predict);f->hybro=std::move(loaded.hybro);
        f->local.importKnowledge(paths.local);f->predict.importKnowledge(paths.predict);f->hybro.importKnowledge(paths.hybro);
        f->timingHistory=std::move(loaded.timingHistory);f->neuroHistory=std::move(loaded.neuroHistory);f->localHistory=std::move(loaded.localHistory);f->predictHistory=std::move(loaded.predictHistory);f->hybroHistory=std::move(loaded.hybroHistory);
        f->timingRun=0;f->neuroRun=0;f->localRun=0;f->predictRun=0;f->hybroRun=0;f->peak=0;f->elapsed=0;f->tick=0;f->pulses=0;f->sense={};
    }
    bool switchSession(unsigned slot){
        auto f=m_fields.self();
        if(!canTrain()||slot<1||slot>dash::sessionCount)return false;
        if(slot==f->slot)return true;
        // Load target before changing current paths; never overwrite a malformed save.
        dash::SessionData loaded;
        if(!loaded.load(f->sessions.paths(slot)))return false;
        if(f->teaching)stopTeaching();
        f->armed=false;abortEpisode();sendButton(false);f->message="Stopped";
        if(!persist()||!f->sessions.select(slot)){refreshHud();return false;}
        applySession(slot,std::move(loaded));f->message="Loaded";refreshHud();return true;
    }
    bool clearSelected(int mode,bool global=false){
        auto f=m_fields.self();if(!canTrain())return false;
        if(f->teaching)stopTeaching();
        f->armed=false;abortEpisode();sendButton(false);
        if(!persist()){refreshHud();return false;}
        if(!(global?f->sessions.clearAcrossLevels(f->slot):f->sessions.clear(f->slot,mode))){refreshHud();return false;}
        // In-memory state must also be reset, or the next save would resurrect it.
        auto paths=f->sessions.paths(f->slot);
        dash::SessionData loaded;
        if(!loaded.load(paths)){
            // Preserve the unaffected models. The selected cleared model(s)
            // still need a blank in-memory instance and fresh history path.
            if(mode<0||mode==0){f->learner=dash::Learner{};f->timingHistory.load(paths.timingHistory);f->timingRun=0;}
            if(mode<0||mode==1){f->neuro=dash::NeuroLearner{};f->neuroHistory.load(paths.neuroHistory);f->neuroRun=0;}
            if(mode<0||mode==2){f->local=dash::LocalLearner{};f->localHistory.load(paths.localHistory);f->localRun=0;}
            if(mode<0||mode==3){f->predict=dash::PredictLearner{};f->predictHistory.load(paths.predictHistory);f->predictRun=0;}
            if(mode<0||mode==4){f->hybro=dash::HybroLearner{};f->hybroHistory.load(paths.hybroHistory);f->hybroRun=0;}
        }else applySession(f->slot,std::move(loaded));
        f->snapshot={};f->frozenVisual=false;f->demonstrating=false;
        f->message="CLEARED";refreshHud();updateVisuals();return true;
    }
    dash::History& history(){auto f=m_fields.self();return f->training==4?f->hybroHistory:f->training==3?f->predictHistory:f->training==2?f->localHistory:f->training==1?f->neuroHistory:f->timingHistory;}
    dash::Trial captureTrial(PlayerObject* player, GameObject* object, bool complete){
        auto f=m_fields.self();dash::Trial t;
        t.attempt=f->training>=3?f->planner().attempts:f->training==2?f->local.attempts:f->training==1?f->neuro.attempts:f->learner.attempts;
        t.percent=std::clamp(f->peak,0.f,100.f);t.runKind=f->runKind;t.startPercent=f->startPercent;t.seconds=f->elapsed;
        t.mode=playerMode(player);t.dual=sharedDual();t.player=player==m_player2?2:1;t.held=f->held;t.inputs=f->pulses;
        t.hazard=f->training!=0?f->sense.hazardDistance:300.f;
        if(t.dual&&player==m_player2&&f->training!=0)t.hazard=sample(body(player),f->held).hazardDistance;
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
        if(trainingMode()>=3){trial.reward=m_fields->planner().positive;trial.penalty=m_fields->planner().negative;}
        if(trainingMode()==2){trial.reward=m_fields->local.positive;trial.penalty=m_fields->local.negative;}
        if(!history().append(trial))log::warn("Dash Learner: could not append trial history");
    }
    bool running(){auto f=m_fields.self();return f->training>=3?f->planner().running:f->training==2?f->local.running:f->training==1?f->neuro.running:f->learner.running;}
    void abortEpisode(){auto f=m_fields.self();bankPractice(false);f->decisions.segment();f->learner.abort();f->neuro.abort();f->local.abort();f->predict.abort();f->hybro.abort();}
    bool trainingPaused(){return m_fields->pausedByHook||m_isPaused;}
    void trainingResumed(){auto f=m_fields.self();f->pausedByHook=false;f->frozenVisual=false;refreshHud();}
    bool sharedDual(){return m_gameState.m_isDualMode&&m_player1&&m_player2&&m_levelSettings&&!m_levelSettings->m_twoPlayerMode;}
    dash::Mode playerMode(){return playerMode(m_player1);}
    dash::Mode playerMode(PlayerObject* p) {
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
                auto interactive=dash::interactionFor(obj->m_objectID);
                if(!hazard&&!solid&&interactive==dash::Interactive::None)continue;
                auto r=obj->getObjectRect();
                dash::Rect shape{r.origin.x,r.origin.x+r.size.width,r.origin.y,r.origin.y+r.size.height,hazard};
                shape.interactive=interactive;shape.objectId=obj->m_objectID;shape.identity=i+1;
                if(shape.isInteractive()){
                    shape.hazard=false;
                    shape.nativeInactive=obj->m_isNoTouch;shape.inactive=shape.nativeInactive;
                    if(r.size.width<=.01f||r.size.height<=.01f){
                        auto c=obj->getRealPosition();shape.left=c.x-12;shape.right=c.x+12;shape.bottom=c.y-12;shape.top=c.y+12;
                    }
                    // Orb activation outline is the native object's rect, not its decoration.
                    if(m_fields->training>=3&&m_fields->planner().world.fake(shape))shape.inactive=true;
                    objects.push_back(shape);continue;
                }
                if(t==GameObjectType::Slope&&r.size.width>.01f){
                    shape.slope=true;shape.floorSlope=!obj->slopeFloorTop();
                    // Probe inside the native collision rectangle (exact edge
                    // samples may land outside a rotated slope's domain).
                    float inset=r.size.width*.05f;
                    float l=static_cast<float>(obj->slopeYPos(shape.left+inset));
                    float rr=static_cast<float>(obj->slopeYPos(shape.right-inset));
                    float gradient=(rr-l)/.90f;
                    shape.leftY=std::clamp(l-.05f*gradient,shape.bottom,shape.top);
                    shape.rightY=std::clamp(rr+.05f*gradient,shape.bottom,shape.top);
                    if(!std::isfinite(shape.leftY)||!std::isfinite(shape.rightY)||std::abs(shape.leftY-shape.rightY)<r.size.height*.5f){
                        // Native floor and wall orientation identify which
                        // corner is filled even if edge queries are degenerate.
                        bool wallLeft=obj->slopeWallLeft();
                        bool rises=shape.floorSlope!=wallLeft;
                        shape.leftY=rises?shape.bottom:shape.top;
                        shape.rightY=rises?shape.top:shape.bottom;
                    }
                }
                if(!shape.slope){
                    if(hazard&&obj->m_objectRadius>0.f){
                        float radius=static_cast<float>(obj->getObjectRadius());auto center=obj->getRealPosition();
                        if(std::isfinite(radius)&&radius>.01f&&std::isfinite(center.x)&&std::isfinite(center.y))
                            shape.circle(center.x,center.y,radius);
                    }else if(std::abs(std::remainder(obj->getRotation(),90.f))>.1f){
                        if(auto box=obj->getOrientedBox()){
                            std::array<dash::ShapePoint,4> points{};bool valid=true;
                            for(unsigned c=0;c<4;++c){auto q=box->m_corners[c];points[c]={q.x,q.y};valid=valid&&std::isfinite(q.x)&&std::isfinite(q.y);}
                            if(valid)shape.polygon(points);
                        }
                    }
                }
                objects.push_back(shape);
            }
        }
        m_fields->sensors.set(std::move(objects));
    }
    void toggleMode(){
        auto f=m_fields.self();
        if(f->teaching)stopTeaching();
        if(f->armed)stopTraining("Stopped");
        f->training=f->training==1?3:f->training==3?4:1;f->decisions.clear();f->snapshot={};f->frozenVisual=false;
        refreshHud();
    }
    bool finishEpisode(bool success,float x){
        auto f=m_fields.self();
        dash::Score score{runProgress(),f->tick,f->elapsed};
        if(success&&f->runKind==3&&f->training>=3){if(f->training==4)f->hybro.abort();else f->predict.abort();return false;}
        return f->training==4?f->hybro.finish(score,success,x):f->training==3?f->predict.finish(score,success,x):f->training==2?f->local.finish(score,success,x):f->training==1?f->neuro.finish(score,success):f->learner.finish(score,success);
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
        uiRect(panel,{43,59,74,255},0,panelHeight-1,panelWidth,1);
        uiRect(panel,{30,43,55,240},2,panelHeight-18,panelWidth-4,16);
        parent->addChild(panel,1000);
        f->panel=panel;
        f->title=makeLabel("AI TRAINER",.31f,{8.f,panelHeight-5.f},{0.f,1.f});
        f->title->setColor({126,230,157});
        panel->addChild(f->title);
        char const* names[]={"Run / total","Deaths / wins","Progress / best","Time / last","Inputs sent","Obstacle","Action / mode","Reward / penalty"};
        for(std::size_t i=0;i<f->values.size();++i){
            float y=panelHeight-22.f-static_cast<float>(i)*10.3f;
            auto keyLabel=makeLabel(names[i],.24f,{8.f,y},{0.f,1.f});
            keyLabel->setColor({184,191,201});panel->addChild(keyLabel);
            f->values[i]=makeLabel("-",.24f,{panelWidth-8.f,y},{1.f,1.f});
            panel->addChild(f->values[i]);
        }
        f->liveText=makeLabel("",.27f,{9.f,12.f},{0.f,0.f});f->liveText->setColor({130,235,176});parent->addChild(f->liveText,1001);f->liveText->setVisible(false);
        panel->setVisible(false);
        f->ready=true;refreshHud();return true;
    }

    void sendButton(bool down) {
        auto f=m_fields.self();
        PlayerObject* second=sharedDual()?m_player2:nullptr;
        if(f->dualTarget!=second){
            if(f->dualHeld&&f->dualTarget&&f->dualTarget==m_player2)m_player2->releaseButton(PlayerButton::Jump);
            f->dualHeld=false;f->dualTarget=second;
        }
        if(!m_player1){f->held=false;return;}
        if(m_player1->m_isDead||(second&&second->m_isDead))down=false;
        auto edgeMode=[](dash::Mode m){return m==dash::Mode::Ball||m==dash::Mode::Ufo||m==dash::Mode::Spider||m==dash::Mode::Swing;};
        if(f->held!=down||(!down&&m_player1->buttonDown(PlayerButton::Jump))||(down&&!edgeMode(playerMode(m_player1))&&!m_player1->buttonDown(PlayerButton::Jump))){
            if(down){m_player1->pushButton(PlayerButton::Jump);++f->pulses;}
            else m_player1->releaseButton(PlayerButton::Jump);
            f->held=down;
        }
        if(second&&(f->dualHeld!=down||(!down&&second->buttonDown(PlayerButton::Jump))||(down&&!edgeMode(playerMode(second))&&!second->buttonDown(PlayerButton::Jump)))){
            if(down)second->pushButton(PlayerButton::Jump);
            else second->releaseButton(PlayerButton::Jump);
            f->dualHeld=down;
        }
    }

    bool persist() {
        auto f=m_fields.self();bool ok=true;
        if(!f->neuroPath.empty() && !f->neuro.save(f->neuroPath)){
            log::warn("Dash Learner: could not save neuro brain");ok=false;
        }
        if(!f->predictPath.empty() && !f->predict.save(f->predictPath)){log::warn("Dash Learner: could not save V3 brain");ok=false;}
        if(!f->hybroPath.empty()&&!f->hybro.save(f->hybroPath)){log::warn("Dash Learner: could not save Hybro brain");ok=false;}
        return ok;
    }

    void stopTraining(std::string message) {
        auto f=m_fields.self();f->autoPractice.reset();
        f->armed=false;abortEpisode();sendButton(false);
        f->message=std::move(message);persist();refreshHud();
    }

    bool armTraining() {
        auto f=m_fields.self();
        if(!canTrain())return false;
        if(f->teaching)stopTeaching();
        if(!m_isPracticeMode&&f->autoPractice.owned)f->autoPractice.reset();
        f->armed=true;f->needSegment=partialMode();f->message="Restarting";f->pulses=0;
        refreshHud();return true;
    }

    std::string pauseStats() {
        auto f=m_fields.self();
        return fmt::format("Mode: {}",trainingLabel());
    }

    void refreshHud() {
        auto f=m_fields.self();
        if(!f->panel)return;
        f->panel->setVisible((f->armed||f->teaching) && !trainingPaused());
        if(f->liveText){
            auto d=f->decisions.latest();f->liveText->setVisible(f->liveDecision&&f->armed&&f->training>=3&&!trainingPaused()&&d);
            if(d&&f->liveDecision){
                auto line=fmt::format("{} | {} | {}",dash::modeName(d->mode),d->chosen?"HOLD":"UP",dash::reasonName(d->reason));
                f->liveText->setString(line.c_str());f->liveText->setScale(.25f);
                if(f->liveText->getContentSize().width*.25f>170.f)f->liveText->setScale(170.f/f->liveText->getContentSize().width);
            }
        }
        if(!f->armed&&!f->teaching)return;
        auto& l=f->learner;auto& n=f->neuro;auto& v=f->training>=3?static_cast<dash::LocalLearner&>(f->planner()):f->local;bool ex=f->training!=0;bool v2=f->training>=2;
        auto title=f->teaching?fmt::format("S{} | TEACH | {} learned",f->slot,f->planner().teacher.size()):fmt::format("S{} | {} | {}",f->slot,trainingLabel(),f->message);
        if(v2&&!f->teaching&&f->message=="TRAINING"&&v.importedCount())title=fmt::format("S{} | {} | {} shared",f->slot,trainingLabel(),v.importedCount());
        if(f->training>=3&&!f->teaching&&f->planner().mistakes.size()&&f->message=="TRAINING")
            title=fmt::format("S{} | {} | {} lessons / {} fixes",f->slot,trainingLabel(),f->planner().mistakes.size(),f->planner().mistakes.corrections);
        if(f->training>=3&&sharedDual()&&!f->teaching&&f->message=="TRAINING")title=fmt::format("S{} | {} DUAL | {} lessons",f->slot,trainingLabel(),f->planner().dualMistakes[0].size()+f->planner().dualMistakes[1].size());
        if(f->runKind&&!f->teaching)title=fmt::format("S{} | {} | {:.1f}% START",f->slot,f->runKind==3?"NOCLIP":f->runKind==1?"PRACTICE":"STARTPOS",f->startPercent);
        if(f->runKind&&!f->teaching&&f->training>=3)title=fmt::format("{} {:.1f}% | {} learned",f->runKind==3?"NOCLIP":f->runKind==1?"PRACTICE":"STARTPOS",f->startPercent,f->planner().practice.size());
        if(f->noclip.blocked&&(f->armed||f->teaching))title="NOCLIP / UNSAFE - MEMORY BLOCKED";
        if(v2&&!f->teaching&&v.burstActive(f->tick)&&!f->noclip.invalid())title=fmt::format("S{} | NEW BEST +20",f->slot);
        f->title->setColor(v2&&!f->teaching&&v.burstActive(f->tick)?ccColor3B{255,208,70}:ccColor3B{126,230,157});
        f->title->setString(title.c_str());
        f->title->setScale(.29f);
        if(f->title->getContentSize().width*.29f>panelWidth-16.f)
            f->title->setScale((panelWidth-16.f)/f->title->getContentSize().width);
        auto best=v2?v.best:ex?n.best:l.best;auto last=v2?v.last:ex?n.last:l.last;
        auto distance=ex?(std::min(f->sense.hazardDistance,f->sense.solidDistance)>=299.f?std::string("Clear"):fmt::format("{:.0f}u",std::min(f->sense.hazardDistance,f->sense.solidDistance))):std::string("-");
        std::array<std::string,8> rows={
            fmt::format("{} / {}",f->training>=3?f->plannerRun():v2?f->localRun:ex?f->neuroRun:f->timingRun,v2?v.attempts:ex?n.attempts:l.attempts),
            fmt::format("{} / {}",v2?v.deaths:ex?n.deaths:l.deaths,v2?v.wins:ex?n.wins:l.wins),
            fmt::format("{:.1f}% / {:.1f}%",f->peak,std::max(0.f,best.percent)),
            fmt::format("{:.2f}s / {:.2f}s",f->elapsed,last.seconds),
            f->clock.commitment()>2?fmt::format("{} | {}t",f->pulses,f->clock.commitment()):fmt::format("{}",f->pulses),
            distance,
            fmt::format("{} / {}",f->teaching?(f->manualHeld?"MANUAL HOLD":"MANUAL UP"):f->demonstrating?(f->held?"DEMO HOLD":"DEMO UP"):f->training>=3&&f->planner().planning?(f->training==4&&f->hybro.choseNeural?(f->held?"NET HOLD":"NET UP"):(f->held?"PLAN HOLD":"PLAN UP")):v2?dash::actionName(v.action):f->held?"HOLD":"UP",sharedDual()?fmt::format("DUAL {}/{}",dash::modeName(playerMode()),dash::modeName(playerMode(m_player2))):std::string(dash::modeName(playerMode()))),
            v2?fmt::format("+{:.1f} / -{:.1f}",v.positive,v.negative):std::string("-")
        };
        if(f->training>=3&&!f->teaching&&f->message=="TRAINING"&&!f->runKind&&m_player1){
            auto b=body(m_player1);auto learned=f->planner().world.motion(b.mode,b.size);
            title=fmt::format("{} | {} | {} obs",trainingLabel(),dash::modeName(b.mode),learned.observations);
            f->title->setString(title.c_str());fitLabel(f->title,panelWidth-16,.29f);
        }
        if(f->training>=3&&!f->teaching)rows[5]=fmt::format("{} | {} obj",distance,f->planner().world.objectCount());
        if(f->training==4&&!f->teaching)rows[4]=fmt::format("{} / {} net",f->pulses,f->hybro.overrides);
        if(f->runKind&&!f->teaching)rows[2]=fmt::format("{:.1f}% (+{:.1f})",f->peak,runProgress());
        if(f->teaching){rows[0]=fmt::format("{} saved",f->planner().teacher.size());rows[1]="-";rows[7]=fmt::format("{} queued",f->planner().teacher.queued());}
        for(std::size_t i=0;i<rows.size();++i){
            auto node=f->values[i];node->setString(rows[i].c_str());node->setScale(.24f);
            auto width=node->getContentSize().width*.24f;
            if(width>76.f)node->setScale(.24f*76.f/width);
        }
    }

    bool isTeaching(){return m_fields->teaching;}
    dash::DualBody body(PlayerObject* player){
        auto p=player->getPosition();
        return {p.x,p.y,static_cast<float>(player->m_yVelocity),player->m_playerSpeed,player->m_vehicleSize,playerMode(player),player->m_isOnGround,player->m_isUpsideDown};
    }
    dash::Sense sample(dash::DualBody const& b,bool held){return m_fields->sensors.sample(b.x,b.y,b.nativeV,b.setting,b.ground,b.flipped,held,b.mode);}
    void observeWorld(bool down,bool manual=false){
        auto f=m_fields.self();if(f->training<3||!m_player1||f->noclip.invalid())return;
        auto observe=[&](PlayerObject* p,unsigned i){auto b=body(p);
            f->planner().world.observe(f->sensors,{b.x,b.y,b.nativeV*.25f,b.setting,b.size,b.mode,b.ground,b.flipped,down,f->tick},i,manual);};
        observe(m_player1,0);if(sharedDual())observe(m_player2,1);
    }
    bool meaningfulPress(dash::DualBody const& b,bool down,bool held){
        if(!down||held)return down; // releases and existing holds are always allowed
        if(b.mode!=dash::Mode::Ball&&b.mode!=dash::Mode::Spider)return down;
        if(b.ground)return true;
        // An airborne gravity-switch press is wasted unless an eligible orb is
        // in or very near activation range. Fake/No Touch orbs are skipped.
        for(auto const& r:m_fields->sensors.nearby(b.x,12,27))
            if(dash::isOrb(r.interactive)&&!r.inactive&&r.overlaps(b.x+4,b.y,16,14))return true;
        return false;
    }
    dash::Example manualState(bool held){
        auto b=body(m_player1);dash::Example e{b.x,b.y,b.nativeV,b.mode,b.ground,b.flipped,held};
        if(sharedDual()){auto q=body(m_player2);e.dual=true;e.x2=q.x;e.y2=q.y;e.vy2=q.nativeV;e.mode2=q.mode;e.ground2=q.ground;e.flipped2=q.flipped;}
        return e;
    }
    void observeDual(bool down,dash::Tick tick){
        auto f=m_fields.self();std::array<dash::DualBody,2> b{body(m_player1),body(m_player2)};
        for(unsigned i=0;i<2;++i)f->planner().observeDual(i,sample(b[i],down),b[i],down,tick);
    }
    void commitTeaching(bool complete=false){
        auto f=m_fields.self();
        if(!f->teaching)return;
        auto proven=f->planner().teacher.provenReached(f->teachReached,complete);
        auto accepted=f->planner().teacher.commit(f->teachReached,complete);
        f->planner().commitDemo(proven,complete);
        if(accepted&&!persist())log::warn("Dash Learner: could not persist demonstration");
        f->manualHeld=false;
    }
    void beginTeachingSegment(){
        auto f=m_fields.self();
        f->deathRecorded=false;f->planner().setDual(false);f->planner().teacher.clearPending();f->planner().clearDemo();f->planner().mistakes.begin();f->manualHeld=false;f->demonstrating=false;
        f->planner().physics.reset();f->planner().world.resetTrack();f->planner().prediction={};f->planner().planning=false;
        f->teachReached=m_player1?m_player1->getPositionX():0.f;
        f->origin=static_cast<dash::Tick>(m_gameState.m_currentProgress);f->clock.reset(f->origin);f->commandCovered=false;f->uncovered=0;
        f->startTime=static_cast<double>(m_attemptTime);f->runKind=runKind();f->startPercent=f->runKind?std::clamp(static_cast<float>(getCurrentPercent()),0.f,100.f):0.f;f->peak=f->startPercent;
        indexSensors();
    }
    bool toggleTeaching(){
        auto f=m_fields.self();if(!canTrain())return false;
        if(f->teaching){stopTeaching();return false;}
        if(f->armed)stopTraining("Stopped");
        if(f->training<3)f->training=3;f->teaching=true;f->armed=false;f->pulses=0;
        beginTeachingSegment();f->message="MANUAL TEACH";refreshHud();return true;
    }
    void stopTeaching(){
        auto f=m_fields.self();if(!f->teaching)return;
        commitTeaching();f->teaching=false;f->manualHeld=false;persist();refreshHud();
    }
    void manualInput(bool down,int button){
        auto f=m_fields.self();
        if(!f->ready||!f->teaching||trainingPaused()||!m_player1||m_player1->m_isDead||button!=static_cast<int>(PlayerButton::Jump))return;
        if(down&&!f->manualHeld)++f->pulses;
        f->manualHeld=down;
        if(f->noclip.blocked)return;
        f->planner().setDual(sharedDual());auto e=manualState(down);f->teachReached=std::max(f->teachReached,e.x);f->planner().teacher.observe(e);
        auto tick=f->clock.now();
        auto sense=f->sensors.sample(e.x,e.y,e.vy,m_player1->m_playerSpeed,e.ground,e.flipped,e.held,e.mode);
        if(e.dual)observeDual(down,tick);else f->planner().mistakes.observe(sense,e.x,e.y,e.vy*.25f,e.ground,e.flipped,e.held,tick,0);
    }
    void beginTrainingSegment(){
        auto f=m_fields.self();
        f->decisions.segment();f->planner().practice.clearPending();f->practiceReached=f->practiceBankX=m_player1?m_player1->getPositionX():0.f;f->runKind=runKind();f->needSegment=false;f->deathRecorded=false;
        f->origin=static_cast<dash::Tick>(m_gameState.m_currentProgress);f->clock.reset(f->origin);f->commandCovered=false;f->uncovered=0;
        f->startTime=static_cast<double>(m_attemptTime);
        f->startPercent=f->runKind?std::clamp(static_cast<float>(getCurrentPercent()),0.f,100.f):0.f;
        f->peak=f->startPercent;f->safeProgress=0;f->lastProgress=f->startPercent;f->elapsed=0;f->tick=0;f->pulses=0;
        // Time-based plans depend on the original start. Use the predictive
        // learner for checkpoints/StartPos rather than polluting saved timing plans.
        if(f->runKind&&f->training<3)f->training=3;
        if(f->training>=3){indexSensors();if(f->training==4)f->hybro.begin(f->runKind!=0);else f->predict.begin(f->runKind!=0);++f->plannerRun();f->sense={};}
        else if(f->training==2){indexSensors();f->local.begin(f->runKind!=0);++f->localRun;f->sense={};}
        else if(f->training==1){indexSensors();f->neuro.begin();++f->neuroRun;f->sense={};}
        else {f->learner.begin();++f->timingRun;}
        f->message="TRAINING";
    }
    void resetLevel() {
        auto f=m_fields.self();
        if(f->autoSwitching){PlayLayer::resetLevel();return;}
        if(f->ready){if(f->teaching)commitTeaching();sendButton(false);abortEpisode();f->frozenVisual=false;f->snapshot={};f->demonstrating=false;}
        PlayLayer::resetLevel();f->pausedByHook=false;f->noclip.reset();
        if(f->ready&&f->armed&&f->training>=3&&f->autoPractice.enabled&&f->autoPractice.enterPending&&!m_isPracticeMode&&!m_startPosObject&&!f->noclip.manual){
            f->autoSwitching=true;togglePracticeMode(true);f->autoSwitching=false;
            if(m_isPracticeMode)f->autoPractice.entered();else f->autoPractice.reset();
        }
        if(!f->ready)return;
        f->peak=0;f->elapsed=0;f->tick=0;f->pulses=0;
        if(f->teaching&&eligible()){beginTeachingSegment();f->message="MANUAL TEACH";}
        else if(f->armed && eligible())beginTrainingSegment();
        else if(f->armed){stopTraining("Unsupported mode");}
        refreshHud();
    }

    std::vector<dash::DecisionFrame> recentDecisions(){return m_fields->decisions.recent();}
    std::vector<dash::DecisionFrame> failedDecisions(){return m_fields->decisions.lastFailure();}
    bool liveInspector(){return m_fields->liveDecision;}
    bool toggleLiveInspector(){auto f=m_fields.self();f->liveDecision=!f->liveDecision;refreshHud();return f->liveDecision;}
    void markNoclip(){
        auto f=m_fields.self();if(!f->noclip.invalid())return;
        if(f->training>=3){
            f->runKind=3;if(f->training==4)f->hybro.neural.abort();f->planner().segmentRun=true;f->planner().burstBonus=0;
        }
    }
    void discardUnsafeTail(){
        auto f=m_fields.self();bool manual=f->manualHeld;
        if(f->teaching){commitTeaching();f->manualHeld=manual;}
        else bankPractice(false);
        f->planner().practice.clearPending();f->planner().clearDemo();
        f->planner().world.resetTrack();f->planner().mistakes.begin();for(auto& m:f->planner().dualMistakes)m.begin();
        f->planner().resetAction();
    }
    bool checkNoclip(){
        auto f=m_fields.self();if(!m_player1)return false;
        auto b=body(m_player1);auto tick=static_cast<dash::Tick>(m_gameState.m_currentProgress);
        auto deepHazard=[&](dash::DualBody const& p){
            for(auto const& r:f->sensors.nearby(p.x,8,8))if(!r.isInteractive()&&r.overlaps(p.x,p.y,2.f,2.f))return true;
            return false;
        };
        bool hit=deepHazard(b)||(sharedDual()&&deepHazard(body(m_player2)));
        bool wasBlocked=f->noclip.blocked,wasInvalid=f->noclip.invalid();
        bool safe=f->noclip.observe(tick,b.x,hit);
        // A single real collision must still train ordinary death memory.
        if(!f->noclip.invalid())return true;
        if(!safe&&(!wasBlocked||!wasInvalid))discardUnsafeTail();
        markNoclip();return safe;
    }
    void bankPractice(bool complete,bool keepTail=false){
        auto f=m_fields.self();if(f->training<3||!f->runKind||!f->planner().practice.queued())return;
        auto count=f->planner().practice.commit(f->practiceReached,complete,keepTail);
        if(count&&!persist())log::warn("Dash Learner: practice lessons could not be saved");
    }
    void recordPractice(bool down){
        auto f=m_fields.self();if(!f->runKind||!m_player1||f->noclip.blocked)return;
        auto e=manualState(down);f->practiceReached=std::max(f->practiceReached,e.x);f->planner().practice.observe(e);
        // Save a verified prefix periodically; leave the uncertain final approach queued.
        if(f->practiceReached-f->practiceBankX>=600.f){bankPractice(false,true);f->practiceBankX=f->practiceReached;}
    }
    void logDecision(bool planned,bool chosen,int demo,bool veto,bool practice=false){
        auto f=m_fields.self();auto b=body(m_player1);bool dual=sharedDual();auto const& pred=f->planner().prediction;
        dash::DecisionReason reason=f->training==4&&f->hybro.choseNeural?dash::DecisionReason::NeuralVote:veto?dash::DecisionReason::MistakeVeto:demo==1?(practice?dash::DecisionReason::Practice:dash::DecisionReason::Demonstration):!pred.valid?dash::DecisionReason::Sensor:
            pred.safeTicks>pred.rejectedTicks?dash::DecisionReason::LongerSurvival:dash::DecisionReason::RouteScore;
        dash::DualBody q;if(dual)q=body(m_player2);
        f->decisions.observe(f->tick,{b.x,b.y},dual,{q.x,q.y});
        if(!f->decisions.due(f->plannerRun(),f->tick,b.mode,dual,chosen,demo,reason))return;
        dash::DecisionFrame d;d.run=f->plannerRun();d.tick=f->tick;d.percent=f->peak;d.x=b.x;d.y=b.y;d.vy=b.nativeV;
        d.mode=b.mode;d.dual=dual;d.mode2=q.mode;d.previous=f->held;d.planned=planned;d.chosen=chosen;d.demo=demo;d.reason=reason;
        d.hazard=f->sense.hazardDistance;d.solid=f->sense.solidDistance;
        auto risk=[&](dash::MistakeMemory const& m,dash::DualBody const& b,bool down){return m.penalty(b.x,b.y,b.nativeV*.25f,b.mode,b.ground,b.flipped,down)+m.generalPenalty(sample(b,down),down);};
        for(bool down:{false,true}){
            float r=dual?risk(f->planner().dualMistakes[0],b,down)+risk(f->planner().dualMistakes[1],q,down):risk(f->planner().mistakes,b,down);
            if(down)d.holdRisk=r;else d.releaseRisk=r;
        }
        d.valid=pred.valid;d.safe=pred.safeTicks;d.other=pred.rejectedTicks;d.horizon=pred.horizon;
        // Stored planner path may have been calculated several physics ticks ago.
        if(pred.valid){d.path=pred.path;d.alternative=pred.rejected;}
        if(dual&&f->planner().secondaryPrediction.valid){d.second=f->planner().secondaryPrediction.path;d.secondAlternative=f->planner().secondaryPrediction.rejected;}
        d.actual.push_back({b.x,b.y});if(dual)d.actual2.push_back({q.x,q.y});
        f->decisions.push(std::move(d));
    }
    // Called immediately before the game's physics command-processing step.
    void drivePhysics(float dt,bool half=false) {
        auto f=m_fields.self();
        if(!f->ready||dt<=0||trainingPaused()||f->autoSwitching)return;
        if(f->teaching){
            if(!eligible()){stopTeaching();return;}
            if(!m_player1||m_player1->m_isDead||(sharedDual()&&m_player2->m_isDead))return;
            f->clock.advance(static_cast<dash::Tick>(m_gameState.m_currentProgress),dt,half);if(!checkNoclip())return;f->planner().setDual(sharedDual());auto e=manualState(f->manualHeld);f->teachReached=std::max(f->teachReached,e.x);
            f->tick=f->clock.now();observeWorld(f->manualHeld,true);
            f->elapsed=std::max(0.,static_cast<double>(m_attemptTime)-f->startTime);f->peak=std::max(f->peak,static_cast<float>(getCurrentPercent()));
            f->planner().teacher.observe(e);
            f->sense=f->sensors.sample(e.x,e.y,e.vy,m_player1->m_playerSpeed,e.ground,e.flipped,e.held,e.mode);
            if(e.dual)observeDual(e.held,f->tick);else {
                f->planner().observeDemo(f->sense,e.x,f->tick,e.held);
                f->planner().mistakes.observe(f->sense,e.x,e.y,e.vy*.25f,e.ground,e.flipped,e.held,f->tick,0);
                if(e.mode==dash::Mode::Cube&&!e.flipped)f->planner().physics.observe(e.x,e.y,e.ground,e.held,f->tick,e.vy,m_player1->m_playerSpeed);
            }

            return;
        }
        if(!f->armed)return;
        if(!running()&&f->needSegment&&partialMode()&&m_player1&&!m_player1->m_isDead)beginTrainingSegment();
        if(!running())return;
        if(f->runKind!=runKind()){
            if(partialMode()){abortEpisode();sendButton(false);beginTrainingSegment();}
            else{stopTraining("Restart normal run");return;}
        }
        if(!eligible()){stopTraining("Unsupported mode");return;}
        if(!m_player1 || m_player1->m_isDead||(sharedDual()&&m_player2->m_isDead)){sendButton(false);return;}
        f->tick=f->clock.advance(static_cast<dash::Tick>(m_gameState.m_currentProgress),dt,half);
        f->elapsed=std::max(0.,static_cast<double>(m_attemptTime)-f->startTime);
        f->peak=std::max(f->peak,static_cast<float>(getCurrentPercent()));
        bool safeLearning=f->training<3||checkNoclip();
        if(safeLearning)observeWorld(f->held);else if(f->training>=3)f->planner().world.resetTrack();
        if(safeLearning)f->safeProgress+=std::max(0.f,f->peak-f->lastProgress);f->lastProgress=f->peak;
        if(f->training>=3&&sharedDual()){
            std::array<dash::DualBody,2> b{body(m_player1),body(m_player2)};
            f->sense=sample(b[0],f->held);
            bool decision=f->planner().driveDual(f->sensors,b,f->held,f->tick,runProgress(),f->clock.commitment());
            bool planned=decision;bool neuralChosen=false;
            if(f->training==4&&safeLearning){
                auto secondSense=sample(b[1],f->held);
                bool vote=f->hybro.advise(f->sense,f->planner().prediction,decision,f->clock.commitment(),&secondSense);
                float oldRisk=0,newRisk=0;
                for(unsigned i=0;i<2;++i){auto const& p=b[i];auto& mem=f->planner().dualMistakes[i];auto sense=sample(p,f->held);
                    oldRisk+=mem.penalty(p.x,p.y,p.nativeV*.25f,p.mode,p.ground,p.flipped,decision)+mem.generalPenalty(sense,decision);
                    newRisk+=mem.penalty(p.x,p.y,p.nativeV*.25f,p.mode,p.ground,p.flipped,vote)+mem.generalPenalty(sense,vote);}
                if(vote!=decision&&newRisk<=oldRisk+.5f){decision=vote;f->planner().selectDual(vote);neuralChosen=true;}
            }
            auto advised=f->planner().teacher.advise(manualState(f->held));bool practice=false;if(!advised){advised=f->planner().practice.advise(manualState(f->held));practice=advised.has_value();}bool matched=advised.has_value();
            auto& pred=f->planner().prediction;
            if(advised&&*advised!=decision){
                float plannedRisk=0,demoRisk=0;
                for(unsigned i=0;i<2;++i){auto const& p=b[i];auto& mem=f->planner().dualMistakes[i];plannedRisk+=mem.penalty(p.x,p.y,p.nativeV*.25f,p.mode,p.ground,p.flipped,decision);demoRisk+=mem.penalty(p.x,p.y,p.nativeV*.25f,p.mode,p.ground,p.flipped,*advised);}
                if((pred.safeTicks>=12&&pred.rejectedTicks<12)||demoRisk>plannedRisk+1.6f||(practice&&pred.valid&&pred.safeTicks>pred.rejectedTicks+16))advised.reset();
            }
            f->demonstrating=advised.has_value();
            if(advised){decision=*advised;f->planner().selectDual(decision);}
            if(decision&&!f->held&&!meaningfulPress(b[0],true,false)&&!meaningfulPress(b[1],true,false)){decision=false;f->planner().selectDual(false);f->demonstrating=false;}
            if(f->training==4)f->hybro.accepted(neuralChosen&&!advised&&decision!=planned);
            logDecision(planned,decision,advised?1:matched?2:0,false,practice);recordPractice(decision);if(safeLearning)observeDual(decision,f->tick);else f->planner().resetAction();sendButton(decision);
        }else if(f->training>=3){
            auto mode=playerMode();auto p=m_player1->getPosition();
            f->sense=f->sensors.sample(p.x,p.y,static_cast<float>(m_player1->m_yVelocity),m_player1->m_playerSpeed,m_player1->m_isOnGround,m_player1->m_isUpsideDown,f->held,mode);
            auto decision=f->planner().drive(f->sensors,f->sense,p.x,p.y,m_player1->m_isOnGround,m_player1->m_isUpsideDown,f->held,f->tick,runProgress(),static_cast<float>(m_player1->m_yVelocity),m_player1->m_playerSpeed,m_player1->m_vehicleSize,f->clock.commitment());
            bool planned=decision;bool neuralChosen=false;
            auto advised=f->planner().teacher.advise(manualState(f->held));bool practice=false;if(!advised){advised=f->planner().practice.advise(manualState(f->held));practice=advised.has_value();}bool matched=advised.has_value();
            bool grounded=m_player1->m_isOnGround,flipped=m_player1->m_isUpsideDown;
            float nativeV=static_cast<float>(m_player1->m_yVelocity);
            if(f->training==4&&safeLearning){
                bool vote=f->hybro.advise(f->sense,f->planner().prediction,decision,f->clock.commitment());
                if(vote!=decision&&!f->planner().rejectDemo(f->sense,p.x,p.y,nativeV,grounded,flipped,vote,decision)){
                    decision=vote;auto& pred=f->planner().prediction;
                    if(pred.valid&&pred.held!=vote){std::swap(pred.path,pred.rejected);std::swap(pred.safeTicks,pred.rejectedTicks);pred.held=vote;}
                    f->planner().held=vote;neuralChosen=true;
                }
            }
            if(advised&&((practice&&*advised!=decision&&f->planner().prediction.valid&&f->planner().prediction.safeTicks>f->planner().prediction.rejectedTicks+16)||f->planner().rejectDemo(f->sense,p.x,p.y,nativeV,grounded,flipped,*advised,decision)))advised.reset();
            f->demonstrating=advised.has_value();
            if(advised){
                decision=*advised;
                auto& pred=f->planner().prediction;
                if(pred.valid&&pred.held!=decision){std::swap(pred.path,pred.rejected);std::swap(pred.safeTicks,pred.rejectedTicks);pred.held=decision;}
                f->planner().held=decision;
            }
            bool veto=f->planner().avoid(f->sense,p.x,p.y,nativeV,grounded,flipped,decision,!decision);
            if(veto){
                decision=!decision;auto& pred=f->planner().prediction;
                if(pred.valid&&pred.held!=decision){std::swap(pred.path,pred.rejected);std::swap(pred.safeTicks,pred.rejectedTicks);pred.held=decision;}
                f->planner().held=decision;f->demonstrating=false;
            }
            if(decision&&!meaningfulPress(body(m_player1),true,f->held)){
                decision=false;auto& pred=f->planner().prediction;
                if(pred.valid&&pred.held){std::swap(pred.path,pred.rejected);std::swap(pred.safeTicks,pred.rejectedTicks);pred.held=false;}
                f->planner().held=false;f->demonstrating=false;
            }
            if(safeLearning&&(f->planner().planning||mode==dash::Mode::Wave||mode==dash::Mode::Ship))
                f->planner().planDecision(f->sense,p.x,f->tick,decision);
            if(f->training==4)f->hybro.accepted(neuralChosen&&!advised&&!veto&&decision!=planned);
            logDecision(planned,decision,advised?1:matched?2:0,veto,practice);recordPractice(decision);
            if(safeLearning)f->planner().observeActual(f->sense,p.x,p.y,nativeV,grounded,flipped,decision,f->tick);else f->planner().resetAction();
            sendButton(decision);
        }else if(f->training==2){
            auto mode=playerMode();auto p=m_player1->getPosition();
            if(mode!=f->local.current){sendButton(false);f->local.held=false;}
            if(f->local.sampleDue(f->tick,mode))
                f->sense=f->sensors.sample(p.x,p.y,static_cast<float>(m_player1->m_yVelocity),
                    m_player1->m_playerSpeed,m_player1->m_isOnGround,m_player1->m_isUpsideDown,f->held,mode);
            sendButton(f->local.decide(f->sense,p.x,f->tick,runProgress()));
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
    bool hasVisualSnapshot(){return m_fields->snapshot.valid;}
    void toggleVisuals(){setVisuals(!m_fields->visuals);}
    void setVisuals(bool enabled){m_fields->visuals=enabled;updateVisuals();}
    void captureVisualSnapshot(){
        auto f=m_fields.self();if(!m_player1||f->training<3)return;
        auto& snap=f->snapshot;auto& v=f->planner();
        snap.valid=true;snap.pos=m_player1->getPosition();snap.held=f->teaching?f->manualHeld:f->held;
        snap.manual=f->teaching;snap.demo=f->demonstrating;snap.planning=(v.planning||playerMode()==dash::Mode::Wave||playerMode()==dash::Mode::Ship)&&!f->teaching;
        snap.physics=v.physics;snap.prediction=f->teaching?dash::Prediction{}:v.prediction;
        // Re-query at the current position: do not use a stale plan's culling window.
        if(!f->sensors.size())indexSensors();
        snap.rects=f->sensors.nearby(snap.pos.x,70,440);
        snap.mode=playerMode();
        snap.dual=sharedDual();snap.second={};
        snap.memories=v.teacher.nearby(snap.pos.x,snap.mode,m_player1->m_isUpsideDown,snap.dual);
        if(snap.dual){
            snap.pos2=m_player2->getPosition();snap.mode2=playerMode(m_player2);
            float left=std::min(snap.pos.x,snap.pos2.x),right=std::max(snap.pos.x,snap.pos2.x);
            snap.rects=f->sensors.nearby(left,70,right-left+440);
            if(v.dualActive&&v.prediction.valid&&!f->teaching){snap.second=v.secondaryPrediction;return;}
            auto plan=dash::DualPlanner::plan({body(m_player1),body(m_player2)},snap.held,snap.rects);
            snap.prediction=std::move(plan.first);snap.second=std::move(plan.second);
            if(snap.prediction.held!=snap.held)for(auto p:{&snap.prediction,&snap.second}){std::swap(p->path,p->rejected);std::swap(p->safeTicks,p->rejectedTicks);p->held=snap.held;}
            return;
        }
        if(!snap.planning||!snap.prediction.valid){
            snap.prediction=dash::ModeTrajectory::preview(snap.mode,snap.pos.x,snap.pos.y,
                static_cast<float>(m_player1->m_yVelocity),m_player1->m_playerSpeed,
                m_player1->m_isOnGround,m_player1->m_isUpsideDown,snap.held,
                m_player1->m_vehicleSize,snap.rects);
        }
    }
    void updateVisuals(){
        auto f=m_fields.self();
        if(!f->visuals||f->training<3||!m_player1||(!f->armed&&!f->teaching&&!f->frozenVisual)){
            if(f->visualNode)f->visualNode->setVisible(false);return;
        }
        if(!f->frozenVisual)captureVisualSnapshot();
        if(!f->snapshot.valid)return;
        auto playerParent=m_player1->getParent();if(!playerParent)return;
        if(!f->visualNode){
            // Stable root above gameplay. No reparent, no draw-buffer clears.
            f->visualNode=CCNode::create();f->visualNode->retain();
            this->addChild(f->visualNode,1000);
            for(auto& label:f->visualLabels){
                label=makeLabel("",.24f,{0,0},{.5f,0});f->visualNode->addChild(label,2);
            }
            f->brainLabel=makeLabel("",.27f,{0,0},{.5f,0});f->visualNode->addChild(f->brainLabel,3);
        }
        f->visualNode->setVisible(true);
        auto const& v=f->snapshot;auto pos=v.pos;
        // Game geometry is expressed in the player parent's level coordinates.
        // Convert through the actual camera hierarchy, then to the stable root.
        auto project=[&](float x,float y){
            return this->convertToNodeSpace(playerParent->convertToWorldSpace({x,y}));
        };
        auto screen=CCDirector::sharedDirector()->getWinSize();
        unsigned used=0;
        auto line=[&](float x,float y,float x2,float y2,ccColor3B c,float w=1.1f){
            auto a=project(x,y),b=project(x2,y2);
            if(!std::isfinite(a.x)||!std::isfinite(a.y)||!std::isfinite(b.x)||!std::isfinite(b.y))return;
            if((a.x<-15&&b.x<-15)||(a.x>screen.width+15&&b.x>screen.width+15)||(a.y<-15&&b.y<-15)||(a.y>screen.height+15&&b.y>screen.height+15))return;
            float dx=b.x-a.x,dy=b.y-a.y,len=std::hypot(dx,dy);if(len<.05f||len>10000.f)return;
            if(used>=f->visualLines.size()){
                auto n=CCLayerColor::create({255,255,255,230},1.f,1.f);
                n->ignoreAnchorPointForPosition(false);n->setAnchorPoint({0,.5f});f->visualNode->addChild(n,1);f->visualLines.push_back(n);
            }
            auto n=f->visualLines[used++];n->setPosition(a);n->setScaleX(len);n->setScaleY(w);
            n->setRotation(-std::atan2(dy,dx)*57.2957795f);n->setColor(c);n->setVisible(true);
        };
        ccColor3B red{255,78,78},blue{77,164,255},green{58,255,125},yellow{255,215,55},purple{189,115,255};
        unsigned labels=0,rectCount=0;std::vector<CCPoint> usedLabels;
        for(auto const& r:v.rects){
            if(rectCount>=30)break;
            if(r.right<(v.dual?std::min(pos.x,v.pos2.x):pos.x)-70||r.left>(v.dual?std::max(pos.x,v.pos2.x):pos.x)+440||r.top<(v.dual?std::min(pos.y,v.pos2.y):pos.y)-155||r.bottom>(v.dual?std::max(pos.y,v.pos2.y):pos.y)+180)continue;
            auto a=project(r.left,r.bottom),b=project(r.right,r.top);
            if(std::max(a.x,b.x)<-8||std::min(a.x,b.x)>screen.width+8||std::max(a.y,b.y)<-8||std::min(a.y,b.y)>screen.height+8)continue;
            ++rectCount;
            auto color=r.inactive?ccColor3B{145,145,150}:r.isInteractive()?yellow:r.hazard?red:blue;
            if(r.radius>0){
                constexpr int steps=24;for(int i=0;i<steps;++i){
                    float a=6.2831853f*i/steps,b=6.2831853f*(i+1)/steps;
                    line(r.cx+r.radius*std::cos(a),r.cy+r.radius*std::sin(a),r.cx+r.radius*std::cos(b),r.cy+r.radius*std::sin(b),color,1.6f);
                }
            }else if(r.corners>=3){
                for(unsigned i=0;i<r.corners;++i){auto a=r.points[i],b=r.points[(i+1)%r.corners];line(a.x,a.y,b.x,b.y,color,1.6f);}
            }else if(r.slope){
                float base=r.floorSlope?r.bottom:r.top;
                line(r.left,r.leftY,r.right,r.rightY,color,1.8f);
                line(r.left,base,r.right,base,color);
                line(r.left,base,r.left,r.leftY,color);line(r.right,base,r.right,r.rightY,color);
            }else{
                line(r.left,r.bottom,r.right,r.bottom,color);
                line(r.left,r.bottom,r.left,r.top,color);line(r.right,r.bottom,r.right,r.top,color);
                line(r.left,r.top,r.right,r.top,color,1.7f);
            }
            bool walking=v.mode==dash::Mode::Cube||v.mode==dash::Mode::Ball||v.mode==dash::Mode::Robot||v.mode==dash::Mode::Spider;
            bool flipped=m_player1->m_isUpsideDown;
            if(r.solid()&&walking){
                // Blue = solid; green = the gravity-facing support, not an
                // assertion that the entire object can safely be touched.
                if(r.slope&&r.floorSlope==!flipped)line(r.left,r.leftY,r.right,r.rightY,green,1.8f);
                else if(!r.slope&&!r.shaped()){float y=flipped?r.bottom:r.top;line(r.left,y,r.right,y,green,1.8f);}
                else if(r.corners>=3){
                    for(unsigned i=0;i<r.corners;++i){
                        auto a=r.points[i],b=r.points[(i+1)%r.corners];
                        if(std::abs(a.x-b.x)<.01f)continue;
                        float cx=(a.x+b.x)*.5f,cy=(a.y+b.y)*.5f;
                        float surface=flipped?r.low(cx,cx):r.high(cx,cx);
                        if(std::abs(cy-surface)<.25f)line(a.x,a.y,b.x,b.y,green,1.8f);
                    }
                }
            }
            auto q=project((r.left+r.right)*.5f,r.top);q.y+=3;
            if(labels<f->visualLabels.size()&&q.x>22&&q.x<screen.width-22&&q.y>0&&q.y<screen.height-12){
                bool overlap=false;for(auto pt:usedLabels)if(std::abs(q.x-pt.x)<56&&std::abs(q.y-pt.y)<13){overlap=true;break;}
                if(!overlap){
                    usedLabels.push_back(q);auto label=f->visualLabels[labels++];label->setVisible(true);label->setPosition(q);
                    label->setColor(color);
                    auto name=r.isInteractive()?dash::interactionName(r.interactive,r.objectId):r.hazard?(r.radius>0?"Circle hazard":"Hazard"):r.slope?"Slope":"Solid";
                    label->setString((r.inactive?(r.nativeInactive?std::string("No touch"):std::string("Suspect fake orb")):r.isInteractive()&&r.activation(pos.x,pos.y)?fmt::format("{} IN RANGE",name):r.right<pos.x?fmt::format("{} clear",name):fmt::format("{} {:.0f}u",name,std::max(0.f,r.left-pos.x))).c_str());
                }
            }
        }
        auto path=[&](std::vector<dash::PPoint> const& points,ccColor3B c){
            // Keep the original vertices, subsample the display only.
            for(std::size_t j=0;j+1<points.size();){auto k=std::min(j+3,points.size()-1);line(points[j].x,points[j].y,points[k].x,points[k].y,c,1.6f);j=k;}
            if(points.size()>1){auto p=points.back();line(p.x-2,p.y-2,p.x+2,p.y+2,c,1.6f);line(p.x-2,p.y+2,p.x+2,p.y-2,c,1.6f);}
        };
        if(v.prediction.valid){
            // Cyan dotted line: immediate, unobstructed ballistic flight.
            auto const& arc=v.prediction.ballistic;
            for(std::size_t j=0;j+1<arc.size();j+=3){auto a=arc[j],b=arc[std::min(j+1,arc.size()-1)];line(a.x,a.y,b.x,b.y,{75,220,255},1.3f);}
            path(v.prediction.rejected,v.prediction.rejectedTicks>=v.prediction.horizon?ccColor3B{95,153,220}:red);
            path(v.prediction.path,v.prediction.safeTicks>=v.prediction.horizon?green:red);
        }
        if(v.dual&&v.second.valid){path(v.second.rejected,{95,153,220});path(v.second.path,v.second.safeTicks>=v.second.horizon?ccColor3B{75,220,255}:red);}
        // Purple ticks are actual saved demonstration samples, never invented
        // connections between different runs. Longer ticks mean held input.
        for(auto const& e:v.memories){float h=e.held?3.f:1.4f;line(e.x,e.y-h,e.x,e.y+h,purple,1.3f);if(e.dual)line(e.x2,e.y2-h,e.x2,e.y2+h,purple,1.3f);}
        // Never wipe geometry in bulk: only hide surplus primitives after writing.
        for(std::size_t i=used;i<f->visualLines.size();++i)f->visualLines[i]->setVisible(false);
        for(std::size_t i=labels;i<f->visualLabels.size();++i)f->visualLabels[i]->setVisible(false);
        auto labelPos=project(pos.x,pos.y);labelPos.x=std::clamp(labelPos.x,100.f,std::max(100.f,screen.width-100.f));labelPos.y=std::clamp(labelPos.y+44.f,15.f,screen.height-16.f);
        f->brainLabel->setPosition(labelPos);
        if(v.dual)f->brainLabel->setString(fmt::format("DUAL {}/{} | {} | BOTH {}t",dash::modeName(v.mode),dash::modeName(v.mode2),v.held?"HOLD":"UP",v.prediction.safeTicks).c_str());
        else if(v.prediction.approximate)f->brainLabel->setString(fmt::format("{} {} | {} {}t / {} {}t",dash::modeName(v.mode),v.planning?"PLAN EST":"EST",v.held?"HOLD":"UP",v.prediction.safeTicks,v.held?"UP":"HOLD",v.prediction.rejectedTicks).c_str());
        else f->brainLabel->setString(fmt::format("{} {} | {}t | H {:.0f}u W {:.0f}u | J {:.2f} G {:.3f}",v.manual?"TEACH":v.demo?"DEMO":v.planning?"PLAN":"SENSOR",v.held?"HOLD":"UP",v.prediction.safeTicks,v.physics.jump*v.physics.jump/(2*v.physics.gravity),2*v.physics.jump/v.physics.gravity*v.physics.speed,v.physics.jump,v.physics.gravity).c_str());
    }
    void onPhysicsCommand(float dt,bool half){
        auto f=m_fields.self();if(dt<=0||!f->ready||trainingPaused())return;
        f->commandCovered=true;f->uncovered=0;
        if(m_player1){auto p=m_player1->getPosition();f->lastDriveX=p.x;f->lastDriveY=p.y;}
        drivePhysics(dt,half);
    }
    void onPlayerPhysics(PlayerObject* player,float dt){
        auto f=m_fields.self();if(player!=m_player1||!f->ready||trainingPaused()||dt<=0||(!f->armed&&!f->teaching)||f->autoSwitching)return;
        if(f->commandCovered){f->commandCovered=false;f->uncovered=0;return;}
        // Fallback only after a missed command hook and evidence of actual movement.
        // Avoid duplicate decisions if a mod calls the visual update separately.
        if(++f->uncovered<2)return;
        auto p=player->getPosition();
        if(std::abs(p.x-f->lastDriveX)+std::abs(p.y-f->lastDriveY)<.05f)return;
        f->lastDriveX=p.x;f->lastDriveY=p.y;drivePhysics(dt,false);
    }
    void exitAutoPractice(){
        auto f=m_fields.self();f->autoQueued=false;
        if(!f->ready||!f->armed||!f->autoPractice.enabled||!f->autoPractice.owned||!f->autoPractice.exitPending||!m_isPracticeMode||trainingPaused()||!m_player1||m_player1->m_isDead)return;
        // Bank the verified practice section before the native reset; never a full win.
        if(running()){
            auto trial=captureTrial(m_player1,nullptr,true);bankPractice(false);f->decisions.finish(true,1,-1,"Practice goal",0,0);
            finishEpisode(true,m_player1->getPositionX());recordTrial(trial);
        }
        sendButton(false);persist();
        auto before=m_gameState.m_currentProgress;
        f->autoSwitching=true;togglePracticeMode(false);
        if(!m_isPracticeMode&&m_gameState.m_currentProgress>=before)resetLevelFromStart();
        f->autoSwitching=false;
        if(m_isPracticeMode){f->autoPractice.exitPending=false;beginTrainingSegment();return;}
        f->autoPractice.exited();f->noclip.reset();f->pausedByHook=false;f->snapshot={};f->frozenVisual=false;
        beginTrainingSegment();f->message="PRACTICE LEARNED - NORMAL";refreshHud();
    }
    void updateAutoPractice(){
        auto f=m_fields.self();
        if(!f->autoPractice.enabled||!f->autoPractice.owned||!f->armed||!running()||!m_isPracticeMode||trainingPaused()||!m_player1||m_player1->m_isDead||f->noclip.invalid())return;
        f->autoPractice.progress(f->peak);
        if(f->autoPractice.exitPending){
            if(!f->autoQueued){f->autoQueued=true;
                this->retain();Loader::get()->queueInMainThread([this](){if(activeLayer==this)exitAutoPractice();this->release();});
            }
            return;
        }
        auto p=body(m_player1);if(!f->autoPractice.checkpointDue(p.x))return;
        auto clear=[&](dash::DualBody const& b){
            auto sense=sample(b,f->held);if(sense.hazardDistance<35.f||sense.solidDistance<25.f||sense.canActivate)return false;
            for(auto const& r:f->sensors.nearby(b.x,20,22))if(!r.isInteractive()&&r.overlaps(b.x,b.y,r.hazard?17.f:7.f,r.hazard?17.f:7.f))return false;
            return true;
        };
        if(clear(p)&&(!sharedDual()||clear(body(m_player2)))){
            m_tryPlaceCheckpoint=true;f->autoPractice.checkpoint(p.x);
        }
    }
    void postUpdate(float dt) {
        PlayLayer::postUpdate(dt);
        auto f=m_fields.self();if(!f->ready)return;
        if(!trainingPaused()){
            updateAutoPractice();
            if(f->frozenVisual){f->frozenVisual=false;}
            if(f->visuals&&(f->armed||f->teaching))updateVisuals();
            else if(f->visualNode)f->visualNode->setVisible(false);
        }
        f->hudDelay+=std::max(0.f,dt);
        if(f->hudDelay>=.10){f->hudDelay=0;refreshHud();}
    }

    void destroyPlayer(PlayerObject* player, GameObject* object) {
        auto f=m_fields.self();
        if(f->resolvingDeath){PlayLayer::destroyPlayer(player,object);return;}
        bool dual=sharedDual();unsigned who=player==m_player2?1:0;
        bool candidate=f->ready&&!f->deathRecorded&&(running()||f->teaching)&&player&&(player==m_player1||(dual&&player==m_player2))&&!player->m_isDead;
        if(candidate){
            f->peak=std::max(f->peak,static_cast<float>(getCurrentPercent()));
            f->tick=f->clock.now();
            f->elapsed=std::max(0.,static_cast<double>(m_attemptTime)-f->startTime);
        }
        auto trial=candidate?captureTrial(player,object,false):dash::Trial{};
        f->resolvingDeath=true;PlayLayer::destroyPlayer(player,object);f->resolvingDeath=false;
        if(!candidate)return;
        if(!(player->m_isDead||(m_player1&&m_player1->m_isDead)||(dual&&m_player2&&m_player2->m_isDead))){
            if(f->training>=3&&object&&(trial.outcome==dash::Outcome::Hazard||trial.outcome==dash::Outcome::Solid)){
                discardUnsafeTail();f->noclip.preventDeath(m_player1?m_player1->getPositionX():trial.x);markNoclip();
            }
            return;
        }
        f->deathRecorded=true;
        if(f->training>=3){
            if(!f->noclip.invalid()&&object&&(trial.outcome==dash::Outcome::Hazard||trial.outcome==dash::Outcome::Solid))
                f->planner().world.death(trial.objectId,trial.mode,player->m_vehicleSize);
            auto& memory=dual?f->planner().dualMistakes[who]:f->planner().mistakes;
            auto before=memory.size();auto corrections=memory.corrections;
            if(m_player1){auto b=body(m_player1);auto q=dual&&m_player2?body(m_player2):dash::DualBody{};f->decisions.observe(f->tick,{b.x,b.y},dual,{q.x,q.y});}
            if(dual)f->planner().outcomeDual(who,trial.x,trial.y,trial.mode,f->tick,false,static_cast<unsigned>(trial.outcome),trial.objectId);
            else f->planner().outcome(trial.x,trial.y,trial.mode,f->tick,false,static_cast<unsigned>(trial.outcome),trial.objectId);
            if(running())f->decisions.finish(false,who+1,trial.objectId,dash::outcomeName(trial.outcome),memory.size()-std::min(before,memory.size()),memory.corrections-corrections);
        }
        if(f->teaching){commitTeaching();persist();}
        if(running()){
            bankPractice(false);sendButton(false);
            bool improved=finishEpisode(false,m_player1?m_player1->getPositionX():trial.x);
            recordTrial(trial);
            if(f->training>=3&&f->runKind==0&&f->autoPractice.enabled&&!f->noclip.invalid())f->autoPractice.normalDeath(trial.percent,trial.x);
            f->message=f->autoPractice.enterPending?"AUTO PRACTICE NEXT":improved?"NEW BEST":"RETRYING";persist();refreshHud();
        }
    }

    void levelComplete() {
        auto f=m_fields.self();
        if(f->ready && running()){
            f->peak=100;f->elapsed=std::max(0.,static_cast<double>(m_attemptTime)-f->startTime);
            f->tick=f->clock.now();
            auto trial=captureTrial(m_player1,nullptr,true);
            f->decisions.finish(true,1,-1,f->runKind==3?"Noclip end":"Complete",0,0);bankPractice(!f->noclip.blocked);
            sendButton(false);if(f->training>=3){if(sharedDual()){for(unsigned i=0;i<2;++i){auto b=body(i?m_player2:m_player1);f->planner().outcomeDual(i,b.x,b.y,b.mode,f->tick,true,3,-1);}}else f->planner().outcome(trial.x,trial.y,trial.mode,f->tick,true,3,-1);}finishEpisode(true,trial.x);recordTrial(trial);
            f->armed=false;f->message=f->runKind==3?"NOCLIP END":f->runKind?"SEGMENT COMPLETE":"COMPLETE";persist();refreshHud();
        }
        if(f->teaching){commitTeaching(!f->noclip.blocked);f->teaching=false;}
        PlayLayer::levelComplete();
    }

    void pauseGame(bool unfocused) {
        auto f=m_fields.self();
        if(f->ready){
            f->pausedByHook=true;
            if(f->panel)f->panel->setVisible(false);if(f->liveText)f->liveText->setVisible(false);
            if(f->training>=3){captureVisualSnapshot();f->frozenVisual=true;updateVisuals();}
            if(running())bankPractice(false,true);
            // Do not abort or reset the current attempt just for inspecting it.
            // Keep native held state until resume, so a pause does not insert a phantom release.
        }
        PlayLayer::pauseGame(unfocused);
    }

    void onQuit() {
        auto f=m_fields.self();
        if(f->ready){if(f->teaching)commitTeaching();sendButton(false);abortEpisode();persist();f->ready=false;}
        if(f->visualNode)f->visualNode->removeFromParent();
        if(activeLayer==this)activeLayer=nullptr;
        PlayLayer::onQuit();
    }
};

class $modify(DashLearnerCommands, GJBaseGameLayer) {
    void handleButton(bool down,int button,bool player1){
        if(activeLayer&&static_cast<GJBaseGameLayer*>(activeLayer)==this)
            static_cast<DashLearnerLayer*>(activeLayer)->manualInput(down,button);
        GJBaseGameLayer::handleButton(down,button,player1);
    }
    void processCommands(float dt,bool isHalfTick,bool isLastTick) {
        if(activeLayer && static_cast<GJBaseGameLayer*>(activeLayer)==this)
            static_cast<DashLearnerLayer*>(activeLayer)->onPhysicsCommand(dt,isHalfTick);
        GJBaseGameLayer::processCommands(dt,isHalfTick,isLastTick);
    }
};

class $modify(DashLearnerPlayerStep, PlayerObject) {
    void update(float dt){
        if(activeLayer)static_cast<DashLearnerLayer*>(activeLayer)->onPlayerPhysics(this,dt);
        PlayerObject::update(dt);
    }
};

class HistoryPopup : public geode::Popup {
    static constexpr std::size_t pageSize=40;
    static constexpr float W=354.f,H=270.f,L=48.f,R=337.f,B=118.f,T=218.f;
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
        auto art=uiButtonArt(width,18.f);
        auto label=makeLabel(name,.31f,{width/2.f,9.f},{.5f,.5f});art->addChild(label);
        auto btn=fixedButton(art,this,handler);
        btn->setPosition({x,y});controls->addChild(btn);
        return label;
    }
    std::size_t pages()const{return std::max<std::size_t>(1,(data.size()+pageSize-1)/pageSize);}
    void detail(){
        if(data.empty()){detail1->setString("No recorded attempts yet.");detail2->setString("Train to record deaths and wins.");detail3->setString("Earlier versions did not log individual deaths.");if(detail4)detail4->setString("");return;}
        auto const& t=data[selected];
        auto id=t.objectId<0?std::string("-"):std::to_string(t.objectId);
        if(t.runKind)detail1->setString(fmt::format("#{} | {} {:.1f} -> {:.1f}% | {}",t.attempt,t.runKind==3?"Noclip":t.runKind==1?"Practice":"StartPos",t.startPercent,t.percent,dash::outcomeName(t.outcome)).c_str());
        else detail1->setString(fmt::format("#{} | {:.2f}% | {} | Object {}",t.attempt,t.percent,dash::outcomeName(t.outcome),id).c_str());
        auto c=color(t.outcome);detail1->setColor({static_cast<GLubyte>(c.r*255),static_cast<GLubyte>(c.g*255),static_cast<GLubyte>(c.b*255)});
        detail2->setString(fmt::format("{} | {} | {} | {} inputs | {:.2f}s",t.dual?fmt::format("P{} {}",t.player,dash::modeName(t.mode)):std::string(dash::modeName(t.mode)),t.held?"HOLD":"RELEASE",t.grounded?"Ground":"Air",t.inputs,t.seconds).c_str());
        detail3->setString(fmt::format("X {:.0f} | Y {:.0f} | VY {:.2f} | Gravity {}",t.x,t.y,t.velocity,t.flipped?"Up":"Down").c_str());
        if(detail4)detail4->setString(fmt::format("Reward +{:.1f} | Penalty -{:.1f}",t.reward,t.penalty).c_str());
        for(auto label:{detail1,detail2,detail3,detail4}){
            if(!label)continue;
            auto width=label->getContentSize().width;
            float available=label==detail2?254.f:310.f;
            label->setScale(width>0?std::min(.26f,available/width):.26f);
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
            for(auto i=start;i<end;++i)largest=std::max({largest,data[i].percent,data[i].startPercent});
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
            auto pos=[&](dash::Trial const& t){return CCPoint{span>0?L+(R-L)*static_cast<float>(t.attempt-first)/span:(L+R)/2.f,B+(T-B)*std::clamp(t.percent/vmax,0.f,1.f)};};
            caption(chart,std::to_string(first),span>0?L:(L+R)/2.f,B-8.f,.24f);
            if(last>first){caption(chart,std::to_string(last),R,B-8.f,.24f);if(last-first>2)caption(chart,std::to_string(first+(last-first)/2),(L+R)/2.f,B-8.f,.24f);}
            for(auto i=start;i<end;++i){
                auto at=pos(data[i]);auto c=color(data[i].outcome);
                if(i>start&&!data[i].runKind&&!data[i-1].runKind)lines->drawSegment(pos(data[i-1]),at,.5f,{.47f,.55f,.64f,.64f});
                if(data[i].runKind){
                    auto origin=at;origin.y=B+(T-B)*std::clamp(data[i].startPercent/vmax,0.f,1.f);
                    lines->drawSegment(origin,at,.55f,{.44f,.7f,1.f,.8f});
                    lines->drawDot(origin,1.6f,{.44f,.7f,1.f,1.f});
                }
                if(i==selected){selectionDraw->drawDot(at,4.5f,{1.f,1.f,1.f,1.f});selectionDraw->drawDot(at,2.65f,c);}
                lines->drawDot(at,2.65f,c);
                // The visible point is also selectable; prev/next buttons handle tightly packed points.
                auto hit=CCNode::create();hit->setContentSize({9.f,9.f});
                auto item=fixedButton(hit,this,menu_selector(HistoryPopup::onPoint));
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
        m_bgSprite->setVisible(false);uiFrame(m_mainLayer,W,H);
        setTitle(fmt::format("S{} - {} history",slot,training==4?"Hybro":training==3?"V3":training==2?"V2":training==1?"Neuro":"Timing"),"bigFont.fnt",.49f,19.f);
        data=trials;if(!data.empty()){selected=data.size()-1;page=selected/pageSize;}
        uiRect(m_mainLayer,{20,27,35,255},10,10,W-20,H-46);
        uiRect(m_mainLayer,{30,40,50,255},16,14,W-32,66);
        uiRect(m_mainLayer,{63,84,100,255},16,79,W-32,1);
        auto add=[&](char const* txt,float x,float y,float scale){auto n=makeLabel(txt,scale,{x,y},{.5f,.5f});m_mainLayer->addChild(n,3);return n;};
        auto legend=[&](char const* txt,float x,dash::Outcome outcome){
            auto label=add(txt,x,230.f,.25f);auto c=color(outcome);
            label->setColor({static_cast<GLubyte>(c.r*255),static_cast<GLubyte>(c.g*255),static_cast<GLubyte>(c.b*255)});
        };
        legend("Hazard",53,dash::Outcome::Hazard);legend("Solid",124,dash::Outcome::Solid);
        legend("Other",195,dash::Outcome::Other);legend("Win",248,dash::Outcome::Complete);
        rangeLabel=add("",W/2,86.f,.26f);
        detail1=add("",W/2,68.f,.27f);detail2=add("",W/2,54.f,.25f);detail3=add("",W/2,40.f,.25f);if(training>=2)detail4=add("",W/2,26.f,.24f);
        controls=CCMenu::create();controls->setPosition({0,0});m_mainLayer->addChild(controls,4);
        button("<<",36.f,86.f,32.f,menu_selector(HistoryPopup::onPrevPage));
        button(">>",318.f,86.f,32.f,menu_selector(HistoryPopup::onNextPage));
        button("<",30.f,54.f,18.f,menu_selector(HistoryPopup::onPrev));
        button(">",324.f,54.f,18.f,menu_selector(HistoryPopup::onNext));
        zoomLabel=button("Auto",309.f,230.f,44.f,menu_selector(HistoryPopup::onZoom));
        redraw();return true;
    }
public:
    static HistoryPopup* create(std::vector<dash::Trial> const& trials,unsigned training,unsigned slot){
        auto p=new HistoryPopup;
        if(p->init(trials,training,slot)){p->autorelease();return p;}
        delete p;return nullptr;
    }
};

class DecisionPopup : public geode::Popup {
    static constexpr float W=354.f,H=254.f;
    std::vector<dash::DecisionFrame> recent,failed;
    std::size_t selected=0;
    bool deathView=false;
    std::function<bool()> toggleLive;
    CCNode* graph=nullptr;
    CCMenu* menu=nullptr;
    std::array<CCLabelBMFont*,7> lines{};
    CCLabelBMFont *tab=nullptr,*live=nullptr;
    std::vector<dash::DecisionFrame> const& data()const{return deathView?failed:recent;}
    CCLabelBMFont* label(char const* text,float x,float y,float scale=.26f){
        auto l=makeLabel(text,scale,{x,y},{.5f,.5f});m_mainLayer->addChild(l,3);return l;
    }
    CCLabelBMFont* button(char const* text,float x,float y,float w,SEL_MenuHandler handler){
        auto art=uiButtonArt(w,18.f);
        auto l=makeLabel(text,.28f,{w*.5f,9.f},{.5f,.5f});art->addChild(l);
        auto b=fixedButton(art,this,handler);b->setPosition({x,y});menu->addChild(b);return l;
    }
    void setLine(unsigned i,std::string const& text){
        auto n=lines[i];n->setString(text.c_str());float w=n->getContentSize().width;n->setScale(w>0?std::min(.29f,322.f/w):.29f);
    }
    void redraw(){
        if(graph)graph->removeFromParent();
        graph=CCNode::create();m_mainLayer->addChild(graph,1);
        constexpr float L=15,R=339,B=104,T=192;
        auto bg=CCLayerColor::create({14,18,23,255},R-L,T-B);bg->setPosition({L,B});graph->addChild(bg);
        auto draw=CCDrawNode::create();graph->addChild(draw);
        for(auto& l:lines)l->setString("");
        tab->setString(deathView?"Last death":"Recent");
        auto const& entries=data();
        if(entries.empty()){setLine(0,"No decisions captured - run V3 training first.");return;}
        selected=std::min(selected,entries.size()-1);auto const& d=entries[selected];
        setLine(0,fmt::format("Run {} | {:.2f}% | Tick {} | {} / {}",d.run,d.percent,d.tick,d.dual?fmt::format("{}/{}",dash::modeName(d.mode),dash::modeName(d.mode2)):std::string(dash::modeName(d.mode)),d.chosen?"HOLD":"RELEASE"));
        setLine(1,fmt::format("{} | Planner: {}",dash::reasonName(d.reason),d.planned?"HOLD":"UP"));
        setLine(2,d.valid?fmt::format("Est. {} / {} safe ticks | other {} | not a probability",d.safe,d.horizon,d.other):std::string("Sensor policy only - no valid physics route"));
        setLine(3,fmt::format("Memory risk H {:.2f} / R {:.2f} | {}",d.holdRisk,d.releaseRisk,d.demo==1?(d.reason==dash::DecisionReason::MistakeVeto?"Memory overridden":d.reason==dash::DecisionReason::Practice?"Section matched":"Demo matched"):d.demo==2?"Demo rejected":"No matching demo"));
        setLine(4,fmt::format("X {:.1f} Y {:.1f} VY {:.2f} | Hazard {:.0f}u Solid {:.0f}u",d.x,d.y,d.vy,d.hazard,d.solid));
        if(d.died)setLine(5,fmt::format("P{} {} | Object {} | +{} states, +{} false-safe corrections",d.deadPlayer,d.outcome,d.object,d.newStates,d.newCorrections));
        else if(d.completed)setLine(5,"Attempt completed");
        else setLine(5,fmt::format("Decision {} / {} | Actual may include later replanning",selected+1,entries.size()));
        setLine(6,"Green: chosen | Blue: alternate | White: actual | Purple: P2");
        float xmin=d.x,xmax=d.x+1,ymin=d.y-1,ymax=d.y+1;
        for(auto points:{&d.path,&d.alternative,&d.actual,&d.second,&d.secondAlternative,&d.actual2})for(auto p:*points){
            xmin=std::min(xmin,p.x);xmax=std::max(xmax,p.x);ymin=std::min(ymin,p.y);ymax=std::max(ymax,p.y);
        }
        float dx=std::max(1.f,xmax-xmin),dy=std::max(1.f,ymax-ymin);
        auto project=[&](dash::PPoint p){return CCPoint{L+5+(R-L-10)*(p.x-xmin)/dx,B+5+(T-B-10)*(p.y-ymin)/dy};};
        for(int i=1;i<4;++i){float y=B+(T-B)*i/4.f;draw->drawSegment({L,y},{R,y},.35f,{.18f,.22f,.27f,1.f});}
        auto path=[&](std::vector<dash::PPoint> const& pts,ccColor4F c){
            for(std::size_t i=1;i<pts.size();++i)draw->drawSegment(project(pts[i-1]),project(pts[i]),.8f,c);
            if(!pts.empty())draw->drawDot(project(pts.back()),1.7f,c);
        };
        path(d.alternative,{.3f,.55f,.95f,.85f});path(d.secondAlternative,{.3f,.55f,.95f,.45f});
        path(d.path,{.28f,.94f,.53f,1.f});path(d.second,{.72f,.45f,.95f,1.f});
        path(d.actual,{.95f,.95f,.98f,1.f});path(d.actual2,{.95f,.73f,1.f,1.f});
        if(d.died){auto const& pts=d.deadPlayer==2?d.actual2:d.actual;if(!pts.empty()){auto p=project(pts.back());draw->drawSegment({p.x-3,p.y-3},{p.x+3,p.y+3},1.3f,{1,.25f,.25f,1});draw->drawSegment({p.x-3,p.y+3},{p.x+3,p.y-3},1.3f,{1,.25f,.25f,1});}}
    }
    void step(int n){
        auto count=data().size();if(!count)return;
        selected=static_cast<std::size_t>(std::clamp<long long>(static_cast<long long>(selected)+n,0,static_cast<long long>(count)-1));redraw();
    }
    void prev(CCObject*){step(-1);}void next(CCObject*){step(1);}
    void back10(CCObject*){step(-10);}void ahead10(CCObject*){step(10);}
    void latest(CCObject*){if(!data().empty())selected=data().size()-1;redraw();}
    void switchTab(CCObject*){deathView=!deathView;selected=data().empty()?0:data().size()-1;redraw();}
    void onLive(CCObject*){if(toggleLive)live->setString(toggleLive()?"Live ON":"Live OFF");}
    bool init(std::vector<dash::DecisionFrame> a,std::vector<dash::DecisionFrame> b,bool enabled,std::function<bool()> callback){
        if(!Popup::init(W,H))return false;
        m_bgSprite->setVisible(false);uiFrame(m_mainLayer,W,H);
        setTitle("Decision Inspector","bigFont.fnt",.49f,19.f);recent=std::move(a);failed=std::move(b);toggleLive=std::move(callback);selected=recent.empty()?0:recent.size()-1;
        uiRect(m_mainLayer,{20,27,35,255},10,10,W-20,H-46);
        uiRect(m_mainLayer,{30,40,50,255},15,42,W-30,54);
        float y[]={215,202,90,77,64,51,98};
        for(unsigned i=0;i<lines.size();++i)lines[i]=label("",W/2,y[i]);
        lines[6]->setColor({180,190,200});
        menu=CCMenu::create();menu->setPosition({0,0});m_mainLayer->addChild(menu,4);
        button("-10",32,30,34,menu_selector(DecisionPopup::back10));button("<",67,30,25,menu_selector(DecisionPopup::prev));
        button(">",96,30,25,menu_selector(DecisionPopup::next));button("+10",131,30,34,menu_selector(DecisionPopup::ahead10));
        button("Latest",177,30,48,menu_selector(DecisionPopup::latest));tab=button("Recent",234,30,60,menu_selector(DecisionPopup::switchTab));
        live=button(enabled?"Live ON":"Live OFF",307,30,70,menu_selector(DecisionPopup::onLive));
        redraw();return true;
    }
public:
    static DecisionPopup* create(std::vector<dash::DecisionFrame> a,std::vector<dash::DecisionFrame> b,bool enabled,std::function<bool()> callback){
        auto p=new DecisionPopup;
        if(p->init(std::move(a),std::move(b),enabled,std::move(callback))){p->autorelease();return p;}
        delete p;return nullptr;
    }
};

class SessionsPopup : public geode::Popup {
    std::array<CCLabelBMFont*,dash::sessionCount> names{},neuroStats{},hybroStats{},predictStats{};
    std::array<CCLayerColor*,dash::sessionCount> rowFaces{},rowAccents{};
    CCLabelBMFont* status=nullptr;
    CCLabelBMFont *clearModeText=nullptr,*clearSlotText=nullptr,*clearAllText=nullptr;
    int confirm=-2;
    unsigned confirmSlot=0;
    std::function<void()> changed;
    DashLearnerLayer* layer(){return activeLayer?static_cast<DashLearnerLayer*>(activeLayer):nullptr;}
    static std::string stats(std::uint64_t attempts,float best){
        return fmt::format("{} / {}",attempts,best<0?std::string("-"):fmt::format("{:.1f}%",best));
    }
    void refresh(){
        auto l=layer();if(!l||!l->canTrain())return;
        if(status)fitLabel(status,366,.23f);
        for(unsigned i=0;i<dash::sessionCount;++i){
            auto s=l->summary(i+1);bool active=s.slot==l->currentSlot();
            auto name=fmt::format("S{} {}",s.slot,active?"ACTIVE":s.slot==1?"Original":(!s.neuroAttempts&&!s.predictAttempts&&!s.hybroAttempts?"Empty":"Saved"));
            if(!s.valid)name=fmt::format("S{} ERROR",s.slot);
            rowFaces[i]->setColor(active?ccColor3B{28,56,51}:i%2?ccColor3B{29,39,50}:ccColor3B{34,45,57});
            rowAccents[i]->setColor(active?ccColor3B{112,229,158}:ccColor3B{64,86,106});
            names[i]->setString(name.c_str());
            auto nw=names[i]->getContentSize().width;names[i]->setScale(nw>0?std::min(.25f,66.f/nw):.25f);
            names[i]->setColor(active?ccColor3B{125,245,142}:s.valid?ccColor3B{240,240,240}:ccColor3B{255,110,110});
            neuroStats[i]->setString(s.valid?stats(s.neuroAttempts,s.neuroBest).c_str():"Cannot read");
            hybroStats[i]->setString(s.valid?stats(s.hybroAttempts,s.hybroBest).c_str():"Error");
            predictStats[i]->setString(s.valid?stats(s.predictAttempts,s.predictBest).c_str():"Error");
            for(auto n:{neuroStats[i],hybroStats[i],predictStats[i]}){
                auto w=n->getContentSize().width;n->setScale(w>0?std::min(.25f,85.f/w):.28f);
            }
        }
    }
    void cancelClear(){
        confirm=-2;confirmSlot=0;
        if(clearModeText)clearModeText->setString("Clear mode");
        if(clearSlotText)clearSlotText->setString("Clear level");
        if(clearAllText)clearAllText->setString("Clear all");
    }
    void requestClear(bool all,bool global=false){
        auto l=layer();if(!l||!l->canTrain())return;
        int mode=all?-1:static_cast<int>(l->trainingMode());int action=global?-3:mode;
        if(confirm!=action||confirmSlot!=l->currentSlot()){
            cancelClear();confirm=action;confirmSlot=l->currentSlot();
            (global?clearAllText:all?clearSlotText:clearModeText)->setString("Confirm?");
            status->setString((global?fmt::format("Clear S{} on EVERY level? Press again to confirm.",confirmSlot):fmt::format("Clear {} in S{} on this level?",all?"ALL modes":l->trainingLabel(),confirmSlot)).c_str());
            status->setColor({255,152,110});fitLabel(status,366,.23f);return;
        }
        cancelClear();
        if(l->clearSelected(mode,global)){status->setString(global?"All levels in this slot cleared. Backup kept.":"Cleared (local recovery archive kept).");status->setColor({125,245,142});}
        else {status->setString("Clear failed. Check local save files.");status->setColor({255,132,132});}
        if(changed)changed();refresh();
    }
    void onClearMode(CCObject*){requestClear(false);}
    void onClearSlot(CCObject*){requestClear(true);}
    void onClearAll(CCObject*){requestClear(true,true);}
    void onSelect(CCObject* sender){
        cancelClear();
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
        if(!Popup::init(410.f,270.f))return false;
        m_bgSprite->setVisible(false);uiFrame(m_mainLayer,410,270);
        changed=std::move(onChanged);setTitle("Saved training sessions","bigFont.fnt",.49f,19.f);
        uiRect(m_mainLayer,{20,27,35,255},10,10,390,224);
        uiRect(m_mainLayer,{29,41,53,255},16,199,378,22);
        auto header=[&](char const* text,float x){auto n=makeLabel(text,.25f,{x,210.f},{.5f,.5f});n->setColor({166,193,215});m_mainLayer->addChild(n,1);};
        header("Session",60);header("Hybro",144);header("V3",243);header("Neuro",342);
        auto legend=makeLabel("Attempts / normal best",.21f,{205,229},{.5f,.5f});legend->setColor({168,190,211});m_mainLayer->addChild(legend,3);
        auto menu=CCMenu::create();menu->setPosition({0,0});m_mainLayer->addChild(menu,2);
        for(unsigned i=0;i<dash::sessionCount;++i){
            auto art=CCNode::create();art->setContentSize({378.f,23.f});
            uiRect(art,{12,18,25,255},0,0,378,23);
            rowFaces[i]=uiRect(art,{34,45,57,255},1,1,376,21);
            rowAccents[i]=uiRect(art,{64,86,106,255},1,1,3,21);
            for(float x:{80.f,179.f,278.f})uiRect(art,{63,79,96,255},x,4,1,15);
            names[i]=makeLabel("",.25f,{10,11.5f},{0,.5f});art->addChild(names[i]);
            hybroStats[i]=makeLabel("",.25f,{128,11.5f},{.5f,.5f});art->addChild(hybroStats[i]);
            predictStats[i]=makeLabel("",.25f,{227,11.5f},{.5f,.5f});art->addChild(predictStats[i]);
            neuroStats[i]=makeLabel("",.25f,{326,11.5f},{.5f,.5f});art->addChild(neuroStats[i]);
            auto item=fixedButton(art,this,menu_selector(SessionsPopup::onSelect));
            item->setPosition({205.f,186.f-i*25.f});item->setTag(static_cast<int>(i+1));menu->addChild(item);
        }
        uiRect(m_mainLayer,{30,40,50,255},16,14,378,34);
        auto clearButton=[&](char const* name,float x,SEL_MenuHandler fn){
            auto art=uiButtonArt(114,19,true);
            auto label=makeLabel(name,.25f,{57,9.5f},{.5f,.5f});art->addChild(label);
            auto item=fixedButton(art,this,fn);item->setPosition({x,25});menu->addChild(item);
            return label;
        };
        clearModeText=clearButton("Clear mode",83,menu_selector(SessionsPopup::onClearMode));
        clearSlotText=clearButton("Clear level",205,menu_selector(SessionsPopup::onClearSlot));
        clearAllText=clearButton("Clear all",327,menu_selector(SessionsPopup::onClearAll));
        status=makeLabel("Clear all resets this slot across every level.",.23f,{205,42},{.5f,.5f});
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
        CCLabelBMFont* teachText=nullptr;
        CCLabelBMFont* inspectText=nullptr;
        CCLabelBMFont* noclipText=nullptr;
        CCLabelBMFont* autoPracticeText=nullptr;
        CCMenu* inspectMenu=nullptr;
        CCMenuItemSpriteExtra* teachButton=nullptr;
        bool inspecting=false;
        GLubyte backgroundOpacity=255;
        std::vector<std::pair<CCNode*,bool>> hidden;
        ~Fields(){for(auto [node,visible]:hidden)node->release();}
    };

    CCMenuItemSpriteExtra* roundButton(char const* text, CCLabelBMFont*& label, SEL_MenuHandler callback, bool active){
        auto art=uiButtonArt(40,28);
        label=makeLabel(text,.34f,{20,14},{.5f,.5f});
        fitLabel(label,34,.34f);
        label->setColor(active?ccColor3B{125,245,142}:ccColor3B{240,240,240});
        art->addChild(label);
        return fixedButton(art,this,callback);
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
        auto graph=roundButton("Stats",f->graphText,menu_selector(DashLearnerPause::onGraph),false);
        graph->setID("dash-learner-graph"_spr);
        auto sessions=roundButton("Saves",f->sessionText,menu_selector(DashLearnerPause::onSessions),false);
        sessions->setID("dash-learner-sessions"_spr);
        auto visual=roundButton("Vision",f->visualText,menu_selector(DashLearnerPause::onVisual),layer&&layer->showVisuals());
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
        // Separate lower-left controls avoid crowding the native side stack.
        f->inspectMenu=CCMenu::create();f->inspectMenu->setPosition({29.f,24.f});
        f->inspectMenu->setID("dash-learner-inspect-menu"_spr);this->addChild(f->inspectMenu,1500);
        f->teachButton=roundButton("Teach",f->teachText,menu_selector(DashLearnerPause::onTeach),layer&&layer->isTeaching());
        f->teachButton->setID("dash-learner-teach"_spr);f->inspectMenu->addChild(f->teachButton);
        auto art=uiButtonArt(44,28);
        f->inspectText=makeLabel("View",.31f,{22,14},{.5f,.5f});art->addChild(f->inspectText);
        auto inspect=fixedButton(art,this,menu_selector(DashLearnerPause::onInspect));
        inspect->setPosition({44.f,0.f});inspect->setID("dash-learner-inspect"_spr);f->inspectMenu->addChild(inspect);
        auto brainArt=uiButtonArt(44,28);
        brainArt->addChild(makeLabel("Brain",.29f,{22,14},{.5f,.5f}));
        auto brain=fixedButton(brainArt,this,menu_selector(DashLearnerPause::onBrain));brain->setPosition({90.f,0.f});brain->setID("dash-learner-decisions"_spr);f->inspectMenu->addChild(brain);
        auto nc=roundButton("Noclip",f->noclipText,menu_selector(DashLearnerPause::onNoclip),false);
        f->noclipText->setColor(layer&&layer->noclipLearning()?ccColor3B{255,210,90}:ccColor3B{240,240,240});
        nc->setPosition({134.f,0.f});nc->setID("dash-learner-noclip"_spr);f->inspectMenu->addChild(nc);
        auto ap=roundButton("Auto P",f->autoPracticeText,menu_selector(DashLearnerPause::onAutoPractice),layer&&layer->autoPracticeEnabled());
        ap->setPosition({176.f,0.f});ap->setID("dash-learner-auto-practice"_spr);f->inspectMenu->addChild(ap);
    }
    void onAutoPractice(CCObject*){
        auto layer=activeLayer?static_cast<DashLearnerLayer*>(activeLayer):nullptr;if(!layer||!layer->canTrain())return;
        bool enabled=layer->toggleAutoPractice();m_fields->autoPracticeText->setColor(enabled?ccColor3B{125,245,142}:ccColor3B{240,240,240});
        FLAlertLayer::create("Auto Practice",enabled?"ON: V3 / Hybro enters practice after six nearby deaths, queues safe checkpoints and returns to normal after learning beyond the obstacle.":"OFF: practice is controlled manually.","OK")->show();
    }
    void onNoclip(CCObject*){
        auto layer=activeLayer?static_cast<DashLearnerLayer*>(activeLayer):nullptr;if(!layer||!layer->canTrain())return;
        bool enabled=layer->toggleNoclipLearning();auto f=m_fields.self();
        if(f->aiText)f->aiText->setColor({240,240,240});if(f->teachText)f->teachText->setColor({240,240,240});
        if(f->modeText){f->modeText->setString(layer->modeButton());fitLabel(f->modeText,34,.34f);}
        if(f->noclipText)f->noclipText->setColor(enabled?ccColor3B{255,210,90}:ccColor3B{240,240,240});
        FLAlertLayer::create("Noclip learning",enabled?"Learning-only mode ON. Enable your own noclip separately. Unsafe sections are excluded and no full wins are recorded.":"Learning-only mode OFF. Normal scoring resumes on the next attempt.","OK")->show();
    }
    void onBrain(CCObject*){
        auto layer=activeLayer?static_cast<DashLearnerLayer*>(activeLayer):nullptr;
        if(!layer||!layer->canTrain()){FLAlertLayer::create("Decision Inspector","Open a local classic editor level.","OK")->show();return;}
        auto popup=DecisionPopup::create(layer->recentDecisions(),layer->failedDecisions(),layer->liveInspector(),[layer](){return activeLayer==layer&&layer->toggleLiveInspector();});
        if(popup)popup->show();
    }
    void onTeach(CCObject*){
        auto f=m_fields.self();auto layer=activeLayer?static_cast<DashLearnerLayer*>(activeLayer):nullptr;
        if(!layer||!layer->canTrain()){FLAlertLayer::create("Manual teaching","Open a local classic editor level.","OK")->show();return;}
        bool teaching=layer->toggleTeaching();
        f->teachText->setColor(teaching?ccColor3B{125,245,142}:ccColor3B{240,240,240});
        f->modeText->setString(layer->modeButton());fitLabel(f->modeText,34,.34f);f->modeText->setColor({125,245,142});
        f->aiText->setColor({240,240,240});
    }
    void onInspect(CCObject*){
        auto f=m_fields.self();auto layer=activeLayer?static_cast<DashLearnerLayer*>(activeLayer):nullptr;
        if(!layer||!layer->canTrain())return;
        if(f->inspecting){
            for(auto [node,visible]:f->hidden){if(node->getParent()==this)node->setVisible(visible);node->release();}
            f->hidden.clear();
            if(auto bg=dynamic_cast<CCLayerColor*>(this))bg->setOpacity(f->backgroundOpacity);
            f->teachButton->setVisible(true);f->inspectText->setString("View");f->inspecting=false;return;
        }
        if(!layer->hasVisualSnapshot()){FLAlertLayer::create("Inspect","Select V3, play, then pause to capture a frame.","OK")->show();return;}
        layer->setVisuals(true);f->visualText->setColor({125,245,142});
        if(auto bg=dynamic_cast<CCLayerColor*>(this)){f->backgroundOpacity=bg->getOpacity();bg->setOpacity(0);}
        auto children=this->getChildren();
        if(children)for(unsigned i=0;i<children->count();++i){
            auto child=static_cast<CCNode*>(children->objectAtIndex(i));if(child==f->inspectMenu)continue;
            child->retain();f->hidden.push_back({child,child->isVisible()});child->setVisible(false);
        }
        f->inspectMenu->setVisible(true);f->teachButton->setVisible(false);f->inspectText->setString("Back");f->inspecting=true;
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
            auto f=m_fields.self();if(f->aiText)f->aiText->setColor({240,240,240});if(f->teachText)f->teachText->setColor({240,240,240});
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
        if(f->modeText){f->modeText->setString(layer->modeButton());fitLabel(f->modeText,34,.34f);f->modeText->setColor(ex?ccColor3B{125,245,142}:ccColor3B{240,240,240});}
        if(f->aiText)f->aiText->setColor({240,240,240});if(f->teachText)f->teachText->setColor({240,240,240});
    }

    void onResume(CCObject* sender){
        auto layer=activeLayer?static_cast<DashLearnerLayer*>(activeLayer):nullptr;
        PauseLayer::onResume(sender);
        if(layer&&activeLayer==layer)layer->trainingResumed();
    }
    void onAI(CCObject* sender) {
        auto f=m_fields.self();
        auto layer=activeLayer ? static_cast<DashLearnerLayer*>(activeLayer):nullptr;
        if(!layer || !layer->canTrain()){
            FLAlertLayer::create("Dash Learner","Open a local editor classic level to train.","OK")->show();
            return;
        }
        if(layer->isArmed()){
            layer->stopTraining("Stopped");
            if(f->aiText)f->aiText->setColor({240,240,240});
            return;
        }
        if(layer->armTraining()){
            // Same native action as the pause-menu restart button. No extra click required.
            if(layer->partialMode())this->onResume(sender);else this->onRestart(sender);
        }
    }
};
