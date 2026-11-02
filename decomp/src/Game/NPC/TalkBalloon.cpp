#include "Game/NPC/TalkBalloon.hpp"
#include "Game/LiveActor/Nerve.hpp"
#include "Game/NPC/TalkMessageCtrl.hpp"
#include "Game/NPC/TalkMessageInfo.hpp"
#include "Game/NPC/TalkState.hpp"
#include "Game/NPC/TalkTextFormer.hpp"
#include "Game/Screen/IconAButton.hpp"
#include "Game/Util/CameraUtil.hpp"
#include "Game/Util/DemoUtil.hpp"
#include "Game/Util/LayoutUtil.hpp"
#include "Game/Util/MathUtil.hpp"
#include "Game/Util/MessageUtil.hpp"
#include "Game/Util/ObjUtil.hpp"
#include "Game/Util/ScreenUtil.hpp"
#include "Game/Util/SoundUtil.hpp"
#include <JSystem/JGeometry/TVec.hpp>
#include <JSystem/JMath/JMath.hpp>
#include <JSystem/JUtility/JUTVideo.hpp>
#ifdef TARGET_PC
#include "Game/LiveActor/LiveActor.hpp"
#include "Game/Screen/LayoutManager.hpp"
#include "Game/Util/MtxUtil.hpp"
#include "nw4r/lyt/textBox.h"
#include "port/compat.h"
#include <stdlib.h>

namespace {
    // The rectangle (left, top, right, bottom: fractions of the screen from
    // its top left) round the visible panes that draw something (those with
    // a material) under `pPane`, placed as Pane::LoadMtx places them: the
    // corners from GetVtxPos (y down), y reversed for a y-up view, the view
    // matrix first where the layout multiplies it in at draw time, and the
    // layout's projection over its view rectangle.
    void growBalloonRect(const nw4r::lyt::Pane* pPane, const nw4r::lyt::DrawInfo& rInfo, f32* pRect) {
        if (!pPane->IsVisible()) {
            return;
        }
        f32 w = pPane->mSize.width, h = pPane->mSize.height;
        // An empty text box draws nothing (the (A) button's label, cleared).
        bool empty = pPane->GetRuntimeTypeInfo() == &nw4r::lyt::TextBox::typeInfo &&
                     static_cast< const nw4r::lyt::TextBox* >(pPane)->mTextLen == 0;
        if (w > 0.0f && h > 0.0f && pPane->GetMaterial() != nullptr && !empty) {
            const nw4r::ut::Rect& view = rInfo.mViewRect;
            nw4r::math::MTX34 mtx = pPane->mGlbMtx;
            if (rInfo.IsMultipleViewMtxOnDraw()) {
                nw4r::math::MTX34Mult(&mtx, &rInfo.GetViewMtx(), &pPane->mGlbMtx);
            }
            nw4r::math::VEC2 vtx = pPane->GetVtxPos();
            for (s32 i = 0; i < 4; i++) {
                f32 lx = vtx.x + ((i & 1) ? w : 0.0f);
                f32 ly = vtx.y + ((i & 2) ? h : 0.0f);
                if (rInfo.IsYAxisUp()) {
                    ly = -ly;
                }
                f32 gx = mtx.m[0][0] * lx + mtx.m[0][1] * ly + mtx.m[0][3];
                f32 gy = mtx.m[1][0] * lx + mtx.m[1][1] * ly + mtx.m[1][3];
                f32 x = (gx - view.left) / (view.right - view.left);
                f32 y = (gy - view.top) / (view.bottom - view.top);
                pRect[0] = x < pRect[0] ? x : pRect[0];
                pRect[1] = y < pRect[1] ? y : pRect[1];
                pRect[2] = x > pRect[2] ? x : pRect[2];
                pRect[3] = y > pRect[3] ? y : pRect[3];
            }
        }
        nw4r::lyt::PaneList& children = const_cast< nw4r::lyt::Pane* >(pPane)->GetChildList();
        for (nw4r::lyt::PaneList::Iterator it = children.GetBeginIter(); it != children.GetEndIter(); ++it) {
            growBalloonRect(&*it, rInfo, pRect);
        }
    }
    // The rectangle round a layout's drawn panes, under its root pane's
    // children (the root itself spans the screen).
    void growLayoutRect(const LayoutActor* pActor, f32* pRect) {
        const LayoutManager* manager = pActor->getLayoutManager();
        nw4r::lyt::PaneList& top = manager->getPane(nullptr)->GetChildList();
        for (nw4r::lyt::PaneList::Iterator it = top.GetBeginIter(); it != top.GetEndIter(); ++it) {
            growBalloonRect(&*it, manager->mDrawInfo, pRect);
        }
    }
}  // namespace

