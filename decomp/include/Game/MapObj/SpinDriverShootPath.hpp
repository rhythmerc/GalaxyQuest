#pragma once

#include <JSystem/JGeometry/TVec.hpp>

class JMapInfoIter;
class RailRider;
class ParabolicPath;

class SpinDriverShootPath {
public:
    SpinDriverShootPath();

    void init(const JMapInfoIter&);
    void initUsingParabolic(const JMapInfoIter&, const TVec3f&);
    void setStartPosition(const TVec3f&);
    void calcPosition(TVec3f*, f32) const;
    void calcDirection(TVec3f*, f32, f32) const;
    void calcInitPose(TVec3f*, TVec3f*, TVec3f*, f32) const;
    f32 getTotalLength() const;
    void calcClippingInfo(TVec3f*, f32*, f32, f32);
#ifdef TARGET_PC
    // The flight's framing for the VR diorama (port_vr_transit_flight_path):
    // its bounds' centre, the line through it along the flight (start to
    // end) as long as their diagonal.
    void calcVrFraming(TVec3f* pFrom, TVec3f* pTo) const;
#endif

    /* 0x00 */ RailRider* mRailRider;
    /* 0x00 */ ParabolicPath* mPath;
    /* 0x00 */ TVec3f mStartPosition;
    /* 0x00 */ bool mUsesParabolic;
};
