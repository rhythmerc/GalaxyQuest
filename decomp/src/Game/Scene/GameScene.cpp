#include "Game/Scene/GameScene.hpp"
#include "Game/Player/MarioAccess.hpp"
#include "Game/LiveActor/HitSensor.hpp"
#include "Game/Player/MarioActor.hpp"
#include "Game/Player/Mario.hpp"
#include "Game/AudioLib/AudSceneMgr.hpp"
#include "Game/AudioLib/AudWrap.hpp"
#include "Game/LiveActor/AllLiveActorGroup.hpp"
#include "Game/LiveActor/Nerve.hpp"
#include "Game/Map/LightFunction.hpp"
#include "Game/Map/SleepControllerHolder.hpp"
#include "Game/Map/StageSwitch.hpp"
#include "Game/MapObj/StarPieceDirector.hpp"
#include "Game/NPC/EventDirector.hpp"
#include "Game/NPC/NPCFunction.hpp"
#include "Game/NPC/TalkDirector.hpp"
#include "Game/Scene/GameSceneFunction.hpp"
#include "Game/Scene/GameScenePauseControl.hpp"
#include "Game/Scene/GameSceneScenarioOpeningCameraState.hpp"
#include "Game/Scene/SceneFunction.hpp"
#include "Game/Scene/SceneNameObjMovementController.hpp"
#include "Game/Scene/SceneObjHolder.hpp"
#include "Game/Screen/CometRetryButton.hpp"
#include "Game/Screen/GamePauseSequence.hpp"
#include "Game/Screen/GameStageClearSequence.hpp"
#include "Game/Screen/LensFlare.hpp"
#include "Game/Screen/MoviePlayingSequence.hpp"
#include "Game/Screen/OdhConverter.hpp"
#include "Game/Screen/ScreenAlphaCapture.hpp"
#include "Game/System/GalaxyMapController.hpp"
#include "Game/System/GameSequenceFunction.hpp"
#include "Game/System/GameSystem.hpp"
#include "Game/Util/SingletonHolder.hpp"
#include "Game/System/GameSystemSceneController.hpp"
#include "Game/Scene/ScenarioSelectScene.hpp"
#include "Game/Camera/CameraDirector.hpp"
#ifdef TARGET_PC
#include "Game/Camera/Camera.hpp"
#include "Game/Camera/CameraHolder.hpp"
#include "Game/Camera/CameraManEvent.hpp"
#include "Game/Camera/CameraManGame.hpp"
#include "Game/Camera/CameraManPause.hpp"
#include "Game/Camera/CameraManSubjective.hpp"
#include "Game/Camera/CameraParamChunk.hpp"
#include "Game/Camera/CameraParamChunkID.hpp"
#include "Game/AreaObj/AreaForm.hpp"
#include "Game/AreaObj/AreaObj.hpp"
#include "Game/AreaObj/CubeCamera.hpp"
#include "Game/Scene/VrCameraTweaks.hpp"
#include "Game/Camera/CameraParamChunkHolder.hpp"
#include "Game/Camera/CameraParamChunkID.hpp"
#include "Game/Util/AreaObjUtil.hpp"
#endif
#include "Game/System/StarPointerOnOffController.hpp"
#include "Game/Camera/CameraPoseParam.hpp"
#ifdef TARGET_PC
#include "port/replay.h"
#include "port/test_director.h"
#include "Game/Util/GravityUtil.hpp"
#include "Game/Gravity/GravityInfo.hpp"
#include "Game/Gravity/PointGravity.hpp"
#include "Game/Gravity/ConeGravity.hpp"
#include "Game/Gravity/CubeGravity.hpp"
#include "Game/Gravity/DiskGravity.hpp"
#include "Game/Gravity/DiskTorusGravity.hpp"
#include "Game/Gravity/ParallelGravity.hpp"
#include "Game/Gravity/SegmentGravity.hpp"
#include "Game/Gravity/WireGravity.hpp"
#include "Game/Demo/DemoDirector.hpp"
#include "Game/Demo/DemoFunction.hpp"
#endif
#include "Game/Util/CameraUtil.hpp"
#include "Game/Util/DemoUtil.hpp"
#include "Game/Util/DrawUtil.hpp"
#include "Game/Util/EventUtil.hpp"
#include "Game/Util/FileUtil.hpp"
#include "Game/Util/GamePadUtil.hpp"
#include "Game/Util/JMapIdInfo.hpp"
#include "Game/Util/LightUtil.hpp"
#include "Game/Util/MapUtil.hpp"
#include "Game/Util/NerveUtil.hpp"
#include "Game/Util/PlayerUtil.hpp"
#include "Game/Util/SceneUtil.hpp"
#include "Game/Util/ScreenUtil.hpp"
#include "Game/Util/SequenceUtil.hpp"
#include "Game/Util/SoundUtil.hpp"
#include "Game/Util/StarPointerUtil.hpp"
#include "Game/Util/StringUtil.hpp"
#include "Game/Util/SystemUtil.hpp"
#include <JSystem/J3DGraphBase/J3DSys.hpp>

namespace {
    CometRetryButton* getCometRetryButton() {
        return MR::getSceneObj< CometRetryButton >(SceneObj_CometRetryButton);
    }
};  // namespace

namespace NrvGameScene {
    NEW_NERVE(GameSceneScenarioOpeningCamera, GameScene, ScenarioOpeningCamera);
    NEW_NERVE(GameSceneScenarioStarter, GameScene, ScenarioStarter);
    NEW_NERVE(GameSceneAction, GameScene, SceneAction);
    NEW_NERVE(GameScenePauseMenu, GameScene, PauseMenu);
    NEW_NERVE(GameScenePowerStarGet, GameScene, PowerStarGet);
    NEW_NERVE(GameSceneGrandStarGet, GameScene, GrandStarGet);
    NEW_NERVE(GameSceneGameOver, GameScene, GameOver);
    NEW_NERVE(GameSceneCometRetryAfterMiss, GameScene, CometRetryAfterMiss);
    NEW_NERVE(GameSceneSaveAfterGameOver, GameScene, SaveAfterGameOver);
    NEW_NERVE(GameScenePlayMovie, GameScene, PlayMovie);
    NEW_NERVE(GameSceneTimeUp, GameScene, TimeUp);
    NEW_NERVE(GameSceneGalaxyMap, GameScene, GalaxyMap);
    NEW_NERVE(GameSceneStaffRoll, GameScene, StaffRoll);
};  // namespace NrvGameScene

GameScene::GameScene()
    : Scene("GameScene"), _14(0), mScenarioCamera(nullptr), mPauseCtrl(nullptr), mPauseSeq(nullptr), mStageClearSeq(nullptr), mDraw3D(true), _29(1) {
}

GameScene::~GameScene() {
    MR::destroySceneMessage();
    NPCFunction::deleteNPCData();
    MR::onStarPointerSceneOut();
}

void GameScene::init() {
    SceneFunction::createHioBasicNode(this);
    SceneFunction::startStageFileLoad();
    MR::requestChangeArchivePlayer(MR::isPlayerLuigi() == false);
    initNerve(GET_NERVE(GameScene, GameSceneScenarioOpeningCamera));
    SceneFunction::initForNameObj();
    SceneFunction::initForLiveActor();
    initEffect();
    MR::createSceneObj(SceneObj_CameraContext);
    MR::createSceneObj(SceneObj_NameObjGroup);
    MR::createSceneObj(SceneObj_PlanetGravityManager);
    MR::createSceneObj(SceneObj_MarioHolder);
    MR::createSceneObj(SceneObj_AudCameraWatcher);
    MR::createSceneObj(SceneObj_AudEffectDirector);
    MR::createSceneObj(SceneObj_AudBgmConductor);
    MR::createSceneObj(SceneObj_ResourceShare);
    MR::createSceneObj(SceneObj_EventSequencer);
    MR::createSceneObj(SceneObj_ScenePlayingResult);
    MR::createSceneObj(SceneObj_FurDrawManager);
    MR::createSceneObj(SceneObj_PlacementStateChecker);
    MR::createScreenAlphaSceneObj(0, 1.0f);
    MR::createSceneObj(SceneObj_GroupCheckManager);
    MR::createSceneObj(SceneObj_CinemaFrame);
    MR::createSceneObj(SceneObj_PlanetMapCreator);

    if (MR::isStageEpilogueDemo()) {
        MR::createSceneObj(SceneObj_StaffRoll);
    }

    if (MR::isStageEpilogueDemo() || GameSequenceFunction::isNeedMoviePlayerForStorySequenceEvent()) {
        MR::createMoviePlayingSequence();
    }

    SceneFunction::waitDoneStageFileLoad();
    MR::waitEndChangeArchivePlayer();
    SceneFunction::startActorFileLoadCommon();
    MR::suspendAsyncExecuteThread("\x83\x56\x81\x5b\x83\x93\x8f\x89\x8a\xfa\x89\xbb");

    if (!MR::isScenarioDecided()) {
        MR::receiveAllRequestedFile();
    } else {
        SceneFunction::initAfterScenarioSelected();
        NPCFunction::createNPCData();
        SceneFunction::startActorFileLoadScenario();
        MR::createSceneObj(SceneObj_EventDirector);
        MR::initSceneMessage();
        MR::createSceneObj(SceneObj_CameraDirector);
        MR::createSceneObj(SceneObj_GameSceneLayoutHolder);
        MR::createSceneObj(SceneObj_StarPieceDirector);
        MR::createSceneObj(SceneObj_SceneWipeHolder);
        MR::createSceneObj(SceneObj_NamePosHolder);
        MR::createSceneObj(SceneObj_InformationObserver);

        if (MR::isGalaxyAnyCometAppearInCurrentStage()) {
            MR::createSceneObj(SceneObj_CometRetryButton);
        }

        LightFunction::initLightData();
        initSequences();
        SceneFunction::startActorPlacement();
        GameSceneFunction::loadScenarioWaveData();
        MR::createStarPiece();
        MR::completeCameraParameters();
        MR::initStarPointerGameScene();
        MR::initEventSystemAfterPlacement();
        MR::endInitLiveActorSystemInfo();
        MR::setInitializeStateAfterPlacement();
        MR::callMethodAllSceneNameObj(&NameObj::initAfterPlacement);
        SleepControlFunc::initSyncSleepController();

        while (!GameSceneFunction::isLoadDoneScenarioWaveData()) {
#ifdef TARGET_PC
            // Let interrupts in (see MR::waitEndChangeArchivePlayer).
            port_host_sleep_ns(200000);
            port_irq_poll();
#endif
        }
    }
}

void GameScene::start() {
    AudWrap::getSceneMgr()->startScene();

    if (MR::isGlobalTimerEnd()) {
        MR::forceCloseWipeCircle();
    } else if (!MR::hasRetryGalaxySequence()) {
        startStagePlayFirst();
    } else {
        startStagePlayRetry();
    }
}