void TalkBalloon::draw() const {
    const IconAButton* button = drawnAButton();
    const TalkMessageCtrl* ctrl = mMessageCtrl;
    if (ctrl == nullptr || ctrl->mHostActor == nullptr || !MR::isExecuteDrawLayout(this)) {
        LayoutActor::draw();
        if (button != nullptr) {
            button->drawFromOwner();
        }
        return;
    }
    const nw4r::ut::Rect& view = getLayoutManager()->mDrawInfo.mViewRect;
    f32 rect[4] = {1e9f, 1e9f, -1e9f, -1e9f};
    growLayoutRect(this, rect);
    f32 buttonRect[4] = {1e9f, 1e9f, -1e9f, -1e9f};
    // With its (A) button, which follows a pane in the box's corner (inside
    // the box once it has opened, so the crop stays put as it comes and goes).
    if (button != nullptr && MR::isExecuteDrawLayout(button)) {
        growLayoutRect(button, buttonRect);
        for (s32 i = 0; i < 2; i++) {
            rect[i] = buttonRect[i] < rect[i] ? buttonRect[i] : rect[i];
            rect[i + 2] = buttonRect[i + 2] > rect[i + 2] ? buttonRect[i + 2] : rect[i + 2];
        }
    }
    if (rect[2] <= rect[0] || rect[3] <= rect[1] || view.right == view.left || view.bottom == view.top) {
        LayoutActor::draw();
        if (button != nullptr) {
            button->drawFromOwner();
        }
        return;
    }
    // The point it speaks from, as TalkMessageCtrl::updateBalloonPos finds
    // it (before projecting it to the screen).
    TMtx34f pos;
    pos.set(ctrl->mHostActor->getBaseMtx());
    if (ctrl->mMtx != nullptr) {
        pos.set(ctrl->mMtx);
    }
    TPos3f offset = MR::getCameraInvViewMtx();
    MR::setMtxTrans(offset, 0.0f, 0.0f, 0.0f);
    MR::addTransMtxLocal(offset, ctrl->mMsgBalloonFollowOffs);
    f32 balloon[PORT_GX_BALLOON_WORDS] = {
        pos[0][3] + offset[0][3], pos[1][3] + offset[1][3], pos[2][3] + offset[2][3], rect[0], rect[1], rect[2], rect[3],
    };
    static const bool sLog = getenv("PETARI_BALLOONLOG") != nullptr;
    static s32 sLogFrame = 0;
    if (sLog && ++sLogFrame % 60 == 1) {
        OSReport("balloon: anchor %.0f %.0f %.0f, view %.0f %.0f %.0f %.0f, rect %.3f %.3f %.3f %.3f, (A) %.3f %.3f %.3f %.3f\n", balloon[0], balloon[1],
                 balloon[2], view.left, view.top, view.right, view.bottom, rect[0], rect[1], rect[2], rect[3], buttonRect[0], buttonRect[1], buttonRect[2],
                 buttonRect[3]);
    }
    port_gx_balloon(balloon);
    port_gx_marker(PORT_GX_MARK_BALLOON_BEGIN);
    LayoutActor::draw();
    if (button != nullptr) {
        button->drawFromOwner();
    }
    port_gx_marker(PORT_GX_MARK_BALLOON_END);
}

const IconAButton* TalkBalloonEvent::drawnAButton() const {
    return mAButton != nullptr && mAButton->mDrawnBy == this ? mAButton : nullptr;
}
#endif

void TalkBalloon_FORCE_MATCH_SDATA2() {
    (void)1.0f;
    (void)0.0f;
    (void)0.5f;
    (void)2.0f;
}

namespace NrvTalkBalloonShort {
    NEW_NERVE(TalkBalloonShortNrvOpen, TalkBalloonShort, Open);
    NEW_NERVE(TalkBalloonShortNrvTalk, TalkBalloonShort, Talk);
    NEW_NERVE(TalkBalloonShortNrvClose, TalkBalloonShort, Close);
};  // namespace NrvTalkBalloonShort

