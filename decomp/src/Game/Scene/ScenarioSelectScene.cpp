#include "Game/Scene/ScenarioSelectScene.hpp"
#include "Game/Camera/CameraContext.hpp"
#include "Game/Effect/EffectSystem.hpp"
#include "Game/Effect/EffectSystemUtil.hpp"
#include "Game/LiveActor/Nerve.hpp"
#include "Game/Screen/CinemaFrame.hpp"
#include "Game/Screen/ScenarioSelectLayout.hpp"
#include "Game/System/GalaxyStatusAccessor.hpp"
#include "Game/System/GameSequenceFunction.hpp"
#include "Game/System/GameSystemFunction.hpp"
#include "Game/Util/CameraUtil.hpp"
#include "Game/Util/DrawUtil.hpp"
#include "Game/Util/LayoutUtil.hpp"
#include "Game/Util/MathUtil.hpp"
#include "Game/Util/MutexHolder.hpp"
#include "Game/Util/NerveUtil.hpp"
#include "Game/Util/SceneUtil.hpp"
#include "Game/Util/ScreenUtil.hpp"
#include "Game/Util/StarPointerUtil.hpp"
#include "Game/Util/SystemUtil.hpp"
#include <revolution/gx/GXEnum.h>
#include <JSystem/J3DGraphBase/J3DDrawBuffer.hpp>
#include <JSystem/J3DGraphBase/J3DSys.hpp>
#include <JSystem/JUtility/JUTVideo.hpp>
#include <stdlib.h>
#ifdef TARGET_PC
#include "port/test_director.h"
#endif

namespace NrvScenarioSelectScene {
    NEW_NERVE(ScenarioSelectSceneNrvDeactive, ScenarioSelectScene, Deactive);
    NEW_NERVE(ScenarioSelectSceneNrvInvalidScenarioSelect, ScenarioSelectScene, InvalidScenarioSelect);
    NEW_NERVE(ScenarioSelectSceneNrvWaitStartScenarioSelect, ScenarioSelectScene, WaitStartScenarioSelect);
    NEW_NERVE(ScenarioSelectSceneNrvStartScenarioSelect, ScenarioSelectScene, StartScenarioSelect);
    NEW_NERVE(ScenarioSelectSceneNrvWaitScenarioSelect, ScenarioSelectScene, WaitScenarioSelect);
    NEW_NERVE(ScenarioSelectSceneNrvWaitResumeInitializeThread, ScenarioSelectScene, WaitResumeInitializeThread);
    NEW_NERVE(ScenarioSelectSceneNrvWaitInitializeEnd, ScenarioSelectScene, WaitInitializeEnd);
    NEW_NERVE(ScenarioSelectSceneNrvWaitDisappearLayout, ScenarioSelectScene, WaitDisappearLayout);
    NEW_NERVE(ScenarioSelectSceneNrvWaitResumeInitializeThreadIfRequestedReset, ScenarioSelectScene, WaitResumeInitializeThreadIfRequestedReset);
    NEW_NERVE(ScenarioSelectSceneNrvWaitResumeInitializeThreadIfCanceledSelect, ScenarioSelectScene, WaitResumeInitializeThreadIfCanceledSelect);
};  // namespace NrvScenarioSelectScene

void ScenarioSelectScene_FORCE_MATCH_SDATA2() {
    (void)1.0f;
    (void)0.0f;
}

namespace {
    J3DDrawBuffer* createDrawBuffer() {
        J3DDrawBuffer* buffer = new J3DDrawBuffer(1);
        buffer->mSortMode = 5;
        return buffer;
    }

    bool tryResumeInitializeThread() {
        const char* thread = "\x83\x56\x81\x5b\x83\x93\x8f\x89\x8a\xfa\x89\xbb";
        if (MR::isSuspendedAsyncExecuteThread(thread)) {
            MR::resumeAsyncExecuteThread(thread);
            return true;
        }

        return false;
    }
};  // namespace

ScenarioSelectScene::ScenarioSelectScene()
    : Scene("\x83\x56\x83\x69\x83\x8a\x83\x49\x91\x49\x91\xf0\x83\x56\x81\x5b\x83\x93"), _14(), _15(), _16(), mScenarioLayout(), mCinemaFrame(), _28(), mEffectSystem(), mCameraContext() {
}