void GameScene::update() {
#ifdef TARGET_PC
    {
        // What holding A would skip now (see port_skip_context).
        s32 skipKind = PORT_SKIP_NONE;
        if (isPlayMovie()) {
            skipKind = PORT_SKIP_MOVIE;
        } else if (isNerve(GET_NERVE(GameScene, GameSceneScenarioOpeningCamera))) {
            skipKind = PORT_SKIP_OPENING;
        } else if (isNerve(GET_NERVE(GameScene, GameSceneScenarioStarter))) {
            skipKind = PORT_SKIP_STARTER;
        } else if (MR::isDemoActive()) {
            skipKind = PORT_SKIP_DEMO;
        } else if (MR::isSystemTalking()) {
            skipKind = PORT_SKIP_TALK;  // most people's talk is no cutscene
        }
        port_skip_context(skipKind);
    }
#endif
    mPauseCtrl->updateNerve();
    updateNerve();
#ifdef TARGET_PC
    // Test milestones (port/test_director.h): gameplay starts.
    port_test_scene_frame(this, isNerve(GET_NERVE(GameScene, GameSceneAction)) && !MR::isStageFileSelect() && !MR::isDemoActive(),
                          MR::getCurrentStageName(), MR::getCurrentScenarioNo());
    {
        // Debug: PETARI_STAGE="Galaxy[:scenario]" enters that galaxy once
        // ordinary gameplay has run for two seconds (for testing levels);
        // "@Galaxy" goes through its scenario select instead.
        static int sGameplayFrames = 0;
        static bool sJumped = false;
        const char* stage = getenv("PETARI_STAGE");
        if (!sJumped && stage && *stage && isNerve(GET_NERVE(GameScene, GameSceneAction)) && !MR::isStageFileSelect() && !MR::isDemoActive()) {
            if (++sGameplayFrames >= 120) {
                static char name[64];
                snprintf(name, sizeof(name), "%s", stage);
                s32 scenario = 1;
                if (char* colon = strchr(name, ':')) {
                    *colon = 0;
                    scenario = atoi(colon + 1);
                }
                sJumped = true;
                if (name[0] == '@') {
                    // "@Galaxy": through its scenario select, as a dome's
                    // galaxy choice goes (Mario flying to the galaxy, then
                    // its stars to choose from).
                    OSReport("port: scenario select of %s\n", name + 1);
                    MR::requestStartScenarioSelect(name + 1);
                } else {
                    OSReport("port: jumping to %s scenario %d\n", name, (int)scenario);
                    MR::requestChangeStageInGameMoving(name, scenario);
                }
            }
        }
    }
    {
        // Debug: PETARI_WARP="<t>:<x>,<y>,<z>;..." puts the player at each
        // of those world positions at time spec <t> (port/test_director.h:
        // seconds since boot, or e.g. "play+2").
        static int sWarpsDone = 0;
        static const char* warps = getenv("PETARI_WARP");
        if (warps && *warps && isNerve(GET_NERVE(GameScene, GameSceneAction))) {
            s32 index = 0;
            for (const char* p = warps; p != nullptr; index++) {
                const char* rest = p;
                f64 t = port_test_spec_ms(p, &rest);
                f32 x, y, z;
                if (t == -2.0 || sscanf(rest, ":%f,%f,%f", &x, &y, &z) != 3) {
                    break;
                }
                if (index >= sWarpsDone) {
                    if (t < 0.0 || port_test_now_ms() < t) {
                        break;
                    }
                    OSReport("port: warping the player to %.0f %.0f %.0f\n", x, y, z);
                    MR::setPlayerPos(TVec3f(x, y, z));
                    sWarpsDone = index + 1;
                }
                p = strchr(p, ';');
                if (p != nullptr) {
                    p++;
                }
            }
        }
    }
    {
        // Debug: PETARI_SWITCH="<t>:<id>;..." turns on global stage switch
        // <id> (1000 and up, as placements number them) at time spec <t>
        // (port/test_director.h), e.g. to open a cage without its puzzle;
        // "<t>:<zone name>/<id>" turns on switch <id> (0-127) of that zone.
        static s32 sSwitchesDone = 0;
        static const char* switches = getenv("PETARI_SWITCH");
        if (switches && *switches && isNerve(GET_NERVE(GameScene, GameSceneAction)) && MR::isExistSceneObj(SceneObj_StageSwitchContainer)) {
            s32 index = 0;
            for (const char* p = switches; p != nullptr; index++) {
                const char* rest = p;
                f64 t = port_test_spec_ms(p, &rest);
                s32 id;
                char zone[64];
                bool inZone = t != -2.0 && sscanf(rest, ":%63[^/;]/%d", zone, &id) == 2;
                if (t == -2.0 || (!inZone && sscanf(rest, ":%d", &id) != 1)) {
                    break;
                }
                if (index >= sSwitchesDone) {
                    if (t < 0.0 || port_test_now_ms() < t) {
                        break;
                    }
                    StageSwitchContainer* container = MR::getSceneObj< StageSwitchContainer >(SceneObj_StageSwitchContainer);
                    if (inZone) {
                        for (s32 z = 0; z < MR::getZoneNum(); z++) {
                            ZoneSwitch* sw = MR::isEqualString(MR::getZoneNameFromZoneId(z), zone) ? container->getZoneSwitches(z) : nullptr;
                            if (sw != nullptr && id >= 0 && id < 128) {
                                OSReport("port: turning on switch %d of %s\n", (int)id, zone);
                                sw->set(id, true);
                            }
                        }
                    } else if (id >= 1000 && id < 1128) {
                        OSReport("port: turning on switch %d\n", (int)id);
                        container->getGlobalSwitches()->set(id - 1000, true);
                    }
                    sSwitchesDone = index + 1;
                }
                p = strchr(p, ';');
                if (p != nullptr) {
                    p++;
                }
            }
        }
    }
    {
        // Debug: PETARI_POSLOG=1 logs the player's position once a second;
        // PETARI_POSLOG=<n> (2 and up) every n frames, with the frame count.
        // A replay checks Mario's position against its tape each frame.
        if (MR::isExistMario()) {
            const TVec3f* p = MR::getPlayerPos();
            f32 pin[3];
            if (port_replay_player(p->x, p->y, p->z, pin)) {
                // Back onto the tape (PETARI_REPLAY_PIN): Mario's position
                // only, as MarioAccess::setTrans sets it but without its
                // other effects.
                TVec3f at(pin[0], pin[1], pin[2]);
                MarioAccess::getPlayerActor()->mPosition.set(at);
                MarioAccess::getPlayerActor()->getMario()->mPosition = at;
            }
        }
        static const char* posLogEnv = getenv("PETARI_POSLOG");
        static const s32 posEvery = posLogEnv == nullptr ? 0 : atoi(posLogEnv) > 1 ? atoi(posLogEnv) : 60;
        static s32 sPosFrames = 0;
        if (posEvery > 0 && MR::isExistMario() && isNerve(GET_NERVE(GameScene, GameSceneAction)) && ++sPosFrames % posEvery == 0) {
            const TVec3f* p = MR::getPlayerPos();
            OSReport("port: player at %.1f %.1f %.1f%s (frame %d)\n", p->x, p->y, p->z, MR::isOnGroundPlayer() ? " (on the ground)" : "",
                     (int)sPosFrames);
        }
    }
    {
        // Debug: PETARI_STARBITS="<t>:<n>" gives the player n star bits at
        // time spec <t> (port/test_director.h), to test shooting them.
        static bool sGiven = false;
        static const char* starBits = getenv("PETARI_STARBITS");
        const char* rest = starBits;
        s32 n;
        if (!sGiven && starBits && *starBits && isNerve(GET_NERVE(GameScene, GameSceneAction)) && port_test_reached(starBits, &rest) &&
            sscanf(rest, ":%d", &n) == 1) {
            sGiven = true;
            OSReport("port: giving %d star bits\n", (int)n);
            MR::addStarPiece(n);
        }
    }
    {
        // Debug: PETARI_SETEST="<t0>-<t1>:<name>:<volume>:<fx send>;..." plays
        // that level sound on the player each frame from t0 to t1 seconds
        // (time specs, port/test_director.h: "play+2-5" on an anchor), like
        // an actor near the player would.
        static const char* tests = getenv("PETARI_SETEST");
        if (tests && *tests && isNerve(GET_NERVE(GameScene, GameSceneAction))) {
            f64 nowMs = port_test_now_ms();
            for (const char* p = tests; p != nullptr;) {
                f64 from = 0.0, to = 0.0;
                const char* rest = p;
                s32 range = port_test_range_ms(p, &from, &to, &rest);
                s32 volume, fxSend;
                char name[64];
                if (range < 0 || sscanf(rest, ":%63[^:]:%d:%d", name, &volume, &fxSend) != 3) {
                    break;
                }
                if (range > 0 && nowMs >= from && nowMs < to) {
                    MR::startLevelSound(MarioAccess::getPlayerActor(), name, volume, fxSend);
                }
                p = strchr(p, ';');
                if (p != nullptr) {
                    p++;
                }
            }
        }
    }
    {
        // Debug: PETARI_MOVIE=<type> (0 = PrologueA .. 6 = EndingB) plays that
        // movie after two seconds of gameplay in a stage with a movie player,
        // such as the castle garden or the observatory.
        static int sMovieFrames = 0;
        static bool sMovieStarted = false;
        const char* movie = getenv("PETARI_MOVIE");
        if (!sMovieStarted && movie && *movie && isNerve(GET_NERVE(GameScene, GameSceneAction)) && !MR::isDemoActive() &&
            MR::isExistSceneObj(SceneObj_MoviePlayingSequenceHolder)) {
            if (++sMovieFrames >= 120) {
                sMovieStarted = true;
                OSReport("port: starting movie %d\n", atoi(movie));
                MR::startMovie(atoi(movie));
            }
        }
    }
#endif

    bool isTimeUp = MR::isGlobalTimerEnd() && !isNerve(GET_NERVE(GameScene, GameSceneTimeUp)) && MR::isGreaterEqualStep(this, 2);

    if (isTimeUp) {
        setNerve(GET_NERVE(GameScene, GameSceneTimeUp));
    }
}

void GameScene::draw() const {
    MR::drawInit();
    LightFunction::initLightRegisterAll();
    drawOdhCapture();
    CategoryList::execute(MR::DrawType_MiiFaceIcon);
    CategoryList::execute(MR::DrawType_MiiFaceNew);
    drawMirror();
    draw3D();
#ifdef TARGET_PC
    port_gx_marker(PORT_GX_MARK_HUD_BEGIN);
#endif
    draw2D();
#ifdef TARGET_PC
    port_gx_marker(PORT_GX_MARK_HUD_END);
#endif
    MR::reinitGX();
}

void GameScene::calcAnim() {
    if (isPlayMovie()) {
        SceneFunction::executeCalcAnimListOnPlayingMovie();
    } else {
        SceneFunction::executeCalcAnimList();
    }

    if (!isNerve(GET_NERVE(GameScene, GameSceneTimeUp))) {
        CategoryList::execute(MR::CalcAnimType_AnimParticleIgnorePause);
    }

    SceneFunction::executeCalcViewAndEntryList();
}

void GameScene::notifyEndScenarioStarter() {
    setNerve(GET_NERVE(GameScene, GameSceneAction));
}

void GameScene::requestPlayMovieDemo() {
    setNerve(GET_NERVE(GameScene, GameScenePlayMovie));
}

void GameScene::requestStartGameOverDemo() {
    if (!isNerve(GET_NERVE(GameScene, GameSceneGameOver))) {
        setNerve(GET_NERVE(GameScene, GameSceneGameOver));
    }
}

void GameScene::requestEndGameOverDemo() {
    setNerve(GET_NERVE(GameScene, GameSceneSaveAfterGameOver));
}

void GameScene::requestEndMissDemo() {
    if (MR::isExistSceneObj(SceneObj_CometRetryButton)) {
        setNerve(GET_NERVE(GameScene, GameSceneCometRetryAfterMiss));
    } else {
        MR::requestChangeStageAfterMiss();
    }
}

void GameScene::requestPowerStarGetDemo() {
    setNerve(GET_NERVE(GameScene, GameScenePowerStarGet));
}

void GameScene::requestGrandStarGetDemo() {
    setNerve(GET_NERVE(GameScene, GameSceneGrandStarGet));
}

void GameScene::setNerveAfterPauseMenu() {
    setNerve(GET_NERVE(GameScene, GameSceneAction));
}

bool GameScene::isExecScenarioOpeningCamera() const {
    return isNerve(GET_NERVE(GameScene, GameSceneScenarioOpeningCamera));
}

bool GameScene::isExecScenarioStarter() const {
    return isNerve(GET_NERVE(GameScene, GameSceneScenarioStarter));
}

bool GameScene::isExecStageClearDemo() const {
    return isNerve(GET_NERVE(GameScene, GameScenePowerStarGet)) || isNerve(GET_NERVE(GameScene, GameSceneGrandStarGet));
}

void GameScene::exeScenarioOpeningCamera() {
    mScenarioCamera->update();
    SceneFunction::movementStopSceneController();
    SceneFunction::executeMovementList();

    if (mScenarioCamera->isDone()) {
        if (!MR::isBeginScenarioStarter()) {
            MR::activateDefaultGameLayout();
            MR::tryFrameToScreenCinemaFrame();
            MR::stopSubBGM(0);
            MR::stopStageBGM(0);
            MR::startStageBGMFromStageName("Game", MR::getCurrentStageName(), MR::getCurrentScenarioNo());
            setNerve(GET_NERVE(GameScene, GameSceneAction));
        } else {
            setNerve(GET_NERVE(GameScene, GameSceneScenarioStarter));
        }
    }
}

void GameScene::exeCometRetryAfterMiss() {
    CometRetryButton* pCometRetryButton = ::getCometRetryButton();

    if (MR::isFirstStep(this)) {
        ::getCometRetryButton()->appear();
        MR::forceOpenWipeCircle();
    }

    pCometRetryButton->movement();
}

void GameScene::exeSaveAfterGameOver() {
    if (MR::isFirstStep(this)) {
        MR::incPlayerGameOverNum();
        GameSequenceFunction::startGameDataSaveSequence(true, true);
        MR::startStarPointerModePauseMenu(this);
    }

    if (!GameSequenceFunction::isActiveSaveDataHandleSequence()) {
        MR::endStarPointerMode(this);
        MR::requestChangeSceneAfterGameOver();
    }
}

void GameScene::exePlayMovie() {
    if (!MR::isActiveMoviePlayer() && !MR::isMoviePlayingOnSequence()) {
        setNerve(GET_NERVE(GameScene, GameSceneAction));
        SceneFunction::movementStopSceneController();
        SceneFunction::executeMovementList();
    } else {
        SceneFunction::executeMovementListOnPlayingMovie();
    }
}