namespace NrvTalkBalloonEvent {
    NEW_NERVE(TalkBalloonEventNrvWait, TalkBalloonEvent, Wait);
    NEW_NERVE(TalkBalloonEventNrvOpen, TalkBalloonEvent, Open);
    NEW_NERVE(TalkBalloonEventNrvTalk, TalkBalloonEvent, Talk);
    NEW_NERVE(TalkBalloonEventNrvClose, TalkBalloonEvent, Close);
};  // namespace NrvTalkBalloonEvent

TalkBalloon::TalkBalloon(const char* pName) : LayoutActor(pName, true), mMessageCtrl(), mTextFormer(), _28(), _29() {
}

void TalkBalloon::create(const char* pLayoutName, bool arg2, bool isTalkLayout) {
    _28 = arg2;

    if (isTalkLayout) {
        MR::connectToSceneTalkLayout(this);
    } else {
        MR::connectToSceneLayout(this);
    }

    if (pLayoutName != nullptr) {
        initLayoutManager(pLayoutName, 2);

        if (_28) {
            MR::createAndAddPaneCtrl(this, "Balloon", 1);
        }

        mTextFormer = new TalkTextFormer(this, "Text00");
        MR::hideScreen(this);
    }
}

void TalkBalloon::init(const JMapInfoIter& rIter) {
    kill();
}

void TalkBalloon::kill() {
    LayoutActor::kill();
    mMessageCtrl = nullptr;
}

void TalkBalloon::open(TalkMessageCtrl* pCtrl) {
    mMessageCtrl = pCtrl;
    MR::startAnim(this, "Appear", 0);
    if (_28) {
        MR::startPaneAnim(this, "Balloon", "Beak", 0);
    }
}

void TalkBalloon::close() {
    MR::startAnim(this, "End", 0);
}

inline f32 tbFmin(f32 a, f32 b) {
    return b >= a ? a : b;
}

inline f32 tbFmax(f32 a, f32 b) {
    return b >= a ? b : a;
}

void TalkBalloon::updateBalloon() {
    mMessageCtrl->updateBalloonPos();
    if (_28) {
        TVec2f paneTrans;
        MR::copyPaneTrans(&paneTrans, this, "PicBeak");

        TVec2f v2(mMessageCtrl->_1C.x - paneTrans.x, mMessageCtrl->_1C.y - paneTrans.y);
        TVec2f v3(0.0f, 1.0f);

        MR::normalizeOrZero(&v2);

        f32 cosine = MR::acos(v2.x * v3.x + v2.y * v3.y) * _180_PI;

        f32 paneAnimFrameMax = MR::getPaneAnimFrameMax(this, "Balloon", 0);
        f32 paneAnimFrame = MR::getPaneAnimFrame(this, "Balloon", 0);

        if (v2.x * v3.y - v2.y * v3.x > 0.0f) {
            f32 halfMax = paneAnimFrameMax;
            halfMax *= 0.5f;
            paneAnimFrameMax = tbFmin(paneAnimFrameMax, halfMax + cosine);
        } else {
            f32 half = 0.5f;
            paneAnimFrameMax = tbFmax(0.0f, paneAnimFrameMax * half - cosine);
        }

        if (!_29) {
            if (MR::fabs(paneAnimFrame - paneAnimFrameMax) < 10.0f) {
                return;
            }

            _29 = true;
        }

        if (paneAnimFrame > paneAnimFrameMax) {
            paneAnimFrameMax += 1.0f;
        } else {
            paneAnimFrameMax -= 1.0f;
        }

        if (MR::abs(paneAnimFrame - paneAnimFrameMax) < 2.0f) {
            _29 = false;
        }

        MR::setPaneAnimFrameAndStop(this, "Balloon", paneAnimFrameMax, 0);
    }
}

void TalkBalloon::updateTalking() {
    updateBalloon();
    mTextFormer->updateTalking();
}

bool TalkBalloon::isTextAppearedAll() {
    return mTextFormer->isTextAppearedAll();
}

bool TalkBalloon::turnPage() {
    return false;
}

bool TalkBalloon::hasNextPage() {
    return mTextFormer->hasNextPage();
}

void TalkBalloon::skipMessage() {
}

void TalkBalloon::pauseOff() {
    MR::requestMovementOn(this);
}

TalkBalloonShort::TalkBalloonShort(const char* pName) : TalkBalloon(pName), _2C() {
    initNerve(GET_NERVE(TalkBalloonShort, TalkBalloonShortNrvOpen));
}

void TalkBalloonShort::init(const JMapInfoIter& rIter) {
    TalkBalloon::create("TalkBalloonStretch", true, false);
}

