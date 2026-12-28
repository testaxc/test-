#include <Geode/Geode.hpp>
#include <Geode/modify/PlayLayer.hpp>
#include <Geode/binding/GJGameLevel.hpp>
#include <Geode/binding/GJBaseGameLayer.hpp>
#include <Geode/binding/PlayerObject.hpp>
#include <Geode/binding/LevelSettingsObject.hpp>
#include <Geode/binding/UILayer.hpp>
#include <Geode/ui/GeodeUI.hpp>
#include "Learner.hpp"

using namespace geode::prelude;

class $modify(DashLearnerLayer, PlayLayer) {
    struct Fields {
        dash::Learner learner;
        bool armed=false, ready=false, held=false;
        dash::Tick origin=0, tick=0;
        double elapsed=0, hudDelay=0;
        float peak=0;
        CCLabelBMFont* hud=nullptr;
        CCLabelBMFont* button=nullptr;
        std::filesystem::path savePath;
        std::string message="Idle | click TRAIN then restart";
    };

    bool eligible() {
        // Deliberately limited to local editor levels, normal mode, single-player classic.
        return m_level && m_level->m_levelType == GJLevelType::Editor &&
            m_levelSettings && !m_levelSettings->m_platformerMode &&
            !m_levelSettings->m_twoPlayerMode && !m_isPracticeMode;
    }

    bool init(GJGameLevel* level, bool useReplay, bool dontCreateObjects) {
        if (!PlayLayer::init(level,useReplay,dontCreateObjects)) return false;
        if(!eligible() || useReplay) return true;
        auto f=m_fields.self();
        auto key=dash::hashLevel(level->m_levelString.c_str());
        f->savePath=Mod::get()->getSaveDir()/fmt::format("level-{:016x}.brain",key);
        f->learner.load(f->savePath);
        auto screen=CCDirector::sharedDirector()->getWinSize();
        auto parent=m_uiLayer ? static_cast<CCNode*>(m_uiLayer):static_cast<CCNode*>(this);
        auto hud=CCLabelBMFont::create("Dash Learner","bigFont.fnt");
        hud->setScale(.34f);
        hud->setAnchorPoint({0.f,1.f});
        hud->setPosition({7.f,screen.height-38.f});
        parent->addChild(hud,1000);
        f->hud=hud;
        auto menu=CCMenu::create();
        menu->setPosition({0.f,0.f});
        auto label=CCLabelBMFont::create("TRAIN","bigFont.fnt");
        label->setScale(.48f);
        auto train=CCMenuItemSpriteExtra::create(label,this,menu_selector(DashLearnerLayer::toggleTrainer));
        train->setPosition({screen.width-48.f,screen.height-42.f});
        menu->addChild(train);
        parent->addChild(menu,1001);
        f->button=label;
        f->ready=true;
        refreshHud();
        return true;
    }

    void sendButton(bool down) {
        auto f=m_fields.self();
        if(f->held==down)return;
        f->held=down;
        // Native jump button (player one). No keyboard or screen capture.
        this->handleButton(down,1,true);
    }

    void persist() {
        auto f=m_fields.self();
        if(!f->savePath.empty() && !f->learner.save(f->savePath))
            log::warn("Dash Learner: could not save brain");
    }

    void stopTraining(std::string message) {
        auto f=m_fields.self();
        f->armed=false;f->learner.abort();sendButton(false);
        f->message=std::move(message);persist();refreshHud();
    }

    void toggleTrainer(CCObject*) {
        auto f=m_fields.self();
        if(f->armed){stopTraining("Stopped");return;}
        if(!eligible()){f->message="Local single-player classic only";refreshHud();return;}
        f->armed=true;f->message="Armed: restart level";
        refreshHud();
    }