void GameScene::exeGalaxyMap() {
    if (MR::isFirstStep(this)) {
        MR::startStarPointerModePauseMenu(this);
    }

    if (!MR::isActiveGalaxyMapLayout()) {
        MR::endStarPointerMode(this);
        setNerve(GET_NERVE(GameScene, GameSceneAction));
    } else {
        CategoryList::execute(MR::MovementType_LayoutOnPause);
    }
}

void GameScene::initSequences() {
    GameStageClearSequence* pStageClearSeq = new GameStageClearSequence();
    pStageClearSeq->initWithoutIter();
    mStageClearSeq = pStageClearSeq;

    GamePauseSequence* pPauseSeq = new GamePauseSequence();
    pPauseSeq->initWithoutIter();
    mPauseSeq = pPauseSeq;

    mScenarioCamera = new GameSceneScenarioOpeningCameraState();
    mPauseCtrl = new GameScenePauseControl(this);
    mPauseCtrl->registerNervePauseMenu(GET_NERVE(GameScene, GameScenePauseMenu));

    mPauseSeq->initWindowMenu(MR::Functor(mPauseCtrl, &GameScenePauseControl::requestPauseMenuOff));
}

void GameScene::initEffect() {
    if (MR::isEqualStageName("CosmosGardenGalaxy")) {
        SceneFunction::initEffectSystem(5120, 384);
    } else if (MR::isEqualStageName("KoopaBattleVs1Galaxy")) {
        SceneFunction::initEffectSystem(6144, 512);
    } else if (MR::isEqualStageName("AstroGalaxy")) {
        SceneFunction::initEffectSystem(3072, 512);
    } else {
        SceneFunction::initEffectSystem(3072, 256);
    }
}

void GameScene::drawMirror() const {
    if (isDrawMirror()) {
        PSMTXCopy(MR::getMirrorCameraViewMtx(), j3dSys.mViewMtx);
        MR::loadProjectionMtx();
        CategoryList::entryDrawBufferMirror();
        GXSetAlphaUpdate(GX_FALSE);
        GXSetColorUpdate(GX_TRUE);
        CategoryList::drawOpa(MR::DrawBufferType_MirrorMapObj);
        CategoryList::drawXlu(MR::DrawBufferType_MirrorMapObj);
        CategoryList::execute(MR::DrawType_CaptureScreenIndirect);
        MR::clearZBuffer();
        GXColor c = {0, 0, 255, 0};
        MR::fillScreen(c);
    }
}

#ifdef TARGET_PC
namespace {
    // A game name (Shift-JIS) for the log: other bytes escaped.
    void escapeName(const char* name, char* out, size_t size) {
        if (name == nullptr) {
            snprintf(out, size, "-");
            return;
        }
        char* o = out;
        for (const u8* p = (const u8*)name; *p && o < out + size - 5; p++) {
            if (*p >= 0x20 && *p < 0x7F) {
                *o++ = (char)*p;
            } else {
                o += snprintf(o, 5, "\\x%02x", *p);
            }
        }
        *o = 0;
    }

    // The VR view's event log (always on, a line per change, for working
    // through the game's events): the presentation and why it is flat, and
    // the game camera in use.
    void logVrEvents(u32 flags, s32 pointerMode) {
        static u32 sLoggedFlat = ~0u;
        u32 flat = flags & (PORT_GX_CAMERA_VR_VIEW | PORT_GX_CAMERA_FLAT_DEMO | PORT_GX_CAMERA_FLAT_TRANSIT | PORT_GX_CAMERA_FLAT_ARRIVING |
                            PORT_GX_CAMERA_FLAT_FIRST_PERSON | PORT_GX_CAMERA_FLAT_DOME | PORT_GX_CAMERA_FLAT_FILE_SELECT | PORT_GX_CAMERA_POINTER_UI |
                            PORT_GX_CAMERA_FLIGHT | PORT_GX_CAMERA_OVERVIEW | PORT_GX_CAMERA_MENU);
        const DemoDirector* demo = DemoFunction::getDemoDirector();
        static const char* sLoggedDemo = nullptr;
        const char* demoName = demo != nullptr ? demo->getCurrentDemoName() : nullptr;
        if (flat != sLoggedFlat || demoName != sLoggedDemo) {
            sLoggedFlat = flat;
            sLoggedDemo = demoName;
            char why[160] = "";
            if ((flags & PORT_GX_CAMERA_FLAT_DEMO) || (demoName != nullptr && MR::isDemoActive())) {  // (kept demos too: talks)
                char name[64], by[64];
                escapeName(demoName, name, sizeof(name));
                escapeName(demo != nullptr && demo->_2C != nullptr ? demo->_2C->mName : nullptr, by, sizeof(by));
                snprintf(why + strlen(why), sizeof(why) - strlen(why), " demo \"%s\" (by %s)", name, by);
            }
            if (flags & PORT_GX_CAMERA_FLAT_TRANSIT) strcat(why, " transit");
            if (flags & PORT_GX_CAMERA_FLAT_ARRIVING) strcat(why, " arriving");
            if (flags & PORT_GX_CAMERA_FLAT_FIRST_PERSON) strcat(why, " first-person");
            if (flags & PORT_GX_CAMERA_FLAT_DOME) strcat(why, " dome");
            if (flags & PORT_GX_CAMERA_FLAT_FILE_SELECT) strcat(why, " file-select");
            char stage[64];
            escapeName(MR::getCurrentStageName(), stage, sizeof(stage));
            if (flags & PORT_GX_CAMERA_FLIGHT) strcat(why, " launch star flight");
            if (flags & PORT_GX_CAMERA_OVERVIEW) strcat(why, " opening shots");
            if ((flags & PORT_GX_CAMERA_MENU) && (pointerMode == StarPointerMode_SphereSelectorOnReaction || pointerMode == StarPointerMode_SphereSelectorFinger)) strcat(why, " dome");
            port_log("vr event: %s%s%s, pointer %s (mode %d), stage %s", (flags & PORT_GX_CAMERA_VR_VIEW) ? "VR view" : "flat screen",
                     why[0] ? ":" : "", why, (flags & PORT_GX_CAMERA_POINTER_UI) ? "on menus" : "in the world", (int)pointerMode, stage);
        }
        // The game camera, when it changes.
        CameraDirector* director = MR::getCameraDirector();
        CameraMan* man = director->getCurrentCameraMan();
        const char* kind = "other";
        const CameraParamChunk* chunk = nullptr;
        if (man == director->mCameraManGame) {
            kind = "game";
            chunk = director->mCameraManGame->mChunk;
        } else if (man == director->mCameraManEvent) {
            kind = "event";
            chunk = director->mCameraManEvent->mChunk;
        } else if (man == director->mCameraManPause) {
            kind = "pause";
        } else if (man == director->mCameraManSubjective) {
            kind = "subjective";
        }
        static const CameraMan* sLoggedMan = nullptr;
        static const CameraParamChunk* sLoggedChunk = nullptr;
        if (man != sLoggedMan || chunk != sLoggedChunk) {
            sLoggedMan = man;
            sLoggedChunk = chunk;
            char id[96];
            escapeName(chunk != nullptr && chunk->mParamChunkID != nullptr ? chunk->mParamChunkID->mName : nullptr, id, sizeof(id));
            const char* type = chunk != nullptr ? director->mHolder->getNameStrOf(chunk->mCameraTypeIndex) : "-";
            port_log("vr event: camera %s %s %s", kind, type, id);
        }
    }

    // Debug (PETARI_CAMLOG=1): which game camera is active, where it watches
    // and where the VR eye is, relative to the player and his gravity, twice
    // a second and whenever the camera changes.  "blocked" means the map lies
    // between the player and the eye: the eye is behind or inside geometry
    // (seen from inside, the map's faces are not hit, so the eye's own test
    // for the cutaway misses that).
    void logCameraForVr(const TVec3f& player, const TVec3f& up, const TVec3f& watch, const TVec3f* eye, u32 flags) {
        static s32 sFrames = 0;
        static const CameraParamChunk* sLastChunk = nullptr;
        CameraDirector* director = MR::getCameraDirector();
        CameraMan* man = director->getCurrentCameraMan();
        const char* kind = "other";
        const CameraParamChunk* chunk = nullptr;
        if (man == director->mCameraManGame) {
            kind = "game";
            chunk = director->mCameraManGame->mChunk;
        } else if (man == director->mCameraManEvent) {
            kind = "event";
            chunk = director->mCameraManEvent->mChunk;
        } else if (man == director->mCameraManPause) {
            kind = "pause";
        } else if (man == director->mCameraManSubjective) {
            kind = "subjective";
        }
        if (++sFrames % 30 != 0 && chunk == sLastChunk) {
            return;
        }
        sLastChunk = chunk;
        char id[96] = "-";
        if (chunk != nullptr && chunk->mParamChunkID != nullptr && chunk->mParamChunkID->mName != nullptr) {
            // Event chunk names are Shift-JIS: escape the bytes.
            char* out = id;
            for (const u8* p = (const u8*)chunk->mParamChunkID->mName; *p && out < id + sizeof(id) - 5; p++) {
                if (*p >= 0x20 && *p < 0x7F) {
                    *out++ = (char)*p;
                } else {
                    out += snprintf(out, 5, "\\x%02x", *p);
                }
            }
            *out = 0;
        }
        const char* type = chunk != nullptr ? director->mHolder->getNameStrOf(chunk->mCameraTypeIndex) : "-";
        TVec3f w = watch - player;
        f32 wUp = w.dot(up);
        TVec3f wSide = w - up * wUp;
        char eyeText[160] = "no VR eye";
        if (eye != nullptr) {
            TVec3f e = *eye - player;
            f32 eUp = e.dot(up);
            TVec3f eSide = e - up * eUp;
            TVec3f hit;
            bool blocked = MR::getFirstPolyOnLineToMap(&hit, nullptr, player, e);
            snprintf(eyeText, sizeof(eyeText), "eye %.0f %.0f %.0f: %.0f up %.0f out%s", eye->x, eye->y, eye->z, eUp, eSide.length(),
                     blocked ? "" : ", clear");
            if (blocked) {
                size_t n = strlen(eyeText);
                snprintf(eyeText + n, sizeof(eyeText) - n, ", blocked %.0f from the player", hit.distance(player));
            }
        }
        TVec3f cam = MR::getCamPos();
        // The game camera's own up (the top of the picture), and how far it
        // is from Mario's.
        const TPos3f& view = MR::getCameraViewMtx();
        TVec3f camUp(view.mMtx[1][0], view.mMtx[1][1], view.mMtx[1][2]);
        f32 upDot = camUp.dot(up);
        f32 upOff = acosf(upDot > 1.0f ? 1.0f : (upDot < -1.0f ? -1.0f : upDot)) * 57.29578f;
        OSReport("camlog: %s %s %s, watch %.0f up %.0f out, camera %.0f %.0f %.0f up %.2f %.2f %.2f (%.0f deg off his), player %.0f %.0f %.0f up %.2f %.2f %.2f%s, VR view on %s, %s\n", kind,
                 type, id, wUp, wSide.length(), cam.x, cam.y, cam.z, camUp.x, camUp.y, camUp.z, upOff, player.x, player.y, player.z, up.x, up.y, up.z,
                 (flags & PORT_GX_CAMERA_GROUNDED) ? " on the ground" : "", (flags & PORT_GX_CAMERA_CENTRE_PLAYER) ? "the player" : "the watched point",
                 eyeText);
    }
}  // namespace
#endif

// inline
bool GameScene::isPlayMovie() const {
    return MR::isActiveMoviePlayer() || MR::isMoviePlayingOnSequence() || isNerve(GET_NERVE(GameScene, GameScenePlayMovie));
}

#ifdef TARGET_PC
namespace {
    // Which kind of gravity a PlanetGravity is (no RTTI: told apart by the
    // vtable, against an unregistered instance of each kind).
    const char* gravityKind(const PlanetGravity* g) {
        static const PointGravity sPoint;
        static const ParallelGravity sParallel;
        static const CubeGravity sCube;
        static const DiskGravity sDisk;
        static const DiskTorusGravity sDiskTorus;
        static const ConeGravity sCone;
        static const SegmentGravity sSegment;
        static const WireGravity sWire;
        static const struct {
            const PlanetGravity* probe;
            const char* name;
        } kKinds[] = {{&sPoint, "point"}, {&sParallel, "parallel"}, {&sCube, "cube"},       {&sDisk, "disk"},
                      {&sDiskTorus, "disk torus"}, {&sCone, "cone"},   {&sSegment, "segment"}, {&sWire, "wire"}};
        if (g == nullptr) return "none";
        for (const auto& k : kKinds) {
            if (*(void* const*)g == *(void* const*)k.probe) return k.name;
        }
        return "other";
    }