void ScenarioSelectScene::init() {
    _20 = ::createDrawBuffer();
    _24 = ::createDrawBuffer();
#ifdef TARGET_PC
    mVrSkyBuffer = ::createDrawBuffer();
#endif
    mEffectSystem = new EffectSystem("\x83\x47\x83\x74\x83\x46\x83\x4e\x83\x67\x83\x56\x83\x58\x83\x65\x83\x80", false);
    mEffectSystem->initWithoutIter();
    mEffectSystem->entry(MR::getParticleResourceHolder(), 0x300, 0x20);
    mCameraContext = new CameraContext();

    TPos3f view;
    view.setPositionFromLookAt(TVec3f(0.0f, 0.0f, 1000.0f), TVec3f(0.0f, 1.0f, 0.0f), TVec3f(0.0f, 0.0f, 0.0f));
    mCameraContext->setViewMtx(view, false, false, TVec3f(0.0f, 0.0f, 0.0f));

    mScenarioLayout = new ScenarioSelectLayout(mEffectSystem, mCameraContext);
    mScenarioLayout->initWithoutIter();
    mCinemaFrame = new CinemaFrame(false);
    mCinemaFrame->initWithoutIter();
    initNerve(GET_NERVE(ScenarioSelectScene, ScenarioSelectSceneNrvDeactive));
    _14 = 1;
}

void ScenarioSelectScene::start() {
    _15 = 0;
    _16 = 0;
    setNerve(GET_NERVE(ScenarioSelectScene, ScenarioSelectSceneNrvInvalidScenarioSelect));
}

void ScenarioSelectScene::startBackground() {
    start();
    _15 = 1;
}

void ScenarioSelectScene::update() {
    if (!_14) {
        return;
    }

    updateNerve();

    bool res = isExecForeground() && _28 == 0;

    if (res) {
        mScenarioLayout->movement();
        mCinemaFrame->movement();
        MR::Effect::checkEffectSceneUpdate(mEffectSystem);
    }
}

void ScenarioSelectScene::calcAnim() {
    bool res = isExecForeground() && _28 == 0;

    if (res) {
        mScenarioLayout->calcAnim();
        mCinemaFrame->calcAnim();
        MR::Effect::movementEffectNormal(mEffectSystem);
        calcViewAndEntry();
    }
}

void ScenarioSelectScene::calcViewAndEntry() {
    bool res = isExecForeground() && _28 == 0;

    if (res) {
        OSLockMutex(&MR::MutexHolder< 0 >::sMutex);
        setupCameraMtx();
        j3dSys.mDrawBuffer[0] = _20;
        j3dSys.mDrawBuffer[1] = _24;
        mScenarioLayout->calcViewAndEntryStarModel();
#ifdef TARGET_PC
        j3dSys.mDrawBuffer[0] = mVrSkyBuffer;
        j3dSys.mDrawBuffer[1] = mVrSkyBuffer;
        mScenarioLayout->calcViewAndEntryVrSky();
        j3dSys.mDrawBuffer[0] = _20;
        j3dSys.mDrawBuffer[1] = _24;
#endif
        OSUnlockMutex(&MR::MutexHolder< 0 >::sMutex);
    }
}