void TalkBalloonShort::open(TalkMessageCtrl* pCtrl) {
    TalkBalloon::open(pCtrl);
    MR::showScreen(this);
    LayoutActor::appear();
    TalkTextFormer* tempFormer = mTextFormer;

    const wchar_t* message;
    if (TalkFunction::isComposeTalk(pCtrl)) {
        message = TalkFunction::getSubMessage(pCtrl);
    } else {
        message = TalkFunction::getMessage(pCtrl);
    }

    tempFormer->formMessage(message, 0);
    tempFormer->setArg(pCtrl->mTagArg, 0);

    s32 numLine = MR::countMessageLine(message);

    switch (numLine) {
    case 1:
        MR::startAnim(this, "OneLine", 1);
        break;

    case 2:
        MR::startAnim(this, "TwoLine", 1);
        break;

    default:
        MR::startAnim(this, "TwoLine", 1);
        break;
    }

    MR::setAnimFrameAndStopAdjustTextWidth(this, "TxtText", 1);
    LayoutActor::setNerve(GET_NERVE(TalkBalloonShort, TalkBalloonShortNrvOpen));
}

void TalkBalloonShort::close() {
    TalkBalloon::close();
    setNerve(GET_NERVE(TalkBalloonShort, TalkBalloonShortNrvClose));
}

void TalkBalloonShort::updateBalloon() {
    TalkBalloon::updateBalloon();
    if (mMessageCtrl->_1C.z > 0.0f) {
        MR::hideScreen(this);
    } else {
        MR::showScreen(this);
    }

    setTrans(TVec2f(mMessageCtrl->_1C.x, mMessageCtrl->_1C.y));
}

void TalkBalloonShort::initInterval() {
    _2C = 120;
}

void TalkBalloonShort::exeTalk() {
    updateTalking();
    if (_2C != 0) {
        if (MR::isStep(this, _2C)) {
            MR::startAnim(this, "End", 0);
        } else if (MR::isGreaterStep(this, _2C + 30)) {
            open(mMessageCtrl);
        }
    }
}

void TalkBalloonShort::exeClose() {
    updateBalloon();
    if (MR::isAnimStopped(this, 0)) {
        kill();
    }
}

void TalkBalloonShort::exeOpen() {
    updateTalking();
    if (MR::isAnimStopped(this, 0)) {
        setNerve(GET_NERVE(TalkBalloonShort, TalkBalloonShortNrvTalk));
    }
}

TalkBalloonEvent::TalkBalloonEvent(const char* pName) : TalkBalloon(pName), _2C(1), mAButton() {
    initNerve(GET_NERVE(TalkBalloonEvent, TalkBalloonEventNrvWait));
}

void TalkBalloonEvent::init(const JMapInfoIter& rIter) {
    create("TalkBalloonEvent", 1, 1);
    MR::createAndAddPaneCtrl(this, "AButtonPosition", 1);
}

void TalkBalloonEvent::open(TalkMessageCtrl* pCtrl) {
    mMessageCtrl = pCtrl;
    LayoutActor::appear();
    TalkMessageInfo* info = TalkFunction::getMessageInfo(pCtrl);
    mTextFormer->formMessage(reinterpret_cast< const wchar_t* >(info->_0), _2C);
    mTextFormer->setArg(pCtrl->mTagArg, 0);
    mAButton->kill();
    mAButton->setFollowActorPane(this, "AButtonPosition");
#ifdef TARGET_PC
    mAButton->mDrawnBy = this;
#endif
    updateBalloon();
    LayoutActor::setNerve(GET_NERVE(TalkBalloonEvent, TalkBalloonEventNrvWait));
}

void TalkBalloonEvent::close() {
    MR::startAnim(this, "End", 0);

    if (!TalkFunction::isSelectTalk(mMessageCtrl)) {
        MR::startSystemSE("SE_SY_TALK_OK");
    }

    if (!MR::isDead(mAButton)) {
        mAButton->term();
    }

    MR::recoverSoundVolumeSetting(30);
    MR::moveVolumeStageBGM(1.0f, 60);
    MR::moveVolumeSubBGM(1.0f, 60);
    LayoutActor::setNerve(GET_NERVE(TalkBalloonEvent, TalkBalloonEventNrvClose));
}