    // The fixed view of a room (draw3D's kFixedView): camera area `view`'s
    // fixed eye (CAM_TYPE_EYEPOS_FIX, in its zone's coordinates) and the
    // zone's up, as the game camera there takes them (CameraFixedPoint,
    // ZoneUp).  The room's walls, floor and ceiling (collision, from the
    // area's centre along the view's axes) give its centre; the eye goes
    // onto the room's axis through that centre, as deep as the fixed eye,
    // so the room is seen level and centred, not from the fixed eye's
    // corner.
    bool fixedRoomView(u16 view, s32 zone, TVec3f* eye, TVec3f* centre, TVec3f* up) {
        CameraDirector* director = MR::getCameraDirector();
        CameraParamChunkID_Tmp id;
        id.createCubeID(zone, view);
        const CameraParamChunk* chunk = director->mChunkHolder->getChunk(id);
        AreaObjMgr* mgr = MR::getAreaObjManager("CubeCamera");
        if (chunk == nullptr || chunk->mGeneralParam == nullptr || mgr == nullptr) {
            return false;
        }
        TPos3f zoneMtx;
        zoneMtx.identity();
        if (zone > 0) {
            zoneMtx.set(*MR::getZonePlacementMtx(zone));
        }
        TVec3f e;
        zoneMtx.mult(chunk->mGeneralParam->mWPoint, e);
        TVec3f u(0.0f, 1.0f, 0.0f);
        zoneMtx.mult33(u, u);
        u.normalize();
        bool found = false;
        TVec3f c(0.0f, 0.0f, 0.0f);
        TVec3f boxAxes[3];
        for (s32 i = 0; i < mgr->getNumAreaObj() && !found; i++) {
            const CubeCameraArea* a = static_cast< const CubeCameraArea* >(mgr->getAreaObj(i));
            if (a->getCameraID() != view || (s32)a->mZoneID != zone || (a->mFormType != AreaForm::Type_Cube1 && a->mFormType != AreaForm::Type_Cube2)) {
                continue;
            }
            TDirBox3f box;
            MR::calcCubeWorldBox(&box, a);
            c = box._24 + box._0 * (box._30.x * 0.5f) + box._C * (box._30.y * 0.5f) + box._18 * (box._30.z * 0.5f);
            boxAxes[0] = box._0;
            boxAxes[1] = box._C;
            boxAxes[2] = box._18;
            found = true;
        }
        if (!found) {
            return false;
        }
        TVec3f back = e - c;
        back = back - u * u.dot(back);
        if (back.length() < 1.0f) {
            return false;
        }
        back.normalize();
        // Square to the room: the box axis nearest the eye's direction (the
        // game camera's eye stands in a corner, 10 degrees off the walls in
        // Good Egg's room, which showed one side wall far more than the
        // other).
        {
            f32 best = 0.0f;
            TVec3f pick = back;
            for (s32 i = 0; i < 3; i++) {
                TVec3f a = boxAxes[i] - u * u.dot(boxAxes[i]);
                if (a.length() < 0.5f) continue;
                a.normalize();
                f32 d = a.dot(back);
                if (fabsf(d) > best) {
                    best = fabsf(d);
                    pick = d < 0.0f ? -a : a;
                }
            }
            back = pick;
        }
        TVec3f side = u.cross(back);
        side.normalize();
        // How far the room reaches from c each way (at most 6000).
        f32 reach[6];
        const TVec3f dirs[6] = {u, -u, side, -side, back, -back};
        for (s32 i = 0; i < 6; i++) {
            TVec3f hit;
            reach[i] = 6000.0f;
            if (MR::getFirstPolyOnLineToMap(&hit, nullptr, c, dirs[i] * 6000.0f)) {
                reach[i] = (hit - c).dot(dirs[i]);
            }
        }
        port_log("vr event: fixed view room from %.0f %.0f %.0f: up %.0f down %.0f side %.0f %.0f back %.0f front %.0f", c.x, c.y, c.z, reach[0], reach[1],
                 reach[2], reach[3], reach[4], reach[5]);
        *centre = c + u * ((reach[0] - reach[1]) * 0.5f) + side * ((reach[2] - reach[3]) * 0.5f) + back * ((reach[4] - reach[5]) * 0.5f);
        *eye = *centre + back * (e - *centre).dot(back);
        *up = u;
        return true;
    }
}  // namespace
#endif