void ScenarioSelectScene::draw() const {
    bool res = isExecForeground() && _28 == 0;
#ifdef TARGET_PC
    static bool sLoggedRes = false;
    if (res != sLoggedRes) {
        sLoggedRes = res;
        OSReport("vr event: scenario select %s\n", res ? "up (from its own camera)" : "done");
        if (res) {
            port_test_mark("select", "");  // test milestone: the scenario select is up
        }
    }
#endif

    if (res) {
#ifdef TARGET_PC
        // In VR the scenario select is shown from its own camera, as the
        // title and file select are from theirs (PORT_GX_CAMERA_MENU): its
        // stars and backdrop in front of the player, its 2D on the HUD
        // panel.  The scene beneath leaves the frame's camera to it.  The
        // watched point is where the stars stand (ScenarioSelectLayout puts
        // them at the focal length's depth), so they are kMenuDepth away.
        // PETARI_FLAT_SCENARIO=1: on the virtual screen instead.  Sent here,
        // with the draws: the renderer takes a frame's camera for the draws
        // after it (sent from calcViewAndEntry, it missed them, and the
        // stars were drawn with the game's flat projection in both eyes).
        {
            static const bool sFlatScenario = getenv("PETARI_FLAT_SCENARIO") != nullptr;
            float cam[PORT_GX_CAMERA_WORDS] = {};
            const TPos3f& view = mCameraContext->getViewMtx();
            const TPos3f& inv = mCameraContext->getInvViewMtx();
            for (int r = 0; r < 3; r++) {
                for (int col = 0; col < 4; col++) {
                    cam[r * 4 + col] = view.mMtx[r][col];
                }
            }
            f32 fovy = mCameraContext->getFovy();
            f32 depth = (JUTVideo::getManager()->getEfbHeight() * 0.5f) / MR::tan(fovy * (PI / 180.0f) * 0.5f);
            for (int i = 0; i < 3; i++) {
                cam[12 + i] = inv.mMtx[i][3];                           // position
                cam[15 + i] = inv.mMtx[i][3] - inv.mMtx[i][2] * depth;  // watched point, ahead
                cam[18 + i] = inv.mMtx[i][1];                           // up
                cam[21 + i] = inv.mMtx[i][1];
            }
            cam[24] = fovy;
            u32 flags = sFlatScenario ? PORT_GX_CAMERA_FLAT_SCENARIO
                                      : (PORT_GX_CAMERA_DIORAMA | PORT_GX_CAMERA_MENU | PORT_GX_CAMERA_POINTER_UI | PORT_GX_CAMERA_SCENARIO);
            memcpy(&cam[25], &flags, 4);
            cam[26] = mCameraContext->getAspect();  // (MR::getAspect reads the game scene's, not there through a scene change)
            port_gx_camera(cam);
        }
#endif
        OSLockMutex(&MR::MutexHolder< 0 >::sMutex);
        setupCameraMtx();
        j3dSys.drawInit();
#ifdef TARGET_PC
        drawVrSky();
#endif
        j3dSys.mDrawMode = 3;
        _20->draw();
        _20->frameInit();
        j3dSys.mDrawMode = 4;
        _24->draw();
        _24->frameInit();
        OSUnlockMutex(&MR::MutexHolder< 0 >::sMutex);
        MR::Effect::drawEffect3D(mEffectSystem, mCameraContext->getViewMtx());
#ifdef TARGET_PC
        port_gx_marker(PORT_GX_MARK_HUD_BEGIN);  // its 2D on the HUD panel
#endif
        mScenarioLayout->draw();
        MR::Effect::drawEffect2D(mEffectSystem);
        mCinemaFrame->draw();
#ifdef TARGET_PC
        port_gx_marker(PORT_GX_MARK_HUD_END);
#endif
    }
}

#ifdef TARGET_PC
// The VR sky (in the diorama: ScenarioSelectLayout::mVrSky), first and as a
// sky (drawn round the eyes, infinitely far), then graded towards the flat
// picture's dark teal it stands in for: a multiply over what is drawn so far
// (a single colour, the same in both eyes).
void ScenarioSelectScene::drawVrSky() const {
    if (!mScenarioLayout->isVrSkyShown()) {
        mVrSkyBuffer->frameInit();
        return;
    }
    port_gx_marker(PORT_GX_MARK_SKY_BEGIN);
    j3dSys.mDrawMode = 3;
    mVrSkyBuffer->draw();
    j3dSys.mDrawMode = 4;
    mVrSkyBuffer->draw();
    mVrSkyBuffer->frameInit();
    port_gx_marker(PORT_GX_MARK_SKY_END);
    static const GXColor sGrade = {191, 158, 107, 255};
    MR::fillScreenSetup(sGrade);
    GXSetBlendMode(GX_BM_BLEND, GX_BL_ZERO, GX_BL_SRCCLR, GX_LO_NOOP);
    MR::fillScreenArea(TVec2s(0, 0), TVec2s(MR::getFrameBufferWidth(), MR::getScreenHeight()));
    setupCameraMtx();
    j3dSys.drawInit();
}
#endif