void TalkBalloonEvent::updateBeak() {
    if (!_28) {
        return;
    }

    mMessageCtrl->updateBalloonPos();
    TalkMessageCtrl* messageCtrl = mMessageCtrl;
    TVec2f v1(messageCtrl->_1C.x, messageCtrl->_1C.y);

    if (0.0f <= v1.x && v1.x < MR::getScreenWidth() && 120.0f <= v1.y &&
        v1.y < static_cast< s32 >(JUTVideo::getManager()->getRenderMode()->efbHeight)) {
        MR::showPane(this, "ShaBeak");
        MR::showPane(this, "PicBeak");
    } else {
        MR::hidePane(this, "ShaBeak");
        MR::hidePane(this, "PicBeak");
    }
}

bool TalkBalloonEvent::turnPage() {
    if (mTextFormer->nextPage()) {
        mTextFormer->setArg(mMessageCtrl->mTagArg, 0);
        MR::startSystemSE("SE_SY_TALK_FOCUS_ITEM");
        mAButton->term();

        return true;
    }

    return false;
}

void TalkBalloonEvent::skipMessage() {
    if (LayoutActor::isNerve(GET_NERVE(TalkBalloonEvent, TalkBalloonEventNrvTalk))) {
        mTextFormer->updateTalking();
    }
}

bool TalkBalloonEvent::isTextAppearedAll() {
    return mTextFormer->isTextAppearedAll() && LayoutActor::isNerve(GET_NERVE(TalkBalloonEvent, TalkBalloonEventNrvTalk));
}

void TalkBalloonEvent::exeWait() {
    if (MR::isTimeKeepDemoActive()) {
        LayoutActor::setNerve(GET_NERVE(TalkBalloonEvent, TalkBalloonEventNrvOpen));
    } else if (!MR::isFirstStep(this) && MR::isCameraInterpolatingNearlyEnd()) {
        LayoutActor::setNerve(GET_NERVE(TalkBalloonEvent, TalkBalloonEventNrvOpen));
    }
}

void TalkBalloonEvent::exeOpen() {
    if (MR::isFirstStep(this)) {
        updateBeak();
        MR::showScreen(this);
        TalkBalloon::open(mMessageCtrl);
        MR::startSystemSE("SE_SM_TALKBLN_OPEN");
        MR::setSoundVolumeSetting(3, 30);

        if (!MR::isPlayingStageBgmName("STM_KINOPIO_TANKEN_B")) {
            MR::moveVolumeStageBGM(0.5f, 30);
            MR::moveVolumeSubBGM(0.5f, 30);
        }
    }

    updateBalloon();

    if (MR::isAnimStopped(this, 0)) {
        MR::startAnim(this, "Wait", 0);
        LayoutActor::setNerve(GET_NERVE(TalkBalloonEvent, TalkBalloonEventNrvTalk));
    }
}

void TalkBalloonEvent::exeTalk() {
    updateTalking();
    if (mTextFormer->isTextAppearedAll() && MR::isDead(mAButton) && !TalkFunction::getMessageInfo(mMessageCtrl)->isBalloonFix()) {
        if (!TalkFunction::isSelectTalk(mMessageCtrl) || hasNextPage()) {
            mAButton->openWithoutMessage();
        }
    }
}

void TalkBalloonEvent::exeClose() {
    if (MR::isAnimStopped(this, 0)) {
        kill();
    }
}

TalkBalloonSign::TalkBalloonSign(const char* pName) : TalkBalloonEvent(pName) {
    _2C = 2;
}

void TalkBalloonSign::init(const JMapInfoIter& rIter) {
    TalkBalloon::create("SignBoardBalloon", false, true);
    MR::createAndAddPaneCtrl(this, "AButtonPosition", 1);
}

TalkBalloonInfo::TalkBalloonInfo(const char* pName) : TalkBalloon(pName) {
}

void TalkBalloonInfo::open(TalkMessageCtrl* pCtrl) {
    TalkMessageInfo* info = TalkFunction::getMessageInfo(pCtrl);
    MR::appearInformationMessage(reinterpret_cast< const wchar_t* >(info->_0), true);
}

void TalkBalloonInfo::close() {
    MR::startSystemSE("SE_SY_TALK_OK");
    MR::disappearInformationMessage();
}

TalkBalloonIcon::TalkBalloonIcon(const char* pName) : TalkBalloonShort(pName) {
}

void TalkBalloonIcon::init(const JMapInfoIter& rIter) {
    TalkBalloon::create("TalkBalloonLetter", false, false);
}