void GameScene::draw3D() const {
    if (!mDraw3D) {
        return;
    }

    if (isPlayMovie()) {
        return;
    }

    CategoryList::execute(MR::DrawType_AstroDomeSkyClear);
    MR::loadViewMtx();
#ifdef TARGET_PC
    {
        // Hand the camera to the VR renderer.
        const CameraPoseParam* pose = MR::getCameraDirector()->mPoseParam1;
        float cam[PORT_GX_CAMERA_WORDS];
        const TPos3f& view = MR::getCameraViewMtx();
        for (int r = 0; r < 3; r++) {
            for (int c = 0; c < 4; c++) {
                cam[r * 4 + c] = view.mMtx[r][c];
            }
        }
        const TVec3f* v[4] = {&pose->mPos, &pose->mWatchPos, &pose->mUpVec, &pose->mWatchUpVec};
        for (int i = 0; i < 4; i++) {
            cam[12 + i * 3] = v[i]->x;
            cam[13 + i * 3] = v[i]->y;
            cam[14 + i * 3] = v[i]->z;
        }
        cam[24] = pose->mFovy;
        u32 flags = 0;
        u32 flags2 = 0;  // PORT_GX_CAMERA2_*
        s32 pointerMode = MR::getStarPointerModeForPort();
        // Choosing a galaxy in an observatory dome means pointing at and
        // dragging the galaxy spheres: shown from the game camera, as the
        // title and file select are (PORT_GX_CAMERA_MENU), where the pointer
        // on the HUD panel lands exactly where the player aims
        // (PETARI_FLAT_DOME=1: on the flat screen, as before).
        bool domeSelect = pointerMode == StarPointerMode_SphereSelectorOnReaction || pointerMode == StarPointerMode_SphereSelectorFinger;
        static const bool sFlatDome = getenv("PETARI_FLAT_DOME") != nullptr;
        bool flatDome = domeSelect && sFlatDome;
        // The first-person view looks out through Mario's eyes: also flat.
        // So are scripted transits (port_vr_transit_begin) while Mario is
        // still bound to the object carrying him: in the VR view he would
        // leave the view mid-flight, while the world turned with the gravity
        // of every planet he passed, and a pipe through a planet would put
        // the viewer inside it (the game camera pulls back to show it whole).
        // Launch stars and pipes are the exception now: the VR view follows
        // Mario through a launch star's flight, the world shrunk and its up
        // held still (PORT_GX_CAMERA_FLIGHT), and goes to a pipe's exit
        // behind a blink (PORT_GX_CAMERA_TELEPORT).  The flat screen stays
        // for any other transit.
        bool transit = false, flight = false, carried = false;
        // A teleport is raised when the pipe swaps its matrix, but Mario's
        // position follows a frame or so later: the flag goes on the frame
        // he has actually moved (over 300 units; at most 10 frames on).
        // Taken every frame, so stale ones never fire later.
        static s32 sTeleportPending = 0;
        static TVec3f sTeleportFrom(0.0f, 0.0f, 0.0f);
        bool teleported = false;
        if (port_vr_take_teleport() && MR::isExistMario()) {
            sTeleportPending = 10;
            sTeleportFrom = *MR::getPlayerCenterPos();
        }
        if (sTeleportPending > 0) {
            bool moved = MR::isExistMario() && MR::getPlayerCenterPos()->distance(sTeleportFrom) > 300.0f;
            if (moved || --sTeleportPending == 0) {
                teleported = true;
                sTeleportPending = 0;
            }
        }
        // A free flight (a crater's JumpHole) is not held by the rush: its
        // object ends it, or 10 s do.
        static s32 sFreeFlightFrames = 0;
        sFreeFlightFrames = port_vr_transit_is_free() ? sFreeFlightFrames + 1 : 0;
        if (sFreeFlightFrames > 600) {
            port_vr_transit_end(port_vr_transit_host());
            sFreeFlightFrames = 0;
        }
        if (MR::isExistMario() && port_vr_transit_is_free()) {
            flight = true;
            carried = true;
        } else if (MR::isExistMario()) {
            const HitSensor* rush = MR::isPlayerInRush() ? MarioAccess::getPlayerActor()->_924 : nullptr;
            if (rush == nullptr) {
                port_vr_transit_end(port_vr_transit_host());
            } else if (rush->mHost == port_vr_transit_host()) {
                flight = port_vr_transit_is_flight() != 0;
                carried = true;  // launch stars and pipes, the only transits so far
            }
        }
        // A galaxy's opening shots: in the VR view, on the point each shot
        // watches behind a blink, the world scaled to the shot
        // (PORT_GX_CAMERA_OVERVIEW).  Mario's flight into the galaxy: as a
        // launch star's, the VR view following him, until he lands.
        // (PETARI_FLAT_ARRIVING=1: both on the flat screen, as before.)
        static const bool sFlatArriving = getenv("PETARI_FLAT_ARRIVING") != nullptr;
        bool opening = isNerve(GET_NERVE(GameScene, GameSceneScenarioOpeningCamera));
        bool flyingIn = isNerve(GET_NERVE(GameScene, GameSceneScenarioStarter));
        bool arriving = sFlatArriving && (opening || flyingIn);
        if (!sFlatArriving && flyingIn && MR::isExistMario()) {
            flight = true;
            carried = true;
        }
        // The title and file select: in the VR view too (PETARI_FLAT_MENU=1:
        // on the flat screen, as before).
        static const bool sFlatMenu = getenv("PETARI_FLAT_MENU") != nullptr;
        bool flatMenu = sFlatMenu && MR::isStageFileSelect();
        // Demos (cutscenes, and conversations: TalkDirector's
        // "\x89\xef\x98\x62", "talk") stay in the VR view.  While the demo's
        // camera watches a point near Mario the VR view stays on him and does
        // not move; once it watches something far away (a star appearing
        // elsewhere, a boss across the arena) the VR view goes there behind
        // a blink, and back to Mario behind another (sShowingElsewhere
        // below, the rig's "away").  PETARI_FLAT_DEMO=1: demos other than
        // talks on the flat screen, as before; PETARI_FLAT_TALK=1: talks too.
        static const bool sFlatTalk = getenv("PETARI_FLAT_TALK") != nullptr;
        static const bool sFlatDemo = getenv("PETARI_FLAT_DEMO") != nullptr;
        const DemoDirector* demoDirector = DemoFunction::getDemoDirector();
        const char* demoName = demoDirector != nullptr ? demoDirector->getCurrentDemoName() : nullptr;
        bool talkDemo = demoName != nullptr && strcmp(demoName, "\x89\xef\x98\x62") == 0;
        bool flatDemo = MR::isDemoActive() && (talkDemo ? sFlatTalk : sFlatDemo);
        if (!flatMenu && !flatDemo && !flatDome && !MR::isFirstPersonCamera() && !transit && !arriving) {
            flags |= PORT_GX_CAMERA_VR_VIEW;
            if (flight) flags |= PORT_GX_CAMERA_FLIGHT;
            if (flight && flyingIn) flags |= PORT_GX_CAMERA_FLY_IN;
            // Demos the VR view holds still through, as it was when they
            // began: the dome's departure for a galaxy ("Mario flies out"),
            // whose camera went to the galaxy, to Mario, round him and out
            // to the dome's floor, four shots behind blinks in three seconds
            // before the star select's own.  Held on the galaxy map, Mario
            // flies off it.
            static const char* const kHeldDemos[] = {"\x83}\x83\x8a\x83I\x94\xf2\x82\xd1\x8fo\x82\xb5"};
            if (demoName != nullptr && MR::isDemoActive()) {
                for (const char* held : kHeldDemos) {
                    if (strcmp(demoName, held) == 0) flags |= PORT_GX_CAMERA_HOLD;
                }
            }
            if (MR::isStageFileSelect() || domeSelect) flags |= PORT_GX_CAMERA_MENU;
            if (domeSelect) flags |= PORT_GX_CAMERA_DOME;
            if (opening) flags |= PORT_GX_CAMERA_OVERVIEW;
            if (teleported) flags |= PORT_GX_CAMERA_TELEPORT;
        } else {
            if (flatDemo) flags |= PORT_GX_CAMERA_FLAT_DEMO;
            if (transit) flags |= PORT_GX_CAMERA_FLAT_TRANSIT;
            if (arriving) flags |= PORT_GX_CAMERA_FLAT_ARRIVING;
            if (MR::isFirstPersonCamera()) flags |= PORT_GX_CAMERA_FLAT_FIRST_PERSON;
            if (flatDome) flags |= PORT_GX_CAMERA_FLAT_DOME;
            if (flatMenu) flags |= PORT_GX_CAMERA_FLAT_FILE_SELECT;
        }
        if (pointerMode <= StarPointerMode_PictureBook || domeSelect) {
            flags |= PORT_GX_CAMERA_POINTER_UI;
        }
        cam[27] = cam[28] = cam[29] = 0.0f;
        cam[30] = cam[31] = cam[32] = 0.0f;
        cam[33] = 0.0f;
        // The camera tweaks (VrTweaks: platform/data/vr_camera.txt and the
        // inspector's overlay; docs/TECHNICAL.md, "Camera tweaks") say where
        // the VR view does what:
        // - tower: turns round a structure the game camera circles (the
        //   CAM_TYPE_*TOWER cameras), with Mario, as that camera does; not
        //   every tower camera (the whole Comet Observatory is one, and the
        //   world turning all through it was uncomfortable).  The axis comes
        //   from the area's camera parameters, as each of those cameras
        //   takes it.  Keyed by the game camera's own area.
        // - fixed-view: a room held still, as the game camera's fixed eye
        //   there sees it (fixedRoomView), from as soon as Mario is in any
        //   of the room's camera areas (also through a pipe's exit camera,
        //   and on its side walls, whose own fixed cameras look from
        //   elsewhere).  Keyed by the camera area at Mario.
        // - level-faces / level-entrance: a horizon held instead of
        //   following Mario's gravity everywhere (below, where his gravity
        //   is known): one for each face of a disc (the zone's up and down)
        //   turning with him round its rim, or the up he had on first landing
        //   in the zone.  Keyed by his zone.
        // - planet-off: no small planet view in his zone.
        // (Camera area numbers repeat from zone to zone: each is the zone's.
        // PETARI_CUBEDUMP=1 and the "vr context" lines name them.)
        enum { kLevelFaces, kLevelEntrance };
        // In a level zone, its mode, and the zone's up.
        static bool sLevelZone = false;
        static s32 sLevelMode = kLevelFaces;
        static s32 sLevelZoneId = -1;
        static bool sLevelEntered = false;  // just came into it (the entrance's up is taken)
        static bool sPlanetOff = false;     // no small planet view where Mario is (planet-off)
        static s32 sGravityTurns = 0;      // 0 the global gravity_smooth, 1 blinks (gravity-blink), 2 smooth (gravity-smooth)
        static bool sDemoShots = false;     // demos as the game camera's shots where Mario is (demo-shots)
        static s32 sCutawayMode = 0;        // seeing through scenery where Mario is: 0 auto, 1 off, 2 always (cutaway-*)
        static bool sFlightFollow = false;  // launch star flights followed, not shown whole, where Mario is (flight-follow)
        // Where Mario is and what applies there (port_vr_set_context): the
        // inspector, marks and the "vr context" log lines.
        static PortVrContext sContext;
        static u32 sContextFrames = 0;
        memset(&sContext, 0, sizeof(sContext));
        sContext.frame = ++sContextFrames;
        sContext.area = -1;
        static TVec3f sLevelUp(0.0f, 1.0f, 0.0f);
        cam[34] = cam[35] = cam[36] = 0.0f;
        cam[37] = 0.0f;
        cam[38] = 1.0f;
        cam[39] = 0.0f;
        cam[40] = 0.0f;
        cam[41] = 1.0f;
        cam[42] = 0.0f;
        // Mario's facing, and the player's requests for the view behind him
        // (C, as the game's own camera answers it; the left grip in VR).
        {
            static u32 sRecentres = 0;
            cam[43] = cam[44] = cam[45] = 0.0f;
            if (MR::isExistMario() && !MR::isStageFileSelect()) {
                TVec3f front;
                MR::getPlayerFrontVec(&front);
                cam[43] = front.x;
                cam[44] = front.y;
                cam[45] = front.z;
                if (MR::getPlayerTriggerC()) sRecentres++;
            }
            cam[46] = (f32)sRecentres;
            cam[47] = cam[48] = cam[49] = cam[50] = cam[51] = 0.0f;  // the planet view's own settings here (none)
            cam[52] = 0.0f;                                          // the VR view's own distance here (none)
            cam[53] = cam[54] = cam[55] = cam[56] = cam[57] = cam[58] = 0.0f;  // its offset, turn, tilt, world size here (none)
            for (s32 k = 59; k < 73; k++) cam[k] = 0.0f;                    // no view held (PORT_GX_CAMERA_POSE)
        }
        {
            CameraDirector* director = MR::getCameraDirector();
            const CameraParamChunk* chunk = director->getCurrentCameraMan() == director->mCameraManGame ? director->mCameraManGame->mChunk : nullptr;
            const char* type = chunk != nullptr ? director->mHolder->getNameStrOf(chunk->mCameraTypeIndex) : nullptr;
            const char* area = chunk != nullptr && chunk->mParamChunkID != nullptr ? chunk->mParamChunkID->mName : nullptr;
            const char* stage = MR::getCurrentStageName();
            VrTweaks::update();
            // The game camera's own area: its zone and number (a cube
            // area's chunk, "c:000c"; -1 for others).
            const char* cameraZone = chunk != nullptr && chunk->mParamChunkID != nullptr ? MR::getZoneNameFromZoneId(chunk->mParamChunkID->mZoneID) : nullptr;
            s32 cameraAreaId = area != nullptr && area[0] == 'c' && area[1] == ':' ? (s32)strtol(area + 2, nullptr, 16) : -1;
            const VrTweaks::Entry* towerTweak = VrTweaks::find(VrTweaks::kTower, stage, cameraZone, cameraAreaId);
            bool chosen = cameraAreaId >= 0 && VrTweaks::isOn(towerTweak);
            // Debug: PETARI_CUBEDUMP=1 logs the camera areas within 20000
            // units once Mario is in a stage (id, camera type, centre, size),
            // and each camera area he goes into, to choose them for the
            // tables above.
            static const bool sCubeDump = getenv("PETARI_CUBEDUMP") != nullptr;
            AreaObjMgr* cubeMgr = sCubeDump && MR::isExistMario() ? MR::getAreaObjManager("CubeCamera") : nullptr;
            if (cubeMgr != nullptr && stage != nullptr) {
                static char sDumpedStage[64] = "";
                if (strcmp(sDumpedStage, stage) != 0 && MR::getAreaObj("CubeCamera", *MR::getPlayerPos()) != nullptr) {
                    snprintf(sDumpedStage, sizeof(sDumpedStage), "%s", stage);
                    for (s32 i = 0; i < cubeMgr->getNumAreaObj(); i++) {
                        const CubeCameraArea* a = static_cast< const CubeCameraArea* >(cubeMgr->getAreaObj(i));
                        if (a->mFormType != AreaForm::Type_Cube1 && a->mFormType != AreaForm::Type_Cube2) continue;
                        TDirBox3f b;
                        MR::calcCubeWorldBox(&b, a);
                        TVec3f ctr = b._24 + b._0 * (b._30.x * 0.5f) + b._C * (b._30.y * 0.5f) + b._18 * (b._30.z * 0.5f);
                        if (ctr.distance(*MR::getPlayerPos()) > 30000.0f) continue;
                        CameraParamChunkID_Tmp cid;
                        cid.createCubeID(a->mZoneID, a->getCameraID());
                        const CameraParamChunk* c = director->mChunkHolder->getChunk(cid);
                        port_log("cubedump: %s c:%04x zone %d %s %s, centre %.0f %.0f %.0f, size %.0f %.0f %.0f", stage, a->getCameraID(), (int)a->mZoneID,
                                 MR::getZoneNameFromZoneId(a->mZoneID),
                                 c != nullptr ? director->mHolder->getNameStrOf(c->mCameraTypeIndex) : "-", ctr.x, ctr.y, ctr.z, b._30.x, b._30.y, b._30.z);
                    }
                }
                static s32 sLastCube = -2;
                const CubeCameraArea* here = static_cast< const CubeCameraArea* >(MR::getAreaObj("CubeCamera", *MR::getPlayerPos()));
                s32 id = here != nullptr ? here->getCameraID() : -1;
                if (id != sLastCube) {
                    sLastCube = id;
                    const TVec3f* p = MR::getPlayerPos();
                    port_log("cubedump: Mario in c:%04x (%s) at %.0f %.0f %.0f", id, here != nullptr ? MR::getZoneNameFromZoneId(here->mZoneID) : "-", p->x, p->y,
                             p->z);
                }
            }
            // The room Mario is in: by the camera area where he is (the
            // camera's own area may still be another's, or an event's).  The
            // room is its fixed eye's camera area in its zone.
            static s32 sFixedRoom = -1;
            static TVec3f sFixedEye(0.0f, 0.0f, 0.0f), sFixedCentre(0.0f, 0.0f, 0.0f), sFixedUp(0.0f, 1.0f, 0.0f);
            s32 room = -1;
            const CubeCameraArea* at = MR::isExistMario() ? static_cast< const CubeCameraArea* >(MR::getAreaObj("CubeCamera", *MR::getPlayerPos())) : nullptr;
            const char* zone = at != nullptr ? MR::getZoneNameFromZoneId(at->mZoneID) : nullptr;
            s32 atId = at != nullptr && at->isValidCameraID() ? (s32)at->getCameraID() : -1;
            const VrTweaks::Entry* viewTweak = zone != nullptr ? VrTweaks::find(VrTweaks::kView, stage, zone, atId) : nullptr;
            const VrTweaks::Entry* levelTweak = zone != nullptr ? VrTweaks::find(VrTweaks::kLevel, stage, zone, atId) : nullptr;
            const VrTweaks::Entry* planetTweak = zone != nullptr ? VrTweaks::find(VrTweaks::kPlanet, stage, zone, atId) : nullptr;
            if (atId >= 0 && VrTweaks::isOn(viewTweak) && viewTweak->eye >= 0) {
                room = ((s32)at->mZoneID << 16) | viewTweak->eye;
            }
            if (room >= 0 && room != sFixedRoom) {
                if (fixedRoomView((u16)(room & 0xffff), at->mZoneID, &sFixedEye, &sFixedCentre, &sFixedUp)) {
                    port_log("vr event: fixed view c:%04x, eye %.0f %.0f %.0f, centre %.0f %.0f %.0f, up %.2f %.2f %.2f", room & 0xffff, sFixedEye.x,
                             sFixedEye.y, sFixedEye.z, sFixedCentre.x, sFixedCentre.y, sFixedCentre.z, sFixedUp.x, sFixedUp.y, sFixedUp.z);
                } else {
                    room = -1;
                }
            }
            sFixedRoom = room;
            bool level = VrTweaks::isOn(levelTweak);
            if (level) sLevelMode = strcmp(levelTweak->behaviour, "level-entrance") == 0 ? kLevelEntrance : kLevelFaces;
            sPlanetOff = planetTweak != nullptr && strcmp(planetTweak->behaviour, "planet-off") == 0;
            if (planetTweak != nullptr && strcmp(planetTweak->behaviour, "planet") == 0) {
                cam[47] = sContext.planetSize = planetTweak->planetSize;
                cam[48] = sContext.planetVantage = planetTweak->planetVantage;
                cam[49] = sContext.planetBelow = planetTweak->planetBelow;
                cam[50] = sContext.planetFar = planetTweak->planetFar;
                cam[51] = sContext.planetNear = planetTweak->planetNear;
                snprintf(sContext.planet, sizeof(sContext.planet), "planet");
            }
            // The event camera's shot on now (its camera chunk's name): its
            // own framing (the camera editor's Shot scope) goes over the
            // place's.
            u32 shot = 0;
            if (director->getCurrentCameraMan() == director->mCameraManEvent && director->mCameraManEvent->mChunk != nullptr &&
                director->mCameraManEvent->mChunk->mParamChunkID != nullptr) {
                const char* shotName = director->mCameraManEvent->mChunk->mParamChunkID->mName;
                shot = VrTweaks::shotId(shotName);
                sContext.shot = shot;
                escapeName(shotName, sContext.shotName, sizeof(sContext.shotName));
            }
            // The VR view's distance here, of the global one (a "zoom" tweak).
            const VrTweaks::Entry* zoomTweak = VrTweaks::find(VrTweaks::kZoom, stage, zone, atId, shot);
            if (VrTweaks::isOn(zoomTweak) && zoomTweak->zoomDistance > 0.0f) {
                cam[52] = sContext.zoomDistance = zoomTweak->zoomDistance;
                snprintf(sContext.zoom, sizeof(sContext.zoom), "zoom");
            }
            const VrTweaks::Entry* cutTweak = zone != nullptr ? VrTweaks::find(VrTweaks::kCutaway, stage, zone, atId) : nullptr;
            sCutawayMode = cutTweak == nullptr ? 0 : strcmp(cutTweak->behaviour, "cutaway-off") == 0 ? 1 : strcmp(cutTweak->behaviour, "cutaway") == 0 ? 2 : 0;
            if (sCutawayMode != 0) snprintf(sContext.cutaway, sizeof(sContext.cutaway), "%s", cutTweak->behaviour);
            const VrTweaks::Entry* flightTweak = zone != nullptr ? VrTweaks::find(VrTweaks::kFlight, stage, zone, atId) : nullptr;
            sFlightFollow = VrTweaks::isOn(flightTweak) && strcmp(flightTweak->behaviour, "flight-follow") == 0;
            if (sFlightFollow) snprintf(sContext.flight, sizeof(sContext.flight), "flight-follow");
            // Gravity changes turned smoothly here, or with a blink (a
            // "gravity-smooth" / "gravity-blink" tweak; else the global
            // gravity_smooth).
            const VrTweaks::Entry* gravityTweak = zone != nullptr ? VrTweaks::find(VrTweaks::kGravity, stage, zone, atId) : nullptr;
            sGravityTurns = gravityTweak == nullptr ? 0 : strcmp(gravityTweak->behaviour, "gravity-smooth") == 0 ? 2 : 1;
            if (sGravityTurns != 0) snprintf(sContext.gravityTurns, sizeof(sContext.gravityTurns), "%s", gravityTweak->behaviour);
            const VrTweaks::Entry* demoTweak = zone != nullptr ? VrTweaks::find(VrTweaks::kDemo, stage, zone, atId) : nullptr;
            sDemoShots = VrTweaks::isOn(demoTweak);
            if (sDemoShots) snprintf(sContext.demo, sizeof(sContext.demo), "demo-shots");
            // The VR view's framing here (the camera editor's offset, turn,
            // tilt and world size; words 53-58), and where each camera value
            // comes from, for the editor.
            const VrTweaks::Entry* offsetTweak = VrTweaks::find(VrTweaks::kOffset, stage, zone, atId, shot);
            const VrTweaks::Entry* turnTweak = VrTweaks::find(VrTweaks::kTurn, stage, zone, atId, shot);
            const VrTweaks::Entry* tiltTweak = VrTweaks::find(VrTweaks::kTilt, stage, zone, atId, shot);
            const VrTweaks::Entry* worldTweak = VrTweaks::find(VrTweaks::kWorld, stage, zone, atId, shot);
            if (VrTweaks::isOn(offsetTweak)) {
                cam[53] = sContext.offset[0] = offsetTweak->offsetX;
                cam[54] = sContext.offset[1] = offsetTweak->offsetY;
                cam[55] = sContext.offset[2] = offsetTweak->offsetZ;
            }
            if (VrTweaks::isOn(turnTweak)) cam[56] = sContext.turnYaw = turnTweak->turnYaw;
            if (VrTweaks::isOn(tiltTweak)) cam[57] = sContext.tiltDeg = tiltTweak->tiltDeg;
            if (VrTweaks::isOn(worldTweak) && worldTweak->worldScale > 0.0f) cam[58] = sContext.worldScale = worldTweak->worldScale;
            // A view held as it was set (the camera editor's "This view"):
            // it holds every framing of its own, so the place's distance,
            // offset, turn, tilt and world size don't go on top.
            if (viewTweak != nullptr && strcmp(viewTweak->behaviour, "fixed-pose") == 0 && viewTweak->poseCount == 14 && room < 0) {
                flags |= PORT_GX_CAMERA_POSE;
                for (s32 k = 0; k < 14; k++) cam[59 + k] = viewTweak->pose[k];
                cam[52] = cam[53] = cam[54] = cam[55] = cam[56] = cam[57] = cam[58] = 0.0f;
                snprintf(sContext.view, sizeof(sContext.view), "fixed-pose");
            }
            const VrTweaks::Entry* sourced[PORT_VR_VALUE_COUNT] = {zoomTweak, offsetTweak, turnTweak, tiltTweak, worldTweak, levelTweak,
                                                                    planetTweak, towerTweak, viewTweak, cutTweak, demoTweak, flightTweak, gravityTweak};
            for (s32 v = 0; v < PORT_VR_VALUE_COUNT; v++) sContext.source[v] = (signed char)VrTweaks::scopeOf(sourced[v]);
            sContext.tweaksVersion = port_vr_tweaks_version();
            // Each scope's own lines (the zone's, the camera area's), for the
            // camera editor to change one value and keep the rest.
            static const s32 kValueGroup[PORT_VR_VALUE_COUNT] = {VrTweaks::kZoom,   VrTweaks::kOffset, VrTweaks::kTurn,  VrTweaks::kTilt,
                                                                  VrTweaks::kWorld,  VrTweaks::kLevel,  VrTweaks::kPlanet, VrTweaks::kTower,
                                                                  VrTweaks::kView,   VrTweaks::kCutaway, VrTweaks::kDemo,  VrTweaks::kFlight,
                                                                  VrTweaks::kGravity};
            for (s32 v = 0; v < PORT_VR_VALUE_COUNT; v++) {
                bool tower = kValueGroup[v] == VrTweaks::kTower;
                const char* z = tower ? cameraZone : zone;
                s32 a = tower ? cameraAreaId : atId;
                const VrTweaks::Entry* zoneLine = z != nullptr ? VrTweaks::find(kValueGroup[v], stage, z, -1) : nullptr;
                const VrTweaks::Entry* areaLine = z != nullptr && a >= 0 ? VrTweaks::find(kValueGroup[v], stage, z, a) : nullptr;
                if (areaLine != nullptr && areaLine->areaCount == 0) areaLine = nullptr;
                // (A shot's line needs no zone: "*".)
                const VrTweaks::Entry* shotLine = shot != 0 ? VrTweaks::find(kValueGroup[v], stage, z, a, shot) : nullptr;
                if (shotLine != nullptr && shotLine->shotCount == 0) shotLine = nullptr;
                const VrTweaks::Entry* lines[3] = {zoneLine, areaLine, shotLine};
                static const s32 kScopes[3] = {PORT_VR_SCOPE_ZONE, PORT_VR_SCOPE_AREA, PORT_VR_SCOPE_SHOT};
                for (s32 k = 0; k < 3; k++) {
                    PortVrScopeValues& s = sContext.scoped[kScopes[k]];
                    const VrTweaks::Entry* e = lines[k];
                    s.has[v] = e == nullptr ? 0 : e->fromOverlay ? 2 : 1;
                    if (e == nullptr) continue;
                    snprintf(s.behaviour[v], sizeof(s.behaviour[v]), "%s", e->behaviour);
                    switch (v) {
                    case PORT_VR_VALUE_DISTANCE: s.zoom = e->zoomDistance; break;
                    case PORT_VR_VALUE_OFFSET:
                        s.offset[0] = e->offsetX;
                        s.offset[1] = e->offsetY;
                        s.offset[2] = e->offsetZ;
                        break;
                    case PORT_VR_VALUE_TURN: s.turn = e->turnYaw; break;
                    case PORT_VR_VALUE_TILT: s.tilt = e->tiltDeg; break;
                    case PORT_VR_VALUE_WORLD: s.world = e->worldScale; break;
                    case PORT_VR_VALUE_PLANET:
                        s.planet[0] = e->planetSize;
                        s.planet[1] = e->planetVantage;
                        s.planet[2] = e->planetBelow;
                        s.planet[3] = e->planetFar;
                        s.planet[4] = e->planetNear;
                        break;
                    default: break;
                    }
                }
            }
            snprintf(sContext.stage, sizeof(sContext.stage), "%s", stage != nullptr ? stage : "-");
            snprintf(sContext.zone, sizeof(sContext.zone), "%s", zone != nullptr ? zone : "-");
            sContext.area = atId;
            snprintf(sContext.cameraZone, sizeof(sContext.cameraZone), "%s", cameraZone != nullptr ? cameraZone : "-");
            snprintf(sContext.cameraArea, sizeof(sContext.cameraArea), "%s", area != nullptr && area[0] != 0 && (unsigned char)area[2] < 0x80 ? area : "-");
            snprintf(sContext.cameraType, sizeof(sContext.cameraType), "%s", type != nullptr ? type : "-");
            if (room >= 0) snprintf(sContext.view, sizeof(sContext.view), "fixed-view");
            if (level && room < 0) snprintf(sContext.level, sizeof(sContext.level), "%s", levelTweak->behaviour);
            if (sPlanetOff) snprintf(sContext.planet, sizeof(sContext.planet), "planet-off");
            sContext.valid = stage != nullptr;
            // (Which up it holds depends on Mario's gravity: below.)
            bool wasLevel = sLevelZone;
            sLevelZone = level && room < 0;
            s32 levelZoneId = sLevelZone ? (s32)at->mZoneID : -1;
            sLevelEntered = sLevelZone && (!wasLevel || levelZoneId != sLevelZoneId);
            sLevelZoneId = levelZoneId;
            if (sLevelZone) {
                sLevelUp.set(0.0f, 1.0f, 0.0f);
                if (at->mZoneID > 0) {
                    MR::getZonePlacementMtx(at->mZoneID)->mult33(sLevelUp, sLevelUp);
                    sLevelUp.normalize();
                }
            }
            if (room >= 0) {
                flags |= PORT_GX_CAMERA_FIXED_VIEW;
                cam[34] = sFixedEye.x;
                cam[35] = sFixedEye.y;
                cam[36] = sFixedEye.z;
                cam[37] = sFixedCentre.x;
                cam[38] = sFixedCentre.y;
                cam[39] = sFixedCentre.z;
                cam[40] = sFixedUp.x;
                cam[41] = sFixedUp.y;
                cam[42] = sFixedUp.z;
            } else if (chosen && type != nullptr && chunk->mGeneralParam != nullptr && strncmp(type, "CAM_TYPE_", 9) == 0 &&
                       (strstr(type, "TOWER") != nullptr || strcmp(type, "CAM_TYPE_TRUNDLE") == 0)) {
                const CameraGeneralParam* general = chunk->mGeneralParam;
                flags |= PORT_GX_CAMERA_TOWER;
                snprintf(sContext.tower, sizeof(sContext.tower), "tower");
                if (strcmp(type, "CAM_TYPE_INWARD_TOWER") == 0) flags |= PORT_GX_CAMERA_TOWER_INWARD;
                if (strcmp(type, "CAM_TYPE_TRUNDLE") == 0) flags |= PORT_GX_CAMERA_TOWER_TRUNDLE;
                // In the world, as those cameras place them (their zone's
                // placement: Camera::setZoneMtx; identity in the main zone).
                TVec3f point = general->mWPoint, axis = general->mAxis;
                s32 zoneId = chunk->mParamChunkID != nullptr ? (s32)chunk->mParamChunkID->mZoneID : 0;
                if (zoneId > 0) {
                    const TPos3f* zoneMtx = MR::getZonePlacementMtx(zoneId);
                    zoneMtx->mult(point, point);
                    zoneMtx->mult33(axis, axis);
                }
                cam[34] = point.x;
                cam[35] = point.y;
                cam[36] = point.z;
                cam[37] = axis.x;
                cam[38] = axis.y;
                cam[39] = axis.z;
            }
        }
        // Carried along a path (a vine to the next planet;
        // port_vr_transit_begin_span), and until Mario is on the ground
        // after it: the VR view shows the whole path, held still.
        {
            static bool sSpan = false;
            static f32 sSpanFrom[3], sSpanTo[3];
            f32 from[3], to[3];
            if (MR::isExistMario() && port_vr_transit_span(from, to)) {
                if (!sSpan) port_log("vr event: carried along a path %.0f units long", TVec3f(to[0] - from[0], to[1] - from[1], to[2] - from[2]).length());
                sSpan = true;
                memcpy(sSpanFrom, from, sizeof(from));
                memcpy(sSpanTo, to, sizeof(to));
            } else if (sSpan && (!MR::isExistMario() || MR::isOnGroundPlayer())) {
                sSpan = false;
            }
            if (sSpan) {
                flags |= PORT_GX_CAMERA_SPAN;
                memcpy(&cam[34], sSpanFrom, sizeof(sSpanFrom));
                memcpy(&cam[37], sSpanTo, sizeof(sSpanTo));
            }
            // A launch star's flight, its path known at the launch
            // (SpinDriverShootPath::calcVrFraming), until Mario is down:
            // shown whole, the world held still, where it is short enough
            // for him to stay readable (10000 units: the world at a fifth of
            // its size at most), else followed facing the flight from the
            // launch.  Either way no blinks mid-flight, which measuring his
            // heading from his speed made (replay 20261107-125608, marks
            // 3-4).
            // (Followed only, a zone's "flight-follow" tweak, or everywhere:
            // the Dev tab's dev_flight_follow; the zone is the launch's,
            // held through the flight.)
            static bool sFlightPath = false, sFlightFollowed = false;
            static f32 sFlightFrom[3], sFlightTo[3];
            if (MR::isExistMario() && port_vr_transit_flight_path(from, to)) {
                if (!sFlightPath) sFlightFollowed = sFlightFollow || port_vr_flight_follow() != 0;
                if (!sFlightPath) {
                    port_log("vr event: launch star flight, its path %.0f units across",
                             TVec3f(to[0] - from[0], to[1] - from[1], to[2] - from[2]).length());
                }
                sFlightPath = true;
                memcpy(sFlightFrom, from, sizeof(from));
                memcpy(sFlightTo, to, sizeof(to));
            } else if (sFlightPath && (!MR::isExistMario() || MR::isOnGroundPlayer())) {
                sFlightPath = false;
            }
            if (sFlightPath && !sSpan) {
                flags |= PORT_GX_CAMERA_FLIGHT_PATH;
                TVec3f a(sFlightFrom[0], sFlightFrom[1], sFlightFrom[2]), b(sFlightTo[0], sFlightTo[1], sFlightTo[2]);
                // (PETARI_FLIGHT_FRAME_MAX=<units>: another limit, to try it.)
                static const f32 sFrameMax = getenv("PETARI_FLIGHT_FRAME_MAX") != nullptr ? (f32)atof(getenv("PETARI_FLIGHT_FRAME_MAX")) : 10000.0f;
                if (a.distance(b) <= sFrameMax && !sFlightFollowed) flags |= PORT_GX_CAMERA_SPAN;
                memcpy(&cam[34], sFlightFrom, sizeof(sFlightFrom));
                memcpy(&cam[37], sFlightTo, sizeof(sFlightTo));
            }
        }
        // (The file select stage has a Mario of its own, hidden: not the
        // player.)
        if (MR::isExistMario() && !MR::isStageFileSelect()) {
            const TVec3f* player = MR::getPlayerCenterPos();
            cam[27] = player->x;
            cam[28] = player->y;
            cam[29] = player->z;
            // The VR view keeps this up: the camera's own idea of up
            // (its watch-up vector) flips during some camera modes.  It is
            // the gravity field where Mario is (radial round a planet,
            // constant over flat ground), not his own gravity, which leans
            // with the slope under his feet while he stands on it: every
            // hill and small object tilted the world.  His own where the
            // field has none (PETARI_UP_MARIO=1: always, as before).
            static const bool sUpMario = getenv("PETARI_UP_MARIO") != nullptr;
            const TVec3f* marioGravity = MR::getPlayerGravity();
            TVec3f field(0.0f, 0.0f, 0.0f);
            GravityInfo fieldInfo;
            if (!sUpMario) {
                MR::calcGravityVectorOrZero(MarioAccess::getPlayerActor(), *player, &field, &fieldInfo, 0);
            }
            const TVec3f* gravity = field.dot(field) < 1e-6f ? marioGravity : &field;
            if (gravity == &field) {
                field.normalize();
            }
            cam[30] = -gravity->x;
            cam[31] = -gravity->y;
            cam[32] = -gravity->z;
            // A level zone (level-faces, level-entrance): the up the VR view holds there
            // (PORT_GX_CAMERA_LEVEL, words 40-42).
            // An entrance zone holds the up he came in with.
            // (Taken once he is on the ground in it: coming in through a pipe
            // it was taken mid-pipe, his gravity still the last planet's.)
            if (sLevelZone && sLevelMode == kLevelEntrance) {
                static TVec3f sEntranceUp(0.0f, 1.0f, 0.0f);
                static bool sEntrancePending = false;
                if (sLevelEntered) sEntrancePending = true;
                if (sEntrancePending && MR::isOnGroundPlayer()) {
                    sEntrancePending = false;
                    sEntranceUp.set(-gravity->x, -gravity->y, -gravity->z);
                    port_log("vr event: level zone %s from its entrance, up %.2f %.2f %.2f", MR::getZoneNameFromZoneId(sLevelZoneId), sEntranceUp.x,
                             sEntranceUp.y, sEntranceUp.z);
                }
                if (!sEntrancePending) {
                    flags |= PORT_GX_CAMERA_LEVEL;
                    cam[40] = sEntranceUp.x;
                    cam[41] = sEntranceUp.y;
                    cam[42] = sEntranceUp.z;
                }
            } else if (sLevelZone) {
                // Faces: the face he is on is the one his up is nearest (the
                // zone's up or down, past 0.7: no flip-flopping at the edge).
                // On it, its horizon; nearing the edge, round a disc's rim or
                // a bean's end (the disc's or the planet's own gravity), the
                // horizon goes over to his up, so the turn to the other face
                // goes with him.  A sphere's gravity leant the whole world
                // near the ends of Good Egg's bean planet (SoramameZone).  On
                // other gravity there (a pillar's, a platform's) the face's
                // horizon holds.
                static f32 sLevelSide = 1.0f;
                TVec3f his(-gravity->x, -gravity->y, -gravity->z);
                f32 d = his.dot(sLevelUp);
                if (d > 0.7f) sLevelSide = 1.0f;
                if (d < -0.7f) sLevelSide = -1.0f;
                const char* kind = gravity == &field ? gravityKind(fieldInfo.mGravityInstance) : "none";
                bool round = strcmp(kind, "disk") == 0 || strcmp(kind, "disk torus") == 0 || strcmp(kind, "point") == 0;
                TVec3f face = sLevelUp * sLevelSide;
                TVec3f held = face;
                if (round) {
                    // 0 on the face (|d| 0.9 and over), 1 at the edge (0.5 and under).
                    f32 t = (0.9f - fabsf(d)) / 0.4f;
                    t = t < 0.0f ? 0.0f : (t > 1.0f ? 1.0f : t);
                    t = t * t * (3.0f - 2.0f * t);
                    held = face * (1.0f - t) + his * t;
                    if (held.length() < 1e-3f) held = his;
                    held.normalize();
                }
                flags |= PORT_GX_CAMERA_LEVEL;
                cam[40] = held.x;
                cam[41] = held.y;
                cam[42] = held.z;
            }
            // The planet's radius, for the VR view's small planet view: only
            // a sphere's gravity (PointGravity) makes one, its radius
            // Mario's distance from its centre, taken as he stands on it.
            // It holds while he is on other gravity near it (a pillar or a
            // platform on it, whose own gravity points elsewhere) and ends
            // once he stands under other gravity away from it, so the view
            // never changes mid-planetoid.  The field turning across him (the
            // way it was measured before) made a small planet of a disc's
            // rim and of the corners between flat faces, toggling the view on
            // and off on Good Egg's first planet.  0: none (flat).
            {
                static const PlanetGravity* sSphere = nullptr;
                static TVec3f sSphereCentre(0.0f, 0.0f, 0.0f);
                static f32 sSphereRadius = 0.0f;
                static char sSphereStage[64] = "";
                const char* stageNow = MR::getCurrentStageName();
                if (stageNow != nullptr && strcmp(stageNow, sSphereStage) != 0) {
                    snprintf(sSphereStage, sizeof(sSphereStage), "%s", stageNow);
                    sSphere = nullptr;
                }
                // Far off it at once (a pipe or a launch star away): its view
                // ended only when he landed, then zoomed back in.
                if (sSphere != nullptr && player->distance(sSphereCentre) > sSphereRadius * 3.0f + 2000.0f) {
                    port_log("vr event: small planet: off it");
                    sSphere = nullptr;
                }
                if (!sUpMario && MR::isOnGroundPlayer()) {
                    GravityInfo info;
                    TVec3f g(0.0f, 0.0f, 0.0f);
                    MR::calcGravityVectorOrZero(MarioAccess::getPlayerActor(), *player, &g, &info, 0);
                    const PlanetGravity* body = info.mGravityInstance;
                    static const bool sGravityKindLog = getenv("PETARI_CAMLOG") != nullptr || getenv("PETARI_CUBEDUMP") != nullptr;
                    static const PlanetGravity* sLoggedBody = nullptr;
                    if (sGravityKindLog && body != sLoggedBody) {
                        sLoggedBody = body;
                        port_log("gravlog: standing in %s gravity at %.0f %.0f %.0f", gravityKind(body), player->x, player->y, player->z);
                    }
                    if (body != nullptr && strcmp(gravityKind(body), "point") == 0) {
                        if (body != sSphere) {
                            port_log("vr event: small planet: on a sphere's gravity, radius %.0f",
                                     static_cast< const PointGravity* >(body)->mTranslation.distance(*player));
                        }
                        sSphere = body;
                        sSphereCentre = static_cast< const PointGravity* >(body)->mTranslation;
                        sSphereRadius = sSphereCentre.distance(*player);
                    } else if (sSphere != nullptr && player->distance(sSphereCentre) > sSphereRadius * 1.5f + 500.0f) {
                        port_log("vr event: small planet: off it");
                        sSphere = nullptr;
                    }
                }
                cam[33] = sSphere != nullptr && !sPlanetOff ? sSphereRadius : 0.0f;
                static const bool sRadiusLog = getenv("PETARI_CAMLOG") != nullptr;
                static s32 sRadiusLogFrame = 0;
                if (sRadiusLog && ++sRadiusLogFrame % 30 == 0) {
                    OSReport("gravlog: ground radius %.0f\n", cam[33]);
                }
            }
            // Where Mario is, published; logged ("vr context") once it has
            // held for half a second (a camera area's edge flickers), so a
            // session's log tells where it went (tools/camera_survey.py).
            {
                snprintf(sContext.gravity, sizeof(sContext.gravity), "%s", gravity == &field ? gravityKind(fieldInfo.mGravityInstance) : "own");
                sContext.planetRadius = cam[33];
                port_vr_set_context(&sContext);
                static char sLogged[256] = "", sCandidate[256] = "";
                static u32 sCandidateFrame = 0;
                char key[256];
                snprintf(key, sizeof(key), "%s|%s|%d|%s|%s|%s|%s|%s|%s|%s|%d", sContext.stage, sContext.zone, sContext.area, sContext.cameraArea,
                         sContext.gravity, sContext.tower, sContext.view, sContext.level, sContext.planet, sContext.cameraType, cam[33] > 0.0f);
                if (strcmp(key, sCandidate) != 0) {
                    snprintf(sCandidate, sizeof(sCandidate), "%s", key);
                    sCandidateFrame = sContext.frame;
                } else if (strcmp(key, sLogged) != 0 && sContext.frame - sCandidateFrame >= 30) {
                    snprintf(sLogged, sizeof(sLogged), "%s", key);
                    char text[320];
                    port_vr_context_text(text, sizeof(text));
                    port_log("vr context: frame %u: %s", sCandidateFrame, text);
                }
            }
            static const bool sGravLog = getenv("PETARI_CAMLOG") != nullptr;
            static s32 sGravLogFrame = 0;
            if (sGravLog && ++sGravLogFrame % 30 == 0) {
                OSReport("gravlog: field %.2f %.2f %.2f, Mario's %.2f %.2f %.2f%s\n", -field.x, -field.y, -field.z, -marioGravity->x, -marioGravity->y,
                         -marioGravity->z, MR::isOnGroundPlayer() ? " on the ground" : "");
            }
            flags |= PORT_GX_CAMERA_PLAYER;
            if (MR::isOnGroundPlayer()) {
                flags |= PORT_GX_CAMERA_GROUNDED;
            }
            // The VR view centres Mario, except while the game camera shows
            // something else: the galaxy's opening shots, and event cameras
            // (a demo's) watching a point really far from him (over 8000
            // units: a star's grab, shown away from the planet; the
            // Observatory's return): the VR view goes there behind a blink.
            // Nearer, as a star or a vine appearing on the planet or a boss
            // coming in, it stays on him without cuts (it was 2500: those
            // cut away and back), and the player looks round for it.
            static bool sShowingElsewhere = false;
            CameraDirector* director = MR::getCameraDirector();
            bool eventCamera = director->getCurrentCameraMan() == director->mCameraManEvent;
            f32 watchDistance = pose->mWatchPos.distance(*player);
            // (A launch star's flight camera watches the far end of the
            // flight: the VR view stays on Mario through it, the rig's own
            // flight follow, and until he is back on the ground after it,
            // while that camera may still be on.)
            static bool sAfterCarried = false;
            sAfterCarried = carried || (sAfterCarried && !MR::isOnGroundPlayer());
            // (Where demos are the game camera's shots, held still: every
            // demo camera, there.)
            // (Also a demo starting as he lands there after a launch star,
            // the Dino Piranha's opening; not the flight's own camera.)
            bool demoShots = sDemoShots && eventCamera && !carried && (!sAfterCarried || MR::isDemoActive());
            // A star's grab: Mario posing with it, faced head on and level
            // (PORT_GX_CAMERA2_FACE_PLAYER), not the game camera's swoop
            // round him (shown away from him, it cut away and back in a
            // frame, then followed the camera's roll).
            bool starGet = false;
            if (eventCamera && director->mCameraManEvent->mChunk != nullptr && director->mCameraManEvent->mChunk->mParamChunkID != nullptr) {
                const char* name = director->mCameraManEvent->mChunk->mParamChunkID->mName;
                starGet = strstr(name, "PowerStarGet") != nullptr || strstr(name, "GrandStarGet") != nullptr;
            }
            if (starGet) flags2 |= PORT_GX_CAMERA2_FACE_PLAYER;
            sShowingElsewhere = eventCamera && !starGet && (demoShots || (!sAfterCarried && watchDistance > (sShowingElsewhere ? 6000.0f : 8000.0f)));
            if (demoShots) flags |= PORT_GX_CAMERA_SHOTS;
            if (sGravityTurns == 2 || (sGravityTurns == 0 && port_vr_gravity_smooth())) flags |= PORT_GX_CAMERA_GRAVITY_SMOOTH;
            if (!sShowingElsewhere && !isNerve(GET_NERVE(GameScene, GameSceneScenarioOpeningCamera))) {
                flags |= PORT_GX_CAMERA_CENTRE_PLAYER;
            }
            // A demo's camera turned far from the VR view's facing (Mario
            // posing with a star, facing the camera) is followed behind a
            // blink, and the facing comes back after it (the rig's "facing").
            if (eventCamera && !sAfterCarried) {
                flags |= PORT_GX_CAMERA_EVENT;
            }
            // Is level geometry between the headset and Mario?  The VR layer
            // then cuts it away.  The ray stops short of Mario's centre so the
            // ground he stands on does not count.  Not where the game's own
            // camera has him hidden too: there the stage hides him on purpose
            // (inside Good Egg's glass tower, ReverseGravityTowerZone; the
            // game shows his silhouette), and cutting a hole only showed the
            // tower's far side.  A "cutaway-off" camera tweak never cuts in
            // its place, "cutaway" always does (as before).
            f32 head[12] = {}, tanX, tanY;
            bool vrEye = port_vr_cull_view(head, &tanX, &tanY) != 0;
            TVec3f eye(head[3], head[7], head[11]);
            auto hiddenFrom = [&](const TVec3f& from) {
                TVec3f toPlayer(player->x - from.x, player->y - from.y, player->z - from.z);
                f32 dist = toPlayer.length();
                if (dist <= 150.0f) return false;
                toPlayer.scale((dist - 100.0f) / dist);
                return MR::getFirstPolyOnLineToMap(nullptr, nullptr, from, toPlayer) != 0;
            };
            if (vrEye && sCutawayMode != 1 && hiddenFrom(eye) && (sCutawayMode == 2 || sShowingElsewhere || !hiddenFrom(pose->mPos))) {
                flags |= PORT_GX_CAMERA_OCCLUDED;
            }
            static const bool sCamLog = getenv("PETARI_CAMLOG") != nullptr;
            if (sCamLog) {
                logCameraForVr(*player, TVec3f(-gravity->x, -gravity->y, -gravity->z), pose->mWatchPos, vrEye ? &eye : nullptr, flags);
            }
        }
        memcpy(&cam[25], &flags, 4);
        {
            static char sLastStage[64] = "";
            const char* stageNow = MR::getCurrentStageName();
            if (stageNow != nullptr && strcmp(stageNow, sLastStage) != 0) {
                snprintf(sLastStage, sizeof(sLastStage), "%s", stageNow);
                flags2 |= PORT_GX_CAMERA2_NEW_SCENE;
            }
        }
        memcpy(&cam[73], &flags2, 4);
        cam[26] = MR::getAspect();
        // A galaxy's scenario select, drawn over this scene, hands the VR
        // layer its own camera (ScenarioSelectScene::draw) while its stars
        // are being chosen.  Once one is (its layout leaving over the
        // galaxy's opening shots), this scene's camera is the frame's again:
        // the frame's first camera applies, and this scene draws first.
        const GameSystemSceneController* sceneController = SingletonHolder< GameSystem >::get()->mSceneController;
        bool scenarioSelect = sceneController != nullptr && sceneController->mScenarioSelectScene != nullptr &&
                              sceneController->mScenarioSelectScene->isScenarioSelecting();
        if (!scenarioSelect) {
            port_gx_camera(cam);
        }
        // The presentation and the game camera as they change, for the log.
        logVrEvents(flags, pointerMode);
        port_vr_set_frame_vr_view((flags & PORT_GX_CAMERA_VR_VIEW) != 0);
    }
#endif
    MR::loadProjectionMtx();
    MR::setDefaultViewportAndScissor();
    GXSetColorUpdate(GX_TRUE);
    GXSetAlphaUpdate(GX_TRUE);
    GXSetDstAlpha(GX_TRUE, 0);
    CategoryList::drawOpa(MR::DrawBufferType_ClippedMapParts);
    CategoryList::execute(MR::DrawType_ClipArea);
    CategoryList::execute(MR::DrawType_FallOutFieldDraw);
    SceneFunction::executeDrawBufferListNormalOpaBeforeVolumeShadow();
    GXSetAlphaUpdate(GX_TRUE);
    CategoryList::execute(MR::DrawType_ShadowVolume);
    GXSetColorUpdate(GX_TRUE);
    GXSetDstAlpha(GX_TRUE, 0);
    SceneFunction::executeDrawBufferListNormalOpaBeforeSilhouette();
    CategoryList::execute(MR::DrawType_0x28);
    SceneFunction::executeDrawSilhouetteAndFillShadow();
    SceneFunction::executeDrawAlphaShadow();
    CategoryList::execute(MR::DrawType_BrightSun);
    MR::setLensFlareDrawSyncToken();
    GXSetAlphaUpdate(GX_FALSE);
    GXSetDstAlpha(GX_FALSE, 0);
    SceneFunction::executeDrawBufferListNormalOpa();
    SceneFunction::executeDrawListOpa();
    CategoryList::drawOpa(MR::DrawBufferType_UNK_0x18);
    SceneFunction::executeDrawBufferListNormalXlu();
    SceneFunction::executeDrawListXlu();
    CategoryList::drawXlu(MR::DrawBufferType_UNK_0x18);
    CategoryList::execute(MR::DrawType_ShadowSurface);
    CategoryList::execute(MR::DrawType_EffectDraw3D);
    CategoryList::execute(MR::DrawType_EffectDrawForBloomEffect);
    CategoryList::execute(MR::DrawType_CenterScreenBlur);
    CategoryList::execute(MR::DrawType_CaptureScreenIndirect);
    SceneFunction::executeDrawAfterIndirect();
    CategoryList::execute(MR::DrawType_0x33);
    MR::setStarPointerDrawSyncToken();
    MR::setTalkDirectorDrawSyncToken();
#ifdef TARGET_PC
    // The scene's depth, before the image effects: the VR renderer keeps it
    // for SpaceWarp (the frame ends with a Z clear).
    port_gx_marker(PORT_GX_MARK_SCENE_DEPTH);
#endif
    SceneFunction::executeDrawImageEffect();
    GXSetDither(GX_TRUE);
    MR::loadViewMtx();
    MR::loadProjectionMtx();
    CategoryList::execute(MR::DrawType_EffectDrawAfterImageEffect);
    MR::loadViewMtx();
    MR::loadProjectionMtx();
    MR::loadLightPlayer();
    CategoryList::execute(MR::DrawType_0x24);
    CategoryList::execute(MR::DrawType_0x3B);
#ifdef TARGET_PC
    // A full-screen draw writing depth only: VR eyes skip it when nothing
    // reads their depth after it (the HUD has a target of its own).
    port_gx_marker(PORT_GX_MARK_ZCLEAR_BEGIN);
    MR::clearZBuffer();
    port_gx_marker(PORT_GX_MARK_ZCLEAR_END);
#else
    MR::clearZBuffer();
#endif
}