bool ScenarioSelectScene::isActive() const {
    return _14 && !isNerve(GET_NERVE(ScenarioSelectScene, ScenarioSelectSceneNrvDeactive));
}

bool ScenarioSelectScene::isExecForeground() const {
    return _14 && !isNerve(GET_NERVE(ScenarioSelectScene, ScenarioSelectSceneNrvDeactive)) && _15 == 0;
}

bool ScenarioSelectScene::isScenarioSelecting() const {
    bool ret = false;

    if (isExecForeground()) {
        if (!isNerve(GET_NERVE(ScenarioSelectScene, ScenarioSelectSceneNrvWaitDisappearLayout))) {
            ret = true;
        }
    }

    return ret;
}

void ScenarioSelectScene::validateScenarioSelect() {
    if (!_28) {
        if (_15) {
            setNerve(GET_NERVE(ScenarioSelectScene, ScenarioSelectSceneNrvWaitResumeInitializeThread));
            return;
        }

        setNerve(GET_NERVE(ScenarioSelectScene, ScenarioSelectSceneNrvWaitStartScenarioSelect));
    } else {
        setNerve(GET_NERVE(ScenarioSelectScene, ScenarioSelectSceneNrvWaitResumeInitializeThreadIfRequestedReset));
    }
}

void ScenarioSelectScene::requestReset(bool waitForInitialize) {
    if (!_14) {
        _28 = 0;
        return;
    }

    _28 = 1;
    suspend();
    if (isNerve(GET_NERVE(ScenarioSelectScene, ScenarioSelectSceneNrvDeactive)) ||
        isNerve(GET_NERVE(ScenarioSelectScene, ScenarioSelectSceneNrvWaitDisappearLayout)) ||
        isNerve(GET_NERVE(ScenarioSelectScene, ScenarioSelectSceneNrvWaitInitializeEnd))) {
        _28 = 0;
        setNerve(GET_NERVE(ScenarioSelectScene, ScenarioSelectSceneNrvDeactive));
    } else if (isNerve(GET_NERVE(ScenarioSelectScene, ScenarioSelectSceneNrvInvalidScenarioSelect))) {
        if (!waitForInitialize) {
            _28 = 0;
            setNerve(GET_NERVE(ScenarioSelectScene, ScenarioSelectSceneNrvDeactive));
        }
    } else {
        setNerve(GET_NERVE(ScenarioSelectScene, ScenarioSelectSceneNrvWaitResumeInitializeThreadIfRequestedReset));
    }
}

bool ScenarioSelectScene::isResetEnd() const {
    return _28 == 0;
}

void ScenarioSelectScene::setupCameraMtx() const {
    PSMTXCopy(mCameraContext->getViewMtx(), j3dSys.mViewMtx);
    GXSetProjection(mCameraContext->mProjection, GX_PERSPECTIVE);
}

bool ScenarioSelectScene::trySetCurrentScenarioNo() const {
    if (mScenarioLayout->_28) {
        if (!MR::isScenarioDecided()) {
            s32 scenarioNo = mScenarioLayout->getSelectedScenarioNo();
            s32 placedNo = scenarioNo;
            GalaxyStatusAccessor accessor = MR::makeCurrentGalaxyStatusAccessor();
            if (accessor.isHiddenStar(scenarioNo)) {
                placedNo = MR::getPlacedHiddenStarScenarioNo(MR::getCurrentStageName(), scenarioNo);
            }

            MR::setCurrentScenarioNo(placedNo, scenarioNo);
        }

        return true;
    }

    return false;
}

void ScenarioSelectScene::suspend() {
    _16 = 0;

    if (!MR::isDead(mScenarioLayout)) {
        mScenarioLayout->kill();
    }

    if (!MR::isDead(mCinemaFrame)) {
        mCinemaFrame->kill();
    }

    _20->frameInit();
    _24->frameInit();
    MR::Effect::forceDeleteAllEmitters(mEffectSystem);
}

void ScenarioSelectScene::tryStartScreenToFrame() {
    if (!_15 && mScenarioLayout->isEndAnimStartStep()) {
        mCinemaFrame->tryScreenToFrame();
    }
}