    void refreshHud() {
        auto f=m_fields.self();
        if(!f->hud)return;
        auto& l=f->learner;
        std::string text=fmt::format(
            "DASH LEARNER | {}\nAttempt {}  Deaths {}  Wins {}\nNow {:.2f}%  {:.2f}s   Best {:.2f}%\nLast {:.2f}% / {:.2f}s   Jumps {}",
            f->message,l.attempts,l.deaths,l.wins,f->peak,f->elapsed,
            std::max(0.f,l.best.percent),std::max(0.f,l.last.percent),l.last.seconds,l.candidate.size());
        f->hud->setString(text.c_str());
        if(f->button)f->button->setString(f->armed?"STOP":"TRAIN");
    }

    void resetLevel() {
        auto f=m_fields.self();
        if(f->ready){
            sendButton(false);f->learner.abort();
        }
        PlayLayer::resetLevel();
        if(!f->ready)return;
        f->peak=0;f->elapsed=0;f->tick=0;
        if(f->armed && eligible()){
            f->origin=static_cast<dash::Tick>(m_gameState.m_currentProgress);
            f->learner.begin();f->message="Evolving jump timings";
        }else if(f->armed){stopTraining("Unsupported level mode");}
        refreshHud();
    }

    void postUpdate(float dt) {
        PlayLayer::postUpdate(dt);
        auto f=m_fields.self();
        if(!f->ready)return;
        f->hudDelay+=std::max(0.f,dt);
        if(f->armed && !eligible()){stopTraining("Unsupported level mode");return;}
        if(f->learner.running && m_player1 && !m_player1->m_isDead && !m_isPaused){
            f->tick=std::max<dash::Tick>(0,static_cast<dash::Tick>(m_gameState.m_currentProgress)-f->origin);
            f->elapsed=std::max(0.,static_cast<double>(m_attemptTime));
            f->peak=std::max(f->peak,static_cast<float>(getCurrentPercent()));
            // Geode's gameplay state advances independently of rendered FPS.
            sendButton(f->learner.buttonAt(f->tick));
        }
        if(f->hudDelay>=.10){f->hudDelay=0;refreshHud();}
    }

    void destroyPlayer(PlayerObject* player, GameObject* object) {
        auto f=m_fields.self();
        bool candidate=f->ready && f->learner.running && player && player==m_player1 && !player->m_isDead;
        if(candidate){
            f->peak=std::max(f->peak,static_cast<float>(getCurrentPercent()));
            f->tick=std::max<dash::Tick>(0,static_cast<dash::Tick>(m_gameState.m_currentProgress)-f->origin);
            f->elapsed=std::max(0.,static_cast<double>(m_attemptTime));
        }
        PlayLayer::destroyPlayer(player,object);
        if(candidate && player->m_isDead && f->learner.running){
            sendButton(false);
            bool improved=f->learner.finish({f->peak,f->tick,f->elapsed},false);
            f->message=improved?"New best | evolving":"Death | trying mutation";
            persist();refreshHud();
        }
    }

    void levelComplete() {
        auto f=m_fields.self();
        if(f->ready && f->learner.running){
            f->peak=100;f->elapsed=std::max(0.,static_cast<double>(m_attemptTime));
            f->tick=std::max<dash::Tick>(0,static_cast<dash::Tick>(m_gameState.m_currentProgress)-f->origin);
            sendButton(false);f->learner.finish({100,f->tick,f->elapsed},true);
            f->armed=false;f->message="Completed | training stopped";persist();refreshHud();
        }
        PlayLayer::levelComplete();
    }

    void pauseGame(bool unfocused) {
        auto f=m_fields.self();
        if(f->ready && f->learner.running){
            sendButton(false);f->learner.abort();
            f->message="Paused | restart to resume";persist();refreshHud();
        }
        PlayLayer::pauseGame(unfocused);
    }

    void onQuit() {
        auto f=m_fields.self();
        if(f->ready){sendButton(false);f->learner.abort();persist();f->ready=false;}
        PlayLayer::onQuit();
    }
};