void GameScene::draw2D() const {
    if (isPlayMovie()) {
        SceneFunction::executeDrawList2DMovie();
    } else {
        SceneFunction::executeDrawList2DNormal();
    }

    CategoryList::execute(MR::DrawType_CameraCover);
    CategoryList::execute(MR::DrawType_LayoutOnPause);
    mPauseSeq->draw();
    MR::drawInitFor2DModel();
    CategoryList::drawOpa(MR::DrawBufferType_0x26);
    CategoryList::drawXlu(MR::DrawBufferType_0x26);
    CategoryList::execute(MR::DrawType_WipeLayout);
}

bool GameScene::isValidScenarioOpeningCamera() const {
    return MR::hasStartAnimCamera() != false;
}

void GameScene::drawOdhCapture() const {
    if (!_29) {
        return;
    }

    if (!MR::isRequestedCaptureOdhImage()) {
        return;
    }

    MR::setPortCaptureOdhImage();
    CategoryList::execute(MR::DrawType_MessageBoardCapture);
    MR::captureOdhImage();
    MR::reinitGX();
}

void GameScene::startStagePlayFirst() {
    if (isValidScenarioOpeningCamera()) {
        setNerve(GET_NERVE(GameScene, GameSceneScenarioOpeningCamera));

        if (!MR::isBeginScenarioStarter()) {
            MR::stopSubBGM(0);
            MR::stopStageBGM(0);
            MR::startStageBGMFromStageName("Game", MR::getCurrentStageName(), MR::getCurrentScenarioNo());
        }
    } else if (MR::isBeginScenarioStarter()) {
        MR::forceToBlankCinemaFrame();
        MR::forceOpenWipeFade();
        setNerve(GET_NERVE(GameScene, GameSceneScenarioStarter));
    } else {
        if (MR::isStageBeginFadeWipe()) {
            MR::openWipeFade(180);
        } else if (MR::isStageBeginTitleWipe()) {
            MR::openWipeFade(30);
        } else if (MR::isStageBeginWithoutWipe()) {
            MR::forceOpenWipeFade();
        } else {
            MR::openWipeCircle();
        }

        MR::stopSubBGM(0);
        MR::stopStageBGM(0);
        MR::startStageBGMFromStageName("Game", MR::getCurrentStageName(), MR::getCurrentScenarioNo());
        MR::executeOnWelcomeAndRetry();
        setNerve(GET_NERVE(GameScene, GameSceneAction));
    }
}

