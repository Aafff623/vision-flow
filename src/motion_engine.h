#pragma once

#include "config.h"
#include "cursor_guard.h"
#include <deque>
#include <vector>
#include <cstdint>

namespace fc {

struct TrailNode {
    float x = 0.0f;       // Virtual screen physical pixel X
    float y = 0.0f;       // Virtual screen physical pixel Y
    float radius = 0.0f;  // Physical pixel radius at this node
    float alpha = 0.0f;   // Normalized intensity [0..1]
};

struct MotionSnapshot {
    // Current smoothed head position in virtual screen physical pixels
    float headX = 0.0f;
    float headY = 0.0f;
    float dpiScale = 1.0f;

    // Velocity morph state: 0 = crisp cursor shape, 1 = fully melted into fluid trail
    float morph = 0.0f;
    float arrowAngle = -2.02458f; // Radians; rest angle ~ -116 deg (upper-left)
    float speedDip = 0.0f;        // Smoothed speed in DIPs/sec
    float clickScale = 1.0f;      // Combined click spring + subtle shape-switch breath scale
    float clickPulse = 0.0f;      // 0..1 expanding click ripple progress (0 = none)
    float clickX = 0.0f;
    float clickY = 0.0f;

    // Click pixel burst (Mouse Trail 像素爆破 port): progress 0..1 (0 = inactive)
    float burstProgress = 0.0f;
    float burstX = 0.0f;
    float burstY = 0.0f;

    // Cross-shape smooth SDF transition & CW/CCW directional recovery spin
    int prevShape = 0;            // CursorShape integer ID
    int currShape = 0;            // CursorShape integer ID
    float shapeBlend = 1.0f;      // Eased blend factor [0..1]: 0 = prevShape, 1 = currShape
    float curveSpin = 0.0f;       // Signed CW(+)/CCW(-) flourish during bloom recovery [-1..1]
    float masterOpacity = 1.0f;   // Smooth auto-hide fade factor [0..1]

    // Resampled smooth Catmull-Rom ribbon nodes (index 0 = head, back = tail)
    std::vector<TrailNode> trail;

    // Axis-aligned bounding box covering cursor + trail + glow (used for monitor culling & Present1 dirty rects)
    float minX = 0.0f;
    float minY = 0.0f;
    float maxX = 0.0f;
    float maxY = 0.0f;

    // Tight trail-only AABB (allows Pixel Shader to skip trail loop completely for non-trail pixels)
    float trailMinX = 0.0f;
    float trailMinY = 0.0f;
    float trailMaxX = 0.0f;
    float trailMaxY = 0.0f;

    // Tightest 4-corner quad (OBB along trail axis or AABB, whichever has smaller shaded pixel area)
    // Order: [0]=(minU,minV), [1]=(maxU,minV), [2]=(minU,maxV), [3]=(maxU,maxV) for TRIANGLESTRIP
    float quadCorners[4][2]{};

    // If autoHideDelaySec > 0 and waiting to fade out, seconds remaining until auto-hide starts (-1 if N/A)
    double nextAutoHideWakeSec = -1.0;

    // True when motion, velocity morph, shape transition, directional settle, trail, fade & clicks have settled
    bool isIdle = true;
};

class MotionEngine {
public:
    static constexpr size_t kMaxShaderTrailPoints = 48;
    // Standard upper-left pointer orientation (-116 deg in screen Y-down coords)
    static constexpr float kRestAngleRad = -2.0245819f;

    MotionEngine();

    void Reset(float x, float y, double nowSec, float dpiScale, CursorShape shape = CursorShape::Arrow);

    // Record high-frequency pointer sample (physical pixels, QPC seconds)
    void PushSample(float x, float y, double nowSec);

    // Notify mouse button down/up for subtle tactile feedback
    void OnMouseButton(bool down, float x, float y, double nowSec);

    // Advance physics, velocity morph, CW/CCW recovery, auto-hide fade, and cross-shape morphing
    void Step(
        double nowSec,
        float dpiScale,
        const AppConfig& cfg,
        bool showCursorShape,
        CursorShape targetShape,
        MotionSnapshot& outSnapshot);

private:
    struct RawSample {
        float x;
        float y;
        double t;
    };

    struct ControlPoint {
        float x;
        float y;
        double t;
    };

    static float SmoothStep(float edge0, float edge1, float x);
    static float WrapAngleDelta(float target, float current);
    static float LerpAngle(float a, float b, float t);

    void BuildSmoothTrail(
        double nowSec,
        float dpiScale,
        const AppConfig& cfg,
        float trailVisibility,
        std::vector<TrailNode>& outTrail) const;

    std::deque<RawSample> speedWindow_;
    std::deque<ControlPoint> pathPoints_;

    bool initialized_ = false;
    double lastStepSec_ = 0.0;
    double lastMoveSec_ = 0.0;
    double lastActivitySec_ = 0.0;

    float headX_ = 0.0f;
    float headY_ = 0.0f;

    float smoothSpeedDip_ = 0.0f;
    float morph_ = 0.0f;
    float trailVis_ = 0.0f;

    float moveDirX_ = -0.43837f;
    float moveDirY_ = -0.89879f;
    float moveAngle_ = kRestAngleRad;
    float renderAngle_ = kRestAngleRad;

    // CW (+) / CCW (-) curvature tracking for winding-aware bloom recovery
    float curveSpinSmooth_ = 0.0f;
    float latchedSpin_ = 0.0f;
    float recoverySpinPulse_ = 0.0f;
    bool wasMorphedHigh_ = false;

    // Smooth auto-hide fade state [0..1]
    float idleFade_ = 1.0f;

    // Cross-shape smooth morph state
    CursorShape prevShape_ = CursorShape::Arrow;
    CursorShape currShape_ = CursorShape::Arrow;
    float shapeBlendRaw_ = 1.0f;

    bool buttonDown_ = false;
    float clickScale_ = 1.0f;
    float clickScaleVel_ = 0.0f;
    double clickPulseStartSec_ = -10.0;
    float clickPulseX_ = 0.0f;
    float clickPulseY_ = 0.0f;
    double burstStartSec_ = -10.0;
    float burstX_ = 0.0f;
    float burstY_ = 0.0f;
};

} // namespace fc