void TalkBalloonIcon::open(TalkMessageCtrl* pCtrl) {
    TalkBalloon::open(pCtrl);
    MR::showScreen(this);
    LayoutActor::appear();

    const wchar_t* message = TalkFunction::getMessage(pCtrl);
    TalkTextFormer* former = mTextFormer;

    former->formMessage(message, 2);
    former->setArg(pCtrl->mTagArg, 0);
    LayoutActor::setNerve(GET_NERVE(TalkBalloonShort, TalkBalloonShortNrvOpen));
}

TalkBalloonHolder::TalkBalloonHolder() : _14() {
    mBalloonShortArray = new TalkBalloonShort*[4];

    for (u32 i = 0; i < 4; i++) {
        TalkBalloonShort* temp = new TalkBalloonShort("\x89\xef\x98\x62\x90\x81\x82\xab\x8f\x6f\x82\xb5[\x8a\xc8\x88\xd5\x89\xef\x98\x62]");
        mBalloonShortArray[i] = temp;
        mBalloonShortArray[i]->initWithoutIter();
        mBalloonShortArray[i]->kill();
    }

    mBalloonEvent = new TalkBalloonEvent("\x89\xef\x98\x62\x90\x81\x82\xab\x8f\x6f\x82\xb5[\x83\x43\x83\x78\x83\x93\x83\x67]");
    mBalloonEvent->initWithoutIter();
    mBalloonEvent->kill();
    mBalloonInfo = new TalkBalloonInfo("\x89\xef\x98\x62\x90\x81\x82\xab\x8f\x6f\x82\xb5[\x83\x43\x83\x93\x83\x74\x83\x48\x83\x81\x81\x5b\x83\x56\x83\x87\x83\x93]");
    mBalloonInfo->initWithoutIter();
    mBalloonInfo->kill();
    mBalloonSign = new TalkBalloonSign("\x89\xef\x98\x62\x90\x81\x82\xab\x8f\x6f\x82\xb5[\x8a\xc5\x94\xc2]");
    mBalloonSign->initWithoutIter();
    mBalloonSign->kill();
    mBalloonIcon = new TalkBalloonIcon("\x89\xef\x98\x62\x90\x81\x82\xab\x8f\x6f\x82\xb5[\x83\x41\x83\x43\x83\x52\x83\x93]");
    mBalloonIcon->initWithoutIter();
    mBalloonIcon->kill();

    mAButton = new IconAButton(true, false);
    mAButton->initWithoutIter();

    mBalloonEvent->mAButton = mAButton;
    mBalloonSign->mAButton = mAButton;
}

TalkBalloon* TalkBalloonHolder::getBalloon(const TalkMessageCtrl* pArg) {
    TalkBalloon* balloon;
    const TalkMessageInfo* info = TalkFunction::getMessageInfo(pArg);

    if (info->isNormalTalk()) {
        balloon = mBalloonEvent;
    } else if (info->isShortTalk()) {
        mBalloonShortArray[_14]->_2C = 0;
        balloon = mBalloonShortArray[_14];
    } else if (info->isEventTalk()) {
        balloon = mBalloonEvent;
    } else if (info->isComposeTalk()) {
        mBalloonShortArray[_14]->_2C = 0;
        balloon = mBalloonEvent;
    } else {
        balloon = nullptr;
    }

    if (info->isBalloonInfo()) {
        balloon = mBalloonInfo;
    } else if (info->isBalloonSign()) {
        balloon = mBalloonSign;
    } else if (info->isBalloonFix()) {
        balloon = mBalloonEvent;
    } else if (info->isBalloonCall()) {
        mBalloonShortArray[_14]->_2C = 120;
        balloon = mBalloonShortArray[_14];
    } else if (info->isBalloonIcon()) {
        balloon = mBalloonIcon;
    }

    if (balloon == mBalloonShortArray[_14]) {
        _14 = (_14 + 1) % 4;
    }

    return balloon;
}

void TalkBalloonHolder::pauseOff() {
    mBalloonEvent->pauseOff();
    mBalloonInfo->pauseOff();
    mBalloonSign->pauseOff();
    mBalloonIcon->pauseOff();

    for (int i = 0; i < 4; i++) {
        mBalloonShortArray[i]->pauseOff();
    }

    MR::requestMovementOn(mAButton);
}

void TalkBalloonHolder::balloonOff() {
    mAButton->kill();
}

void TalkBalloonHolder::update() {
}

bool TalkBalloonHolder::isActiveBalloonShort() const {
    for (int i = 0; i < 4; i++) {
        if (!MR::isDead(mBalloonShortArray[i])) {
            return true;
        }
    }

    return false;
}