void GameScene::startStagePlayRetry() {
    MR::openWipeCircle();

    if (MR::isEqualStageName("SurfingLv1Galaxy") && MR::getPlayerRestartIdInfo()->_0 == 1) {
        MR::stopSubBGM(0);
        MR::stopStageBGM(0);
    } else if (MR::isEqualStageName("SurfingLv2Galaxy") && MR::getPlayerRestartIdInfo()->_0 == 1) {
        MR::stopSubBGM(0);
        MR::stopStageBGM(0);
    } else {
        MR::stopSubBGM(0);
        MR::stopStageBGM(0);
        MR::startStageBGMFromStageName("Game", MR::getCurrentStageName(), MR::getCurrentScenarioNo());
    }

    MR::executeOnWelcomeAndRetry();
    setNerve(GET_NERVE(GameScene, GameSceneAction));
}

bool GameScene::isPermitToPauseMenu() const {
    return !MR::isStageDisablePauseMenu() && isNerve(GET_NERVE(GameScene, GameSceneAction)) && !MR::isDemoActive() && !MR::isWipeActive() &&
           !MR::isWipeBlank() && !MR::isPlayerDead() && !MR::isPlayerDamaging();
}

void GameScene::requestShowGalaxyMap() {
    setNerve(GET_NERVE(GameScene, GameSceneGalaxyMap));
}

