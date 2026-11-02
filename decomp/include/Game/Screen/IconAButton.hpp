#pragma once

#include "Game/Screen/LayoutActor.hpp"

class IconAButton : public LayoutActor {
public:
    IconAButton(bool, bool);

    virtual void init(const JMapInfoIter&);
    virtual void control();

    void setFollowActorPane(LayoutActor*, const char*);
    bool isOpen();
    bool isWait();
    void open();
    void openWithTalk();
    void openWithRead();
    void openWithNext();
    void openWithTerm();
    void openWithDecide();
    void openWithTurn();
    void openWithoutMessage();
    void term();
    void exeOpen();
    void exeWait();
    void exeTerm();
    void updateFollowPos();

#ifdef TARGET_PC
    // Skipped while mDrawnBy draws it (a talk balloon, which puts it in its
    // own world panel in the diorama); drawn by drawFromOwner then.  With a
    // world anchor (setWorldAnchor) it is a world panel of its own there.
    virtual void draw() const;
    void drawFromOwner() const;
    void setWorldAnchor(const TVec3f& rPos);
#endif

    /* 0x20 */ TVec2f mFollowPos;
    /* 0x28 */ LayoutActor* mFollowActor;
    /* 0x2C */ char mFollowPaneName[24];
#ifdef TARGET_PC
    const LayoutActor* mDrawnBy = nullptr;
    bool mHasWorldAnchor = false;
    f32 mWorldAnchor[3] = {0.0f, 0.0f, 0.0f};
#endif
};