void ScenarioSelectScene::exeDeactive() {
    if (MR::isFirstStep(this)) {
        if (!MR::isDead(mCinemaFrame)) {
            mCinemaFrame->kill();
        }
    }
}

void ScenarioSelectScene::exeInvalidScenarioSelect() {
}

void ScenarioSelectScene::exeStartScenarioSelect() {
    if (MR::isFirstStep(this)) {
        bool isSpecificStage = MR::isStageKoopaVs3() || MR::isEqualStageName("HeavensDoorGalaxy");

        if (isSpecificStage) {
            MR::openSystemWipeFade();
        } else {
            MR::openSystemWipeWhiteFade();
        }

        mCinemaFrame->forceToFrame();
        mScenarioLayout->appear();
    }

    if (mScenarioLayout->isAppearStarEnd()) {
        setNerve(GET_NERVE(ScenarioSelectScene, ScenarioSelectSceneNrvWaitScenarioSelect));
    }
}

void ScenarioSelectScene::exeWaitStartScenarioSelect() {
    if (!MR::isSystemWipeActive()) {
        setNerve(GET_NERVE(ScenarioSelectScene, ScenarioSelectSceneNrvStartScenarioSelect));
    }
}

void ScenarioSelectScene::exeWaitScenarioSelect() {
    if (MR::isFirstStep(this)) {
        mCinemaFrame->tryFrameToScreen();
        MR::startStarPointerModeScenarioSelectScene(this);
    }

    if (trySetCurrentScenarioNo()) {
        MR::endStarPointerMode(this);
        setNerve(GET_NERVE(ScenarioSelectScene, ScenarioSelectSceneNrvWaitResumeInitializeThread));
    } else if (mScenarioLayout->isCanceled()) {
        MR::endStarPointerMode(this);
        setNerve(GET_NERVE(ScenarioSelectScene, ScenarioSelectSceneNrvWaitResumeInitializeThreadIfCanceledSelect));
    }
}

void ScenarioSelectScene::exeWaitResumeInitializeThread() {
    tryStartScreenToFrame();

    if (::tryResumeInitializeThread()) {
        setNerve(GET_NERVE(ScenarioSelectScene, ScenarioSelectSceneNrvWaitInitializeEnd));
    }
}

void ScenarioSelectScene::exeWaitInitializeEnd() {
    tryStartScreenToFrame();

    if (MR::isInitializeStateEnd()) {
        if (MR::isDead(mScenarioLayout)) {
            MR::Effect::forceDeleteAllEmitters(mEffectSystem);
            setNerve(GET_NERVE(ScenarioSelectScene, ScenarioSelectSceneNrvDeactive));
        } else if (mScenarioLayout->isReadyToDisappear()) {
            setNerve(GET_NERVE(ScenarioSelectScene, ScenarioSelectSceneNrvWaitDisappearLayout));
        }
    }
}

void ScenarioSelectScene::exeWaitDisappearLayout() {
    if (MR::isFirstStep(this)) {
        mCinemaFrame->forceToScreen();
        mScenarioLayout->disappear();
    }

    if (MR::isDead(mScenarioLayout)) {
        MR::Effect::forceDeleteAllEmitters(mEffectSystem);
        setNerve(GET_NERVE(ScenarioSelectScene, ScenarioSelectSceneNrvDeactive));
    }
}

void ScenarioSelectScene::exeWaitResumeInitializeThreadIfRequestedReset() {
    if (MR::isFirstStep(this)) {
        GameSystemFunction::resetCurrentScenarioNo();
    }

    if (::tryResumeInitializeThread()) {
        _28 = 0;
        setNerve(GET_NERVE(ScenarioSelectScene, ScenarioSelectSceneNrvDeactive));
    }
}

void ScenarioSelectScene::exeWaitResumeInitializeThreadIfCanceledSelect() {
    if (MR::isDead(mScenarioLayout)) {
        if (::tryResumeInitializeThread()) {
            GameSystemFunction::resetCurrentScenarioNo();
            GameSequenceFunction::requestCancelScenarioSelect();
            suspend();
            _16 = 1;
            MR::Effect::forceDeleteAllEmitters(mEffectSystem);
            setNerve(GET_NERVE(ScenarioSelectScene, ScenarioSelectSceneNrvDeactive));
        }
    }
}