void GameScene::requestStaffRoll() {
    setNerve(GET_NERVE(GameScene, GameSceneStaffRoll));
}

bool GameScene::isDrawMirror() const {
    if (!MR::isExistMirrorCamera()) {
        return false;
    }

    if (isPlayMovie()) {
        return false;
    }

    return MR::isPlayerInAreaObj("MirrorArea");
}

void GameScene::stageClear() {
    if (MR::isFirstStep(this)) {
        if (isNerve(GET_NERVE(GameScene, GameScenePowerStarGet))) {
            mStageClearSeq->startPowerStarGetDemo();
        } else if (isNerve(GET_NERVE(GameScene, GameSceneGrandStarGet))) {
            mStageClearSeq->startGrandStarGetDemo();
        }
    }

    mStageClearSeq->movement();
    SceneFunction::movementStopSceneController();
    SceneFunction::executeMovementList();
}

void GameScene::exeStaffRoll() {
    MR::getSceneNameObjMovementController()->movement();
    CategoryList::execute(MR::MovementType_Layout);
    CategoryList::execute(MR::DrawType_LayoutDecoration);
    CategoryList::execute(MR::MovementType_WipeLayout);
}

void GameScene::exeTimeUp() {
    if (MR::isFirstStep(this)) {
        MR::startGlobalTimerTimeUp();
    }
}

void GameScene::exeGameOver() {
    SceneFunction::movementStopSceneController();
    SceneFunction::executeMovementList();
}

void GameScene::exeGrandStarGet() {
    stageClear();
}

void GameScene::exePowerStarGet() {
    stageClear();
}

void GameScene::exePauseMenu() {
    if (MR::isFirstStep(this)) {
    }

    mPauseSeq->movement();
    CategoryList::execute(MR::MovementType_LayoutOnPause);
}

void GameScene::exeSceneAction() {
    SceneFunction::movementStopSceneController();
    SceneFunction::executeMovementList();
}

void GameScene::exeScenarioStarter() {
    SceneFunction::movementStopSceneController();
    SceneFunction::executeMovementList();
}
