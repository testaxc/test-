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
#include "Learner.hpp"
#include "Neuro.hpp"

using namespace geode::prelude;

namespace {
    // Gameplay, pause and command hooks all run on the game thread.
    PlayLayer* activeLayer = nullptr;
    constexpr float panelWidth=178.f;
    constexpr float panelHeight=96.f;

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
        dash::SensorMap sensors;
        dash::Sense sense;
        bool experimental=true;
        bool armed=false, ready=false, held=false;
        dash::Tick origin=0, tick=0;
        double elapsed=0, hudDelay=0;
        float peak=0;
        std::uint64_t pulses=0;
        CCLayerColor* panel=nullptr;
        CCLabelBMFont* title=nullptr;
        std::array<CCLabelBMFont*,7> values{};
        std::filesystem::path savePath, neuroPath;
        std::string message="Idle";
    };

    bool eligible() {
        return m_level && m_level->m_levelType == GJLevelType::Editor &&
            m_levelSettings && !m_levelSettings->m_platformerMode &&
            !m_levelSettings->m_twoPlayerMode && !m_isPracticeMode;
    }
    bool isArmed(){return m_fields->armed;}
    bool canTrain(){return m_fields->ready && eligible();}
    bool isExperimental(){return m_fields->experimental;}
    bool running(){auto f=m_fields.self();return f->experimental?f->neuro.running:f->learner.running;}
    void abortEpisode(){auto f=m_fields.self();f->learner.abort();f->neuro.abort();}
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
        f->experimental=!f->experimental;
        refreshHud();
    }
    bool finishEpisode(bool success){
        auto f=m_fields.self();
        dash::Score score{f->peak,f->tick,f->elapsed};
        return f->experimental ? f->neuro.finish(score,success):f->learner.finish(score,success);
    }

    bool init(GJGameLevel* level, bool useReplay, bool dontCreateObjects) {
        if(!PlayLayer::init(level,useReplay,dontCreateObjects))return false;
        activeLayer=this;
        if(!eligible() || useReplay)return true;
        auto f=m_fields.self();
        auto key=dash::hashLevel(level->m_levelString.c_str());
        f->savePath=Mod::get()->getSaveDir()/fmt::format("level-{:016x}-v031.brain",key);
        f->learner.load(f->savePath);
        f->neuroPath=Mod::get()->getSaveDir()/fmt::format("level-{:016x}-neuro1.brain",key);
        f->neuro.load(f->neuroPath);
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
        char const* names[]={"Attempt","Deaths / wins","Progress / best","Time / last","Inputs sent","Sensor hazard","Action / mode"};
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

    void persist() {
        auto f=m_fields.self();
        if(!f->savePath.empty() && !f->learner.save(f->savePath))
            log::warn("Dash Learner: could not save brain");
        if(!f->neuroPath.empty() && !f->neuro.save(f->neuroPath))
            log::warn("Dash Learner: could not save neuro brain");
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
        return fmt::format("Mode: {}",f->experimental?"NEURO":"TIMING");
    }

    void refreshHud() {
        auto f=m_fields.self();
        if(!f->panel)return;
        f->panel->setVisible(f->armed && !m_isPaused);
        if(!f->armed)return;
        auto& l=f->learner;auto& n=f->neuro;bool ex=f->experimental;
        auto title=fmt::format("{} | {}",ex?"NEURO":"TIMING",f->message);
        f->title->setString(title.c_str());
        f->title->setScale(.29f);
        if(f->title->getContentSize().width*.29f>panelWidth-16.f)
            f->title->setScale((panelWidth-16.f)/f->title->getContentSize().width);
        auto best=ex?n.best:l.best;auto last=ex?n.last:l.last;
        auto distance=ex?(f->sense.hazardDistance>=299.f?std::string("Clear"):fmt::format("{:.0f}u",f->sense.hazardDistance)):std::string("-");
        std::array<std::string,7> rows={
            fmt::format("{}",ex?n.attempts:l.attempts),
            fmt::format("{} / {}",ex?n.deaths:l.deaths,ex?n.wins:l.wins),
            fmt::format("{:.1f}% / {:.1f}%",f->peak,std::max(0.f,best.percent)),
            fmt::format("{:.2f}s / {:.2f}s",f->elapsed,last.seconds),
            fmt::format("{}",f->pulses),
            distance,
            fmt::format("{} / {}",f->held?"HOLD":"UP",dash::modeName(playerMode()))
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
            if(f->experimental){indexSensors();f->neuro.begin();f->sense={};}
            else f->learner.begin();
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
        if(f->experimental){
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

    void postUpdate(float dt) {
        PlayLayer::postUpdate(dt);
        auto f=m_fields.self();if(!f->ready)return;
        f->hudDelay+=std::max(0.f,dt);
        if(f->hudDelay>=.10){f->hudDelay=0;refreshHud();}
    }

    void destroyPlayer(PlayerObject* player, GameObject* object) {
        auto f=m_fields.self();
        bool candidate=f->ready && running() && player && player==m_player1 && !player->m_isDead;
        if(candidate){
            f->peak=std::max(f->peak,static_cast<float>(getCurrentPercent()));
            f->tick=std::max<dash::Tick>(0,static_cast<dash::Tick>(m_gameState.m_currentProgress)-f->origin);
            f->elapsed=std::max(0.,static_cast<double>(m_attemptTime));
        }
        PlayLayer::destroyPlayer(player,object);
        if(candidate && player->m_isDead && running()){
            sendButton(false);
            bool improved=finishEpisode(false);
            f->message=improved?"NEW BEST":"RETRYING";
            persist();refreshHud();
        }
    }

    void levelComplete() {
        auto f=m_fields.self();
        if(f->ready && running()){
            f->peak=100;f->elapsed=std::max(0.,static_cast<double>(m_attemptTime));
            f->tick=std::max<dash::Tick>(0,static_cast<dash::Tick>(m_gameState.m_currentProgress)-f->origin);
            sendButton(false);finishEpisode(true);
            f->armed=false;f->message="COMPLETE";persist();refreshHud();
        }
        PlayLayer::levelComplete();
    }

    void pauseGame(bool unfocused) {
        auto f=m_fields.self();
        if(f->ready){
            if(f->panel)f->panel->setVisible(false);
            if(running()){
                sendButton(false);abortEpisode();f->message="RESTART TO TRAIN";persist();
            }
        }
        PlayLayer::pauseGame(unfocused);
    }

    void onQuit() {
        auto f=m_fields.self();
        if(f->ready){sendButton(false);abortEpisode();persist();f->ready=false;}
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

class $modify(DashLearnerPause, PauseLayer) {
    struct Fields {
        CCLabelBMFont* aiText=nullptr;
        CCLabelBMFont* modeText=nullptr;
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
        bool ex=!layer || layer->isExperimental();
        auto button=roundButton("AI",f->aiText,menu_selector(DashLearnerPause::onAI),armed);
        button->setID("dash-learner-button"_spr);
        auto mode=roundButton(ex?"N":"T",f->modeText,menu_selector(DashLearnerPause::onMode),ex);
        mode->setID("dash-learner-mode"_spr);
        auto menu=dynamic_cast<CCMenu*>(this->getChildByID("right-button-menu"));
        if(menu && menu->getLayout()){
            menu->addChild(button);menu->addChild(mode);menu->updateLayout();
        }else{
            auto screen=CCDirector::sharedDirector()->getWinSize();
            auto fallback=CCMenu::create();
            fallback->setPosition({screen.width-26.f,screen.height-110.f});
            fallback->addChild(button);mode->setPosition({0.f,-36.f});fallback->addChild(mode);
            this->addChild(fallback,100);
        }
    }

    void onMode(CCObject*) {
        auto f=m_fields.self();
        auto layer=activeLayer ? static_cast<DashLearnerLayer*>(activeLayer):nullptr;
        if(!layer || !layer->canTrain())return;
        layer->toggleMode();bool ex=layer->isExperimental();
        if(f->modeText){f->modeText->setString(ex?"N":"T");f->modeText->setColor(ex?ccColor3B{125,245,142}:ccColor3B{240,240,240});}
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
