#include "Game/Scene/GameScene.hpp"
#include "Game/Player/MarioAccess.hpp"
#include "Game/LiveActor/HitSensor.hpp"
#include "Game/Player/MarioActor.hpp"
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
#include "Game/Util/AreaObjUtil.hpp"
#endif
#include "Game/System/StarPointerOnOffController.hpp"
#include "Game/Camera/CameraPoseParam.hpp"
#ifdef TARGET_PC
#include "port/replay.h"
#include "port/test_director.h"
#include "Game/Util/GravityUtil.hpp"
#include "Game/Demo/DemoDirector.hpp"
#include "Game/Demo/DemoFunction.hpp"
#endif
#include "Game/Util/CameraUtil.hpp"
#include "Game/Util/DemoUtil.hpp"
#include "Game/Util/DrawUtil.hpp"
#include "Game/Util/EventUtil.hpp"
#include "Game/Util/FileUtil.hpp"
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
            port_replay_player(p->x, p->y, p->z);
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

    // The diorama's event log (always on, a line per change, for working
    // through the game's events): the presentation and why it is flat, and
    // the game camera in use.
    void logVrEvents(u32 flags, s32 pointerMode) {
        static u32 sLoggedFlat = ~0u;
        u32 flat = flags & (PORT_GX_CAMERA_DIORAMA | PORT_GX_CAMERA_FLAT_DEMO | PORT_GX_CAMERA_FLAT_TRANSIT | PORT_GX_CAMERA_FLAT_ARRIVING |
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
            port_log("vr event: %s%s%s, pointer %s (mode %d), stage %s", (flags & PORT_GX_CAMERA_DIORAMA) ? "diorama" : "flat screen",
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
        OSReport("camlog: %s %s %s, watch %.0f up %.0f out, camera %.0f %.0f %.0f, player %.0f %.0f %.0f up %.2f %.2f %.2f%s, diorama on %s, %s\n", kind,
                 type, id, wUp, wSide.length(), cam.x, cam.y, cam.z, player.x, player.y, player.z, up.x, up.y, up.z,
                 (flags & PORT_GX_CAMERA_GROUNDED) ? " on the ground" : "", (flags & PORT_GX_CAMERA_CENTRE_PLAYER) ? "the player" : "the watched point",
                 eyeText);
    }
}  // namespace
#endif

// inline
bool GameScene::isPlayMovie() const {
    return MR::isActiveMoviePlayer() || MR::isMoviePlayingOnSequence() || isNerve(GET_NERVE(GameScene, GameScenePlayMovie));
}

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
        // still bound to the object carrying him: in the diorama he would
        // leave the view mid-flight, while the world turned with the gravity
        // of every planet he passed, and a pipe through a planet would put
        // the viewer inside it (the game camera pulls back to show it whole).
        // Launch stars and pipes are the exception now: the diorama follows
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
        // A galaxy's opening shots: in the diorama, on the point each shot
        // watches behind a blink, the world scaled to the shot
        // (PORT_GX_CAMERA_OVERVIEW).  Mario's flight into the galaxy: as a
        // launch star's, the diorama following him, until he lands.
        // (PETARI_FLAT_ARRIVING=1: both on the flat screen, as before.)
        static const bool sFlatArriving = getenv("PETARI_FLAT_ARRIVING") != nullptr;
        bool opening = isNerve(GET_NERVE(GameScene, GameSceneScenarioOpeningCamera));
        bool flyingIn = isNerve(GET_NERVE(GameScene, GameSceneScenarioStarter));
        bool arriving = sFlatArriving && (opening || flyingIn);
        if (!sFlatArriving && flyingIn && MR::isExistMario()) {
            flight = true;
            carried = true;
        }
        // The title and file select: in the diorama too (PETARI_FLAT_MENU=1:
        // on the flat screen, as before).
        static const bool sFlatMenu = getenv("PETARI_FLAT_MENU") != nullptr;
        bool flatMenu = sFlatMenu && MR::isStageFileSelect();
        // Demos (cutscenes, and conversations: TalkDirector's
        // "\x89\xef\x98\x62", "talk") stay in the diorama.  While the demo's
        // camera watches a point near Mario the diorama stays on him and does
        // not move; once it watches something far away (a star appearing
        // elsewhere, a boss across the arena) the diorama goes there behind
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
            flags |= PORT_GX_CAMERA_DIORAMA;
            if (flight) flags |= PORT_GX_CAMERA_FLIGHT;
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
        // The game camera turning round a structure (the CAM_TYPE_*TOWER
        // cameras, set in the stage's camera areas), in the areas chosen
        // below: the diorama turns round it with Mario too.  Not every tower
        // camera: the whole Comet Observatory is one, and the world turning
        // all through it was uncomfortable; each is chosen where the
        // structure otherwise comes between the player and Mario.  The axis
        // comes from the area's camera parameters, as each of those cameras
        // takes it.  (Stage, camera area as the event log names it: "vr
        // event: camera game CAM_TYPE_TOWER c:000c".)
        static const struct {
            const char* stage;
            const char* area;
        } kTurnRound[] = {
            {"AstroGalaxy", "c:000c"},  // the Observatory's domed tower (replay 20261106-120032, mark 1)
        };
        // A fixed view, in the camera areas chosen below: the diorama puts
        // the player's eyes where the game camera's fixed eye is, facing the
        // area's centre, level (the game camera turns to Mario and tilts),
        // and holds them there but for the head.
        static const struct {
            const char* stage;
            const char* area;
        } kFixedView[] = {
            {"EggStarGalaxy", "c:000a"},  // Good Egg's walled room, from its back (replay 20261106-130451, mark 3)
        };
        cam[34] = cam[35] = cam[36] = 0.0f;
        cam[37] = 0.0f;
        cam[38] = 1.0f;
        cam[39] = 0.0f;
        {
            CameraDirector* director = MR::getCameraDirector();
            const CameraParamChunk* chunk = director->getCurrentCameraMan() == director->mCameraManGame ? director->mCameraManGame->mChunk : nullptr;
            const char* type = chunk != nullptr ? director->mHolder->getNameStrOf(chunk->mCameraTypeIndex) : nullptr;
            const char* area = chunk != nullptr && chunk->mParamChunkID != nullptr ? chunk->mParamChunkID->mName : nullptr;
            const char* stage = MR::getCurrentStageName();
            bool chosen = false;
            for (const auto& c : kTurnRound) {
                chosen = chosen || (area != nullptr && stage != nullptr && strcmp(area, c.area) == 0 && strcmp(stage, c.stage) == 0);
            }
            bool fixedView = false;
            for (const auto& c : kFixedView) {
                fixedView = fixedView || (area != nullptr && stage != nullptr && strcmp(area, c.area) == 0 && strcmp(stage, c.stage) == 0);
            }
            if (fixedView && MR::isExistMario() && chunk->mGeneralParam != nullptr) {
                // The eye: the camera's own fixed one (CAM_TYPE_EYEPOS_FIX:
                // its parameter in the coordinates of the zone the area is
                // placed in, as CameraFixedPoint::calc takes it), else where
                // it is now.  Faced: the centre of the camera area Mario is
                // in, else what the camera watches.
                TVec3f eye = pose->mPos;
                const Camera* camera = director->mCameraManGame->mCamera;
                if (type != nullptr && strcmp(type, "CAM_TYPE_EYEPOS_FIX") == 0 && camera != nullptr) {
                    camera->mZoneMatrix.mult(chunk->mGeneralParam->mWPoint, eye);
                }
                TVec3f facing = pose->mWatchPos;
                const AreaObj* cube = MR::getAreaObj("CubeCamera", *MR::getPlayerPos());
                if (cube != nullptr && (cube->mFormType == AreaForm::Type_Cube1 || cube->mFormType == AreaForm::Type_Cube2)) {
                    TDirBox3f box;
                    MR::calcCubeWorldBox(&box, cube);
                    facing = box._24 + box._0 * (box._30.x * 0.5f) + box._C * (box._30.y * 0.5f) + box._18 * (box._30.z * 0.5f);
                }
                flags |= PORT_GX_CAMERA_FIXED_VIEW;
                static const CameraParamChunk* sLoggedFixed = nullptr;
                if (chunk != sLoggedFixed) {
                    sLoggedFixed = chunk;
                    port_log("vr event: fixed view %s, eye %.0f %.0f %.0f, facing %.0f %.0f %.0f", area, eye.x, eye.y, eye.z, facing.x, facing.y, facing.z);
                }
                cam[34] = eye.x;
                cam[35] = eye.y;
                cam[36] = eye.z;
                cam[37] = facing.x;
                cam[38] = facing.y;
                cam[39] = facing.z;
            } else if (chosen && type != nullptr && chunk->mGeneralParam != nullptr && strncmp(type, "CAM_TYPE_", 9) == 0 && strstr(type, "TOWER") != nullptr) {
                const CameraGeneralParam* general = chunk->mGeneralParam;
                flags |= PORT_GX_CAMERA_TOWER;
                if (strcmp(type, "CAM_TYPE_INWARD_TOWER") == 0) flags |= PORT_GX_CAMERA_TOWER_INWARD;
                cam[34] = general->mWPoint.x;
                cam[35] = general->mWPoint.y;
                cam[36] = general->mWPoint.z;
                cam[37] = general->mAxis.x;
                cam[38] = general->mAxis.y;
                cam[39] = general->mAxis.z;
            }
        }
        // (The file select stage has a Mario of its own, hidden: not the
        // player.)
        if (MR::isExistMario() && !MR::isStageFileSelect()) {
            const TVec3f* player = MR::getPlayerCenterPos();
            cam[27] = player->x;
            cam[28] = player->y;
            cam[29] = player->z;
            // The diorama keeps this up: the camera's own idea of up
            // (its watch-up vector) flips during some camera modes.  It is
            // the gravity field where Mario is (radial round a planet,
            // constant over flat ground), not his own gravity, which leans
            // with the slope under his feet while he stands on it: every
            // hill and small object tilted the world.  His own where the
            // field has none (PETARI_UP_MARIO=1: always, as before).
            static const bool sUpMario = getenv("PETARI_UP_MARIO") != nullptr;
            const TVec3f* marioGravity = MR::getPlayerGravity();
            TVec3f field(0.0f, 0.0f, 0.0f);
            if (!sUpMario) {
                MR::calcGravityVectorOrZero(MarioAccess::getPlayerActor(), *player, &field, nullptr, 0);
            }
            const TVec3f* gravity = field.dot(field) < 1e-6f ? marioGravity : &field;
            if (gravity == &field) {
                field.normalize();
            }
            cam[30] = -gravity->x;
            cam[31] = -gravity->y;
            cam[32] = -gravity->z;
            // The field's radius of curvature at Mario, for the diorama's
            // small planet view: how far its direction turns between two
            // points 300 units either side of him, both ways across (a
            // sphere's turns both ways, a cylinder's one: the larger
            // counts).  0 where it doesn't turn (flat ground).
            if (gravity == &field) {
                TVec3f axis = fabsf(field.y) < 0.9f ? TVec3f(0.0f, 1.0f, 0.0f) : TVec3f(1.0f, 0.0f, 0.0f);
                TVec3f across[2];
                across[0] = field.cross(axis);
                across[0].normalize();
                across[1] = field.cross(across[0]);
                across[1].normalize();
                f32 turn = 0.0f;
                for (s32 i = 0; i < 2; i++) {
                    TVec3f a = *player + across[i] * 300.0f, b = *player - across[i] * 300.0f;
                    TVec3f ga(0.0f, 0.0f, 0.0f), gb(0.0f, 0.0f, 0.0f);
                    MR::calcGravityVectorOrZero(MarioAccess::getPlayerActor(), a, &ga, nullptr, 0);
                    MR::calcGravityVectorOrZero(MarioAccess::getPlayerActor(), b, &gb, nullptr, 0);
                    if (ga.dot(ga) > 1e-6f && gb.dot(gb) > 1e-6f) {
                        ga.normalize();
                        gb.normalize();
                        f32 d = ga.dot(gb);
                        turn = fmaxf(turn, acosf(d > 1.0f ? 1.0f : (d < -1.0f ? -1.0f : d)));
                    }
                }
                cam[33] = turn > 1e-3f ? 600.0f / turn : 0.0f;
                static const bool sRadiusLog = getenv("PETARI_CAMLOG") != nullptr;
                static s32 sRadiusLogFrame = 0;
                if (sRadiusLog && ++sRadiusLogFrame % 30 == 0) {
                    OSReport("gravlog: ground radius %.0f\n", cam[33]);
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
            // The diorama centres Mario, except while the game camera shows
            // something else: the galaxy's opening shots, and event cameras
            // (a demo's) watching a point far from him (a door opening
            // elsewhere): the diorama goes there behind a blink.  An event
            // camera near him, like the one on the Dino Piranha after each
            // hit, still centres him: the diorama shows that anyway.
            static bool sShowingElsewhere = false;
            CameraDirector* director = MR::getCameraDirector();
            bool eventCamera = director->getCurrentCameraMan() == director->mCameraManEvent;
            f32 watchDistance = pose->mWatchPos.distance(*player);
            // (A launch star's flight camera watches the far end of the
            // flight: the diorama stays on Mario through it, the rig's own
            // flight follow, and until he is back on the ground after it,
            // while that camera may still be on.)
            static bool sAfterCarried = false;
            sAfterCarried = carried || (sAfterCarried && !MR::isOnGroundPlayer());
            sShowingElsewhere = eventCamera && !sAfterCarried && watchDistance > (sShowingElsewhere ? 1500.0f : 2500.0f);
            if (!sShowingElsewhere && !isNerve(GET_NERVE(GameScene, GameSceneScenarioOpeningCamera))) {
                flags |= PORT_GX_CAMERA_CENTRE_PLAYER;
            }
            // A demo's camera turned far from the diorama's facing (Mario
            // posing with a star, facing the camera) is followed behind a
            // blink, and the facing comes back after it (the rig's "facing").
            if (eventCamera && !sAfterCarried) {
                flags |= PORT_GX_CAMERA_EVENT;
            }
            // Is level geometry between the headset and Mario?  The VR layer
            // then cuts it away.  The ray stops short of Mario's centre so the
            // ground he stands on does not count.
            f32 head[12] = {}, tanX, tanY;
            bool vrEye = port_vr_cull_view(head, &tanX, &tanY) != 0;
            TVec3f eye(head[3], head[7], head[11]);
            if (vrEye) {
                TVec3f toPlayer(player->x - eye.x, player->y - eye.y, player->z - eye.z);
                f32 dist = toPlayer.length();
                if (dist > 150.0f) {
                    toPlayer.scale((dist - 100.0f) / dist);
                    if (MR::getFirstPolyOnLineToMap(nullptr, nullptr, eye, toPlayer)) {
                        flags |= PORT_GX_CAMERA_OCCLUDED;
                    }
                }
            }
            static const bool sCamLog = getenv("PETARI_CAMLOG") != nullptr;
            if (sCamLog) {
                logCameraForVr(*player, TVec3f(-gravity->x, -gravity->y, -gravity->z), pose->mWatchPos, vrEye ? &eye : nullptr, flags);
            }
        }
        memcpy(&cam[25], &flags, 4);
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
        port_vr_set_frame_diorama((flags & PORT_GX_CAMERA_DIORAMA) != 0);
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
