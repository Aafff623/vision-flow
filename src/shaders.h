#pragma once

#include <string>

namespace fc {

// Split into three string literals to stay well below MSVC's 16 KB single-literal limit.
inline constexpr const char* kFluidCursorHLSL_Part1 = R"HLSL(
cbuffer FrameCB : register(b0)
{
    float4 viewportOriginSize; // xy = monitor origin (virtual px), zw = monitor size (px)
    float4 quadCorners01;      // xy = OBB/AABB corner 0 (local px), zw = corner 1 (local px)
    float4 quadCorners23;      // xy = OBB/AABB corner 2 (local px), zw = corner 3 (local px)
    float4 trailBounds;        // xy = trail min local px, zw = trail max local px
    float4 headState;          // xy = head local px, z = velocity morph [0..1], w = arrowAngle (rad)
    float4 geomParams;         // x = cursorSizePx, y = trailHeadRadiusPx, z = dpiScale, w = showCursor (0 or 1)
    float4 clickState;         // x = clickScale, y = clickPulse [0..1], zw = clickPos local px
    float4 styleParams;        // x = trailPeakOpacity, y = glowBoost, z = trailCount, w = masterOpacity [0..1]
    float4 shapeState;         // x = prevShape, y = currShape, z = shapeBlend [0..1], w = curveSpin [-1..1]
    float4 variantParams;      // x = cursorStyle (0..3), y = trailStyle (0..3), zw = unused

    float4 arrowFillColor;     // rgba
    float4 arrowRimColor;      // rgba
    float4 arrowShadowColor;   // rgba
    float4 trailCoreColor;     // rgba
    float4 trailEdgeColor;     // rgba

    float4 trailNodes[48];     // xy = local px, z = radius px, w = normalized alpha [0..1]

    float4 burstState;         // x = burst progress [0..1], y = particle count, zw = click pos local px
    float4 burstParams;        // x = spread px, y = glow, z = dpiScale, w = rainbow (0/1)
    float4 cursorTexInfo;      // x = custom cursor ready, y = canvas scale, z = texture size px, w = unused
    float4 cursorHotspots[9];  // xy = hotspot px in texture space
};

Texture2DArray cursorTexArray : register(t0);
SamplerState cursorSamp : register(s0);

static const float PI = 3.14159265359;

struct VSOut
{
    float4 posH  : SV_POSITION;
    float2 pixPx : TEXCOORD0;
};

VSOut VSMain(uint vid : SV_VertexID)
{
    float2 pix;
    if (vid == 0u)      pix = quadCorners01.xy;
    else if (vid == 1u) pix = quadCorners01.zw;
    else if (vid == 2u) pix = quadCorners23.xy;
    else                pix = quadCorners23.zw;

    float2 ndc;
    ndc.x = (pix.x / viewportOriginSize.z) * 2.0 - 1.0;
    ndc.y = 1.0 - (pix.y / viewportOriginSize.w) * 2.0;

    VSOut o;
    o.posH = float4(ndc, 0.0, 1.0);
    o.pixPx = pix;
    return o;
}

float smin(float a, float b, float k)
{
    if (k <= 1e-4) return min(a, b);
    float h = max(k - abs(a - b), 0.0) / k;
    return min(a, b) - h * h * k * 0.25;
}

float smax(float a, float b, float k)
{
    return -smin(-a, -b, k);
}

float sdSegment(float2 p, float2 a, float2 b)
{
    float2 pa = p - a;
    float2 ba = b - a;
    float h = saturate(dot(pa, ba) / max(dot(ba, ba), 1e-6));
    return length(pa - ba * h);
}

float sdRoundedBox(float2 p, float2 b, float r)
{
    float2 q = abs(p) - b + r;
    return min(max(q.x, q.y), 0.0) + length(max(q, 0.0)) - r;
}

float sdTriangle(float2 p, float2 p0, float2 p1, float2 p2)
{
    float2 e0 = p1 - p0;
    float2 e1 = p2 - p1;
    float2 e2 = p0 - p2;

    float2 v0 = p - p0;
    float2 v1 = p - p1;
    float2 v2 = p - p2;

    float2 pq0 = v0 - e0 * saturate(dot(v0, e0) / max(dot(e0, e0), 1e-6));
    float2 pq1 = v1 - e1 * saturate(dot(v1, e1) / max(dot(e1, e1), 1e-6));
    float2 pq2 = v2 - e2 * saturate(dot(v2, e2) / max(dot(e2, e2), 1e-6));

    float crossArea = e0.x * e2.y - e0.y * e2.x;
    float s = (crossArea >= 0.0) ? 1.0 : -1.0;
    float2 d = min(
        min(float2(dot(pq0, pq0), s * (v0.x * e0.y - v0.y * e0.x)),
            float2(dot(pq1, pq1), s * (v1.x * e1.y - v1.y * e1.x))),
        float2(dot(pq2, pq2), s * (v2.x * e2.y - v2.y * e2.x)));

    float inside = (d.y > 0.0) ? -1.0 : 1.0;
    return sqrt(max(d.x, 0.0)) * inside;
}
)HLSL";

inline constexpr const char* kFluidCursorHLSL_Part2 = R"HLSL(
// -------------------------------------------------------------------------
// Individual analytical 2D SDF shapes (all in screen-relative coords rel = pix - head)
// -------------------------------------------------------------------------

// 0a: OpenAI Skydive inspired rounded stemless dart
// Centroid/bevel-anchored morph: both tip and base converge smoothly toward the diagonal visual
// centroid (-0.40*L) before gliding into the comet head, eliminating abrupt base pop at normal speed!
float sdSkydiveDart(float2 rel, float L, float rHead, float angle, float morph, float curveSpin)
{
    float ca = cos(angle);
    float sa = sin(angle);
    float2 fwd = float2(ca, sa);
    float2 side = float2(-sa, ca);
    float2 pLocal = float2(dot(rel, fwd), dot(rel, side));

    float mWing   = smoothstep(0.06, 0.80, morph);
    float mLen    = smoothstep(0.08, 0.88, morph);
    float mCorner = smoothstep(0.18, 0.88, morph);
    float mMerge  = smoothstep(0.32, 0.96, morph);

    float baseTipR = L * 0.100;
    float baseW    = L * 0.435;

    float midPulse = sin(saturate(morph) * PI);
    float targetHeadR = rHead * (1.0 - 0.12 * midPulse);
    float rCorner = lerp(baseTipR, targetHeadR, mCorner);

    // Visual centroid sits along the diagonal bevel (~40% behind tip), gliding to (0,0) as trail takes over
    float pivotX = lerp(-L * 0.40, 0.0, mMerge);
    float ax     = lerp(-baseTipR, pivotX, mLen);
    float backX  = lerp(-(L - baseTipR), pivotX, mLen);
    float halfW  = lerp(max(baseW - baseTipR, 0.5), 0.0, pow(mWing, 0.85));

    // Distinct CW/CCW outer-wing lead during mid-bloom (strictly 0 when resting at morph = 0!)
    float asym = clamp(curveSpin, -1.0, 1.0) * midPulse * 0.18;
    float halfWPos = max(halfW * (1.0 + asym), 0.0);
    float halfWNeg = max(halfW * (1.0 - asym), 0.0);
    float backXPos = backX + asym * L * 0.08;
    float backXNeg = backX - asym * L * 0.08;

    float2 A = float2(ax, 0.0);
    float dSeg = sdSegment(pLocal, A, float2(backX, 0.0)) - rCorner;

    float dTri;
    if (halfW <= 0.15 || abs(ax - backX) <= 0.15)
    {
        dTri = dSeg;
    }
    else
    {
        float2 B = float2(backXPos, halfWPos);
        float2 C = float2(backXNeg, -halfWNeg);
        float triRaw = sdTriangle(pLocal, A, B, C) - rCorner;
        float wBlend = smoothstep(0.15, 1.0, halfW);
        dTri = lerp(dSeg, triRaw, wBlend);
    }

    float notchFade = 1.0 - smoothstep(0.05, 0.52, morph);
    if (notchFade > 0.001)
    {
        float notchPush = (1.0 - notchFade) * L * 0.72;
        float2 notchCenter = float2(-(L * 1.18 + notchPush), 0.0);
        float notchR = L * 0.39;
        float dNotch = length(pLocal - notchCenter) - notchR;
        float kNotch = L * 0.09;
        dTri = smax(dTri, -dNotch, kNotch);
    }

    return dTri;
}

// 0b: Classic modern pointed arrow with refined short stem (centroid-anchored melt)
float sdClassicArrow(float2 rel, float L, float rHead, float angle, float morph, float curveSpin)
{
    float ca = cos(angle);
    float sa = sin(angle);
    float2 fwd = float2(ca, sa);
    float2 side = float2(-sa, ca);
    float2 pLocal = float2(dot(rel, fwd), dot(rel, side));

    float mWing   = smoothstep(0.06, 0.78, morph);
    float mLen    = smoothstep(0.08, 0.88, morph);
    float mCorner = smoothstep(0.18, 0.88, morph);
    float mMerge  = smoothstep(0.32, 0.96, morph);

    float baseTipR = L * 0.055;
    float headLen  = L * 0.82;
    float baseW    = L * 0.385;

    float midPulse = sin(saturate(morph) * PI);
    float targetHeadR = rHead * (1.0 - 0.12 * midPulse);
    float rCorner = lerp(baseTipR, targetHeadR, mCorner);

    float pivotX = lerp(-L * 0.38, 0.0, mMerge);
    float ax     = lerp(-baseTipR, pivotX, mLen);
    float backX  = lerp(-(headLen - baseTipR), pivotX, mLen);
    float halfW  = lerp(max(baseW - baseTipR, 0.5), 0.0, pow(mWing, 0.85));
    float asym = clamp(curveSpin, -1.0, 1.0) * midPulse * 0.15;

    float dSeg = sdSegment(pLocal, float2(ax, 0.0), float2(backX, 0.0)) - rCorner;
    float dTri = dSeg;
    if (halfW > 0.15 && abs(ax - backX) > 0.15)
    {
        float2 A = float2(ax, 0.0);
        float2 B = float2(backX, max(halfW * (1.0 + asym), 0.0));
        float2 C = float2(backX, -max(halfW * (1.0 - asym), 0.0));
        float triRaw = sdTriangle(pLocal, A, B, C) - rCorner;
        dTri = lerp(dSeg, triRaw, smoothstep(0.15, 1.0, halfW));
    }

    // Crisp classic short stem retracting organically into the centroid body
    float stemVis = 1.0 - smoothstep(0.04, 0.54, morph);
    if (stemVis > 0.01)
    {
        float stemEnd = lerp(backX, -(L * 1.12), stemVis);
        float stemR = L * 0.088 * stemVis;
        float dStem = sdSegment(pLocal, float2(backX * 0.78, 0.0), float2(stemEnd, 0.0)) - stemR;
        dTri = smin(dTri, dStem, 0.045 * L * stemVis);
    }

    return dTri;
}

// 0c: osu! inspired luminous precision ring + center dot (hotspot centered at (0,0))
float sdOsuCursor(float2 rel, float L, float rHead, float morph)
{
    float dist = length(rel);
    float ringR = L * 0.40;
    float ringT = L * 0.078;
    float dRing = abs(dist - ringR) - ringT;
    float dDot  = dist - (L * 0.105);
    float dRest = min(dRing, dDot);

    if (morph <= 0.001) return dRest;
    float midPulse = sin(saturate(morph) * PI);
    float targetHeadR = rHead * (1.0 - 0.12 * midPulse);
    float dBall = dist - targetHeadR;
    return lerp(dRest, dBall, smoothstep(0.06, 0.82, morph));
}

// 0d: Minimalist floating orb that stretches sleekly into the comet head
float sdDotCursor(float2 rel, float L, float rHead, float angle, float morph)
{
    float ca = cos(angle);
    float sa = sin(angle);
    float2 fwd = float2(ca, sa);
    float2 side = float2(-sa, ca);
    float2 pLocal = float2(dot(rel, fwd), dot(rel, side));

    float restR = L * 0.26;
    float midPulse = sin(saturate(morph) * PI);
    float rCur = lerp(restR, rHead * (1.0 - 0.10 * midPulse), smoothstep(0.05, 0.85, morph));
    float stretch = midPulse * L * 0.24;
    return sdSegment(pLocal, float2(0.0, 0.0), float2(-stretch, 0.0)) - rCur;
}

float sdArrowShape(float2 rel, float L, float rHead, float angle, float morph, float curveSpin, int cursorStyle)
{
    [branch]
    switch (cursorStyle)
    {
    case 1:  return sdClassicArrow(rel, L, rHead, angle, morph, curveSpin);
    case 2:  return sdOsuCursor(rel, L, rHead, morph);
    case 3:  return sdDotCursor(rel, L, rHead, angle, morph);
    default: return sdSkydiveDart(rel, L, rHead, angle, morph, curveSpin);
    }
}

// 1: Modern rounded pointing hand (hotspot locked at top of index fingertip (0,0))
float sdHandShape(float2 rel, float L)
{
    float ca = 0.99452;
    float sa = -0.10453;
    float2 p = float2(rel.x * ca - rel.y * sa, rel.x * sa + rel.y * ca);

    float dIndex  = sdSegment(p, float2(0.0, 0.105 * L), float2(0.0, 0.58 * L)) - 0.100 * L;
    float dMiddle = sdSegment(p, float2(0.195 * L, 0.35 * L), float2(0.195 * L, 0.62 * L)) - 0.095 * L;
    float dRing   = sdSegment(p, float2(0.380 * L, 0.40 * L), float2(0.380 * L, 0.65 * L)) - 0.090 * L;
    float dPinky  = sdSegment(p, float2(0.545 * L, 0.48 * L), float2(0.545 * L, 0.70 * L)) - 0.082 * L;

    float dFingers = min(min(dIndex, dMiddle), min(dRing, dPinky));
    float dPalm = sdRoundedBox(p - float2(0.245 * L, 0.74 * L), float2(0.355 * L, 0.215 * L), 0.165 * L);
    float dThumb = sdSegment(p, float2(-0.02 * L, 0.78 * L), float2(-0.23 * L, 0.54 * L)) - 0.095 * L;

    float dBody = smin(dFingers, dPalm, 0.055 * L);
    dBody = smin(dBody, dThumb, 0.065 * L);
    return dBody;
}

// 2: Refined minimalist I-Beam text cursor (hotspot centered at (0,0))
float sdIBeamShape(float2 rel, float L)
{
    float halfH = 0.48 * L;
    float serifW = 0.20 * L;
    float thick = 0.056 * L;

    float dStem = sdSegment(rel, float2(0.0, -halfH), float2(0.0, halfH)) - thick;
    float dTop  = sdSegment(rel, float2(-serifW, -halfH), float2(serifW, -halfH)) - (thick * 0.92);
    float dBot  = sdSegment(rel, float2(-serifW,  halfH), float2(serifW,  halfH)) - (thick * 0.92);

    return smin(dStem, min(dTop, dBot), 0.075 * L);
}

// 3..6: Unified rounded double-headed resize arrow along arbitrary axisAngle (hotspot at (0,0))
float sdResizeAxisShape(float2 rel, float L, float axisAngle)
{
    float ca = cos(-axisAngle);
    float sa = sin(-axisAngle);
    float2 p = float2(rel.x * ca - rel.y * sa, rel.x * sa + rel.y * ca);
    float2 q = float2(abs(p.x), p.y);

    float dShaft = sdSegment(q, float2(0.0, 0.0), float2(0.36 * L, 0.0)) - 0.058 * L;
    float tipR = 0.052 * L;
    float2 A = float2(0.50 * L - tipR, 0.0);
    float2 B = float2(0.24 * L,  0.195 * L);
    float2 C = float2(0.24 * L, -0.195 * L);
    float dHead = sdTriangle(q, A, B, C) - tipR;

    return smin(dShaft, dHead, 0.038 * L);
}

// 7: Precision rounded crosshair (hotspot at (0,0))
float sdCrossShape(float2 rel, float L)
{
    float arm = 0.46 * L;
    float r = 0.056 * L;
    float dH = sdSegment(rel, float2(-arm, 0.0), float2(arm, 0.0)) - r;
    float dV = sdSegment(rel, float2(0.0, -arm), float2(0.0, arm)) - r;
    return smin(dH, dV, 0.045 * L);
}

// 8: Four-way rounded move arrows
float sdMoveAllShape(float2 rel, float L)
{
    float2 q = abs(rel);
    if (q.y > q.x) q = q.yx;

    float dShaft = sdSegment(q, float2(0.0, 0.0), float2(0.42 * L, 0.0)) - 0.052 * L;
    float tipR = 0.042 * L;
    float2 A = float2(0.56 * L - tipR, 0.0);
    float2 B = float2(0.35 * L,  0.145 * L);
    float2 C = float2(0.35 * L, -0.145 * L);
    float dHead = sdTriangle(q, A, B, C) - tipR;

    return smin(dShaft, dHead, 0.030 * L);
}

bool IsResizeShape(int s)
{
    return (s >= 3 && s <= 6);
}

float ResizeAxisAngle(int s)
{
    if (s == 3) return 0.0;
    if (s == 4) return PI * 0.5;
    if (s == 5) return PI * 0.25;
    return -PI * 0.25;
}

float LerpSymmetricAxis(float a, float b, float t)
{
    float d = b - a;
    if (d >  PI * 0.5) d -= PI;
    if (d < -PI * 0.5) d += PI;
    return a + d * t;
}

float EvalSingleShape(int shapeId, float2 rel, float L, float rHead, float arrowAngle, float morph, float curveSpin, int cursorStyle)
{
    [branch]
    if (shapeId == 0)
    {
        return sdArrowShape(rel, L, rHead, arrowAngle, morph, curveSpin, cursorStyle);
    }

    float dRest = 1e6;
    [branch]
    switch (shapeId)
    {
    case 1:  dRest = sdHandShape(rel, L); break;
    case 2:  dRest = sdIBeamShape(rel, L); break;
    case 3:
    case 4:
    case 5:
    case 6:  dRest = sdResizeAxisShape(rel, L, ResizeAxisAngle(shapeId)); break;
    case 7:  dRest = sdCrossShape(rel, L); break;
    default: dRest = sdMoveAllShape(rel, L); break;
    }

    [branch]
    if (morph <= 0.001) return dRest;

    float midPulse = sin(saturate(morph) * PI);
    float targetHeadR = rHead * (1.0 - 0.14 * midPulse);
    float dBall = length(rel) - targetHeadR;
    float mMelt = smoothstep(0.04, 0.86, morph);
    return lerp(dRest, dBall, mMelt);
}

float EvalUnifiedCursorSDF(
    float2 rel,
    float L,
    float rHead,
    float arrowAngle,
    float morph,
    int prevShape,
    int currShape,
    float shapeBlend,
    float curveSpin,
    int cursorStyle)
{
    [branch]
    if (prevShape != currShape && shapeBlend > 0.001 && shapeBlend < 0.999 &&
        IsResizeShape(prevShape) && IsResizeShape(currShape))
    {
        float ang = LerpSymmetricAxis(ResizeAxisAngle(prevShape), ResizeAxisAngle(currShape), shapeBlend);
        float dRot = sdResizeAxisShape(rel, L, ang);
        if (morph <= 0.001) return dRot;
        float midPulse = sin(saturate(morph) * PI);
        float targetHeadR = rHead * (1.0 - 0.14 * midPulse);
        return lerp(dRot, length(rel) - targetHeadR, smoothstep(0.04, 0.86, morph));
    }

    bool doBlend = (prevShape != currShape) && (shapeBlend > 0.001) && (shapeBlend < 0.999);
    int singleId = (shapeBlend <= 0.001) ? prevShape : currShape;

    float arrowCenterOff = (cursorStyle >= 2) ? 0.0 : 1.0;
    float2 cPrev = (prevShape == 0) ? float2(0.18 * L, 0.36 * L) * arrowCenterOff
                                    : ((prevShape == 1) ? float2(0.14 * L, 0.44 * L) : float2(0.0, 0.0));
    float2 cCurr = (currShape == 0) ? float2(0.18 * L, 0.36 * L) * arrowCenterOff
                                    : ((currShape == 1) ? float2(0.14 * L, 0.44 * L) : float2(0.0, 0.0));
    float2 centerShift = (cCurr - cPrev);

    // Evaluate 1 pass (steady shape) or 2 passes (cross-shape morph) in a single [loop]
    // so FXC emits only ONE copy of the shape switch instead of 4x inlined copies!
    int passCount = doBlend ? 2 : 1;
    float dRes[2] = { 1e6, 1e6 };
    [loop]
    for (int k = 0; k < passCount; ++k)
    {
        int sid = doBlend ? ((k == 0) ? prevShape : currShape) : singleId;
        float2 pEval = rel;
        if (doBlend)
        {
            pEval = (k == 0) ? (rel - centerShift * shapeBlend) : (rel + centerShift * (1.0 - shapeBlend));
        }
        dRes[k] = EvalSingleShape(sid, pEval, L, rHead, arrowAngle, morph, curveSpin, cursorStyle);
    }

    if (!doBlend) return dRes[0];
    float bridgeBoost = 0.032 * L * sin(shapeBlend * PI);
    return lerp(dRes[0], dRes[1], shapeBlend) - bridgeBoost;
}
)HLSL";

inline constexpr const char* kFluidCursorHLSL_Part3 = R"HLSL(
float3 Hsv2Rgb(float h, float s, float v)
{
    float3 k = frac(float3(h, h + 0.6666667, h + 0.3333333));
    float3 p = abs(k * 6.0 - 3.0);
    return v * lerp(float3(1.0, 1.0, 1.0), saturate(p - 1.0), s);
}

float4 PSMain(VSOut inp) : SV_TARGET
{
    float masterOpacity = saturate(styleParams.w);
    if (masterOpacity <= 0.002)
    {
        return float4(0.0, 0.0, 0.0, 0.0);
    }

    float2 pix = inp.pixPx;
    float2 head = headState.xy;
    float morph = saturate(headState.z);
    float angle = headState.w;

    float cursorSize = geomParams.x * clickState.x;
    float rHead = geomParams.y;
    float dpi = geomParams.z;
    float showCursor = geomParams.w;

    float trailPeakOpacity = styleParams.x;
    float glowBoost = styleParams.y;
    int trailCount = (int)styleParams.z;

    int prevShape = (int)round(shapeState.x);
    int currShape = (int)round(shapeState.y);
    float shapeBlend = saturate(shapeState.z);
    float curveSpin = shapeState.w;

    int cursorStyle = (int)round(variantParams.x);
    int trailStyle  = (int)round(variantParams.y);

    float ca = cos(angle);
    float sa = sin(angle);
    float2 fwd = float2(ca, sa);

    float arrowCenterStyle = (cursorStyle >= 2) ? 0.0 : 1.0;
    float prevIsArrow = (prevShape == 0) ? arrowCenterStyle : 0.0;
    float currIsArrow = (currShape == 0) ? arrowCenterStyle : 0.0;
    float arrowFactor = lerp(prevIsArrow, currIsArrow, shapeBlend);

    // ---------------------------------------------------------
    // 1. Evaluate unified cursor SDF + offset shadow SDF in a single [loop] (only 1 copy in bytecode!)
    // ---------------------------------------------------------
    float dCursor = 1e6;
    float dShadow = 1e6;
    float2 rel = pix - head;
    bool customMode = (cursorStyle == 4) && (cursorTexInfo.x > 0.5);
    float customCanvas = cursorSize * cursorTexInfo.y;
    float maxCursorR = customMode ? (customCanvas * 1.55 + 8.0 * dpi) : (cursorSize * 1.45 + 10.0 * dpi);
    bool nearHead = (showCursor > 0.5) && (dot(rel, rel) <= maxCursorR * maxCursorR);
    float cursorPresence = nearHead ? (1.0 - smoothstep(0.08, 0.85, morph)) : 0.0;
    float rimPresence    = nearHead ? (1.0 - smoothstep(0.04, 0.62, morph)) : 0.0;

    [branch]
    if (nearHead && !customMode)
    {
        float2 shadowOff = float2(0.0, 1.35 * dpi);
        int evalPasses = (cursorPresence > 0.005) ? 2 : 1;
        float sdfOut[2] = { 1e6, 1e6 };
        [loop]
        for (int p = 0; p < evalPasses; ++p)
        {
            float2 pRel = (p == 0) ? rel : (rel - shadowOff);
            sdfOut[p] = EvalUnifiedCursorSDF(
                pRel, cursorSize, rHead, angle, morph,
                prevShape, currShape, shapeBlend, curveSpin, cursorStyle);
        }
        dCursor = sdfOut[0];
        dShadow = sdfOut[1];
    }

    // ---------------------------------------------------------
    // 2. Evaluate tapered comet / neon / osu beads trail field (skip outside trailBounds!)
    // ---------------------------------------------------------
    float trailCoreAlpha = 0.0;
    float trailGlowAlpha = 0.0;
    float dTrailNear = 1e6;
    float trailNearAlpha = 0.0;

    float aaTrail = max(0.85, 0.95 * dpi);
    float glowScale = (trailStyle == 1) ? 2.15 : ((trailStyle == 3) ? 0.85 : 1.35);
    float glowRadius = max(3.6 * dpi, rHead * glowScale);

    float headInset = (showCursor > 0.5)
        ? (1.0 - smoothstep(0.24, 0.86, morph)) * (cursorSize * 0.40) * arrowFactor
        : 0.0;
    float headRadScale = (showCursor > 0.5)
        ? lerp(0.58, 1.0, smoothstep(0.10, 0.65, morph))
        : 1.0;

    bool inTrailBox = (trailCount >= 2) &&
                      (pix.x >= trailBounds.x && pix.x <= trailBounds.z &&
                       pix.y >= trailBounds.y && pix.y <= trailBounds.w);

    [branch]
    if (inTrailBox)
    {
        [branch]
        if (trailStyle == 2)
        {
            // Style 2: osu! cursor-trail glowing orb beads along spline
            int nBeads = min(trailCount, 48);
            [loop]
            for (int i = 0; i < nBeads; ++i)
            {
                float4 nd = trailNodes[i];
                float beadR = nd.z * 1.05;
                float2 dp = pix - nd.xy;
                float maxR = beadR + glowRadius + aaTrail;
                if (abs(dp.x) > maxR || abs(dp.y) > maxR) continue;

                float dBead = length(dp) - beadR;
                float cov = 1.0 - smoothstep(-aaTrail * 0.5, aaTrail * 1.1, dBead);
                trailCoreAlpha = max(trailCoreAlpha, cov * nd.w);

                float gCov = exp(-max(dBead, 0.0) / max(glowRadius * 0.52, 1.0)) *
                             (1.0 - smoothstep(0.0, glowRadius, dBead));
                trailGlowAlpha = max(trailGlowAlpha, gCov * nd.w);

                if (i < 3 && dBead < dTrailNear)
                {
                    dTrailNear = dBead;
                    trailNearAlpha = nd.w;
                }
            }
        }
        else
        {
            // Styles 0 (Comet), 1 (Neon), 3 (Minimal): smooth tapered Catmull-Rom ribbon
            int segCount = min(trailCount - 1, 47);
            [loop]
            for (int i = 0; i < segCount; ++i)
            {
                float4 nA = trailNodes[i];
                float4 nB = trailNodes[i + 1];

                if (i == 0 && headInset > 0.01)
                {
                    nA.xy -= fwd * headInset;
                    nA.z *= headRadScale;
                }
                if (i == 0 && segCount > 1 && headInset > 0.01)
                {
                    nB.xy -= fwd * (headInset * 0.35);
                }

                float maxR = max(nA.z, nB.z) + glowRadius + aaTrail;
                float2 segMin = min(nA.xy, nB.xy) - maxR;
                float2 segMax = max(nA.xy, nB.xy) + maxR;

                if (pix.x < segMin.x || pix.x > segMax.x || pix.y < segMin.y || pix.y > segMax.y)
                    continue;

                float2 ba = nB.xy - nA.xy;
                float2 pa = pix - nA.xy;
                float h = saturate(dot(pa, ba) / max(dot(ba, ba), 1e-5));

                float rSeg = lerp(nA.z, nB.z, h);
                float aSeg = lerp(nA.w, nB.w, h);
                float dSeg = length(pa - ba * h) - rSeg;

                float cov = 1.0 - smoothstep(-aaTrail * 0.55, aaTrail * 0.95, dSeg);
                trailCoreAlpha = max(trailCoreAlpha, cov * aSeg);

                float gCov = exp(-max(dSeg, 0.0) / max(glowRadius * 0.48, 1.0)) *
                             (1.0 - smoothstep(0.0, glowRadius, dSeg));
                trailGlowAlpha = max(trailGlowAlpha, gCov * aSeg);

                if (i < 5 && dSeg < dTrailNear)
                {
                    dTrailNear = dSeg;
                    trailNearAlpha = aSeg;
                }
            }
        }
    }

    // ---------------------------------------------------------
    // 3. Unified Single-Pass Composition (Zero Seams / Zero Double-Alpha!)
    // ---------------------------------------------------------
    float meltStrength = (trailStyle == 2) ? 0.0 : (sin(saturate(morph) * PI) * step(0.02, trailNearAlpha));
    float dFused = (nearHead && meltStrength > 0.01 && dTrailNear < 1e5)
        ? smin(dCursor, dTrailNear, meltStrength * rHead * 0.38)
        : dCursor;

    float aaCursor = max(0.62, 0.70 * dpi);
    float cursorCov = nearHead
        ? (1.0 - smoothstep(-aaCursor * 0.45, aaCursor * 0.85, dFused))
        : 0.0;

    float cursorMeltMask = nearHead ? (1.0 - smoothstep(0.72, 0.96, morph)) : 0.0;
    float cursorBodyA = cursorCov * lerp(trailPeakOpacity, arrowFillColor.a, cursorPresence) * cursorMeltMask;
    float trailBodyA = trailCoreAlpha * trailPeakOpacity;

    float bodyA = saturate(max(trailBodyA, cursorBodyA));

    float gradT = saturate((rel.y + cursorSize * 0.35) / max(cursorSize * 1.1, 1.0));
    float3 restGradRGB = saturate(lerp(arrowFillColor.rgb * 1.04, arrowFillColor.rgb * 0.91, gradT));
    float colorMix = saturate(cursorCov * cursorPresence);
    float3 bodyRGB = lerp(trailCoreColor.rgb, restGradRGB, colorMix);

    float3 outRGB = float3(0.0, 0.0, 0.0);
    float outA = 0.0;

    // Layer A: Subtle trail outer contrast edge / luminous neon halo
    float haloBoost = (trailStyle == 1) ? (0.58 + glowBoost * 0.95) : (0.38 + glowBoost * 0.85);
    float trailHaloA = saturate(trailGlowAlpha * trailEdgeColor.a * haloBoost);
    if (trailHaloA > 0.0005)
    {
        outRGB = trailEdgeColor.rgb * trailHaloA;
        outA = trailHaloA;
    }

    // Layer B: Soft offset drop shadow + Skydive micro-aura under resting cursor shape
    [branch]
    if (nearHead && cursorPresence > 0.005)
    {
        float shadowBlur = 3.1 * dpi;
        float shadowCov = exp(-max(dShadow + 0.35 * dpi, 0.0) / max(shadowBlur * 0.55, 1.0)) *
                          (1.0 - smoothstep(-0.5 * dpi, shadowBlur * 1.5, dShadow));
        float sA = shadowCov * arrowShadowColor.a * cursorPresence;
        if (sA > 0.0005)
        {
            float3 sPremul = arrowShadowColor.rgb * sA;
            outRGB = sPremul + outRGB * (1.0 - sA);
            outA = sA + outA * (1.0 - sA);
        }

        float auraFade = cursorPresence * (0.22 + glowBoost * 0.85);
        if (auraFade > 0.01 && dFused < 8.0 * dpi)
        {
            float auraR = 5.5 * dpi;
            float auraCov = exp(-max(dFused, 0.0) / max(auraR * 0.45, 1.0)) *
                            (1.0 - smoothstep(0.0, auraR, dFused));
            float aA = auraCov * trailEdgeColor.a * auraFade * 0.42;
            if (aA > 0.0005)
            {
                float3 aPremul = trailEdgeColor.rgb * aA;
                outRGB = aPremul + outRGB * (1.0 - aA);
                outA = aA + outA * (1.0 - aA);
            }
        }
    }

    // Layer C: Unified seamless body
    if (bodyA > 0.0005)
    {
        float3 bPremul = bodyRGB * bodyA;
        outRGB = bPremul + outRGB * (1.0 - bodyA);
        outA = bodyA + outA * (1.0 - bodyA);
    }

    // Layer C2: Custom bitmap cursor from the active Windows cursor scheme (.cur textures)
    if (customMode && nearHead && cursorPresence > 0.005)
    {
        float melt = saturate(morph);
        float shrink = lerp(1.0, 0.58, smoothstep(0.0, 0.90, melt));
        float2 relS = rel / max(shrink, 0.2);
        float rot = 0.0; // custom bitmap cursor always stays in its rest orientation (never follows move direction)
        float cr = cos(rot);
        float sr = sin(rot);
        float2 rr = float2(cr * relS.x + sr * relS.y, -sr * relS.x + cr * relS.y);
        float texSize = max(cursorTexInfo.z, 1.0);
        float texScale = max(customCanvas, 1.0) / texSize;
        float2 tpx = rr / texScale;
        float mip = max(0.0, log2(texSize / max(customCanvas, 1.0)));

        int cs = clamp(currShape, 0, 8);
        float2 uvCurr = (tpx + cursorHotspots[cs].xy) / texSize;
        float4 tc = float4(0.0, 0.0, 0.0, 0.0);
        if (uvCurr.x >= 0.0 && uvCurr.x <= 1.0 && uvCurr.y >= 0.0 && uvCurr.y <= 1.0)
            tc = cursorTexArray.SampleLevel(cursorSamp, float3(uvCurr, (float)cs), mip);
        if (prevShape != currShape && shapeBlend > 0.001 && shapeBlend < 0.999)
        {
            int ps = clamp(prevShape, 0, 8);
            float2 uvPrev = (tpx + cursorHotspots[ps].xy) / texSize;
            float4 tp = float4(0.0, 0.0, 0.0, 0.0);
            if (uvPrev.x >= 0.0 && uvPrev.x <= 1.0 && uvPrev.y >= 0.0 && uvPrev.y <= 1.0)
                tp = cursorTexArray.SampleLevel(cursorSamp, float3(uvPrev, (float)ps), mip);
            tc = lerp(tp, tc, shapeBlend);
        }
        float ca = saturate(tc.a) * cursorPresence;
        if (ca > 0.0005)
        {
            float3 cPremul = tc.rgb * ca;
            outRGB = cPremul + outRGB * (1.0 - ca);
            outA = ca + outA * (1.0 - ca);
        }
    }

    // Layer D: Refined contrast rim around resting cursor shape
    if (nearHead && rimPresence > 0.005)
    {
        float rimWidth = 1.05 * dpi;
        float rimMask = smoothstep(-rimWidth - aaCursor, -rimWidth * 0.32, dCursor) *
                        (1.0 - smoothstep(-aaCursor * 0.30, aaCursor * 0.72, dCursor));
        float rimA = rimMask * arrowRimColor.a * rimPresence;
        if (rimA > 0.0005)
        {
            float3 rPremul = arrowRimColor.rgb * rimA;
            outRGB = rPremul + outRGB * (1.0 - rimA);
            outA = rimA + outA * (1.0 - rimA);
        }
    }

    // Layer E: Subtle tactile click ripple
    float pulse = clickState.y;
    if (pulse > 0.001 && pulse < 0.999)
    {
        float ease = 1.0 - pow(1.0 - pulse, 3.0);
        float ringR = lerp(cursorSize * 0.22, cursorSize * 1.15, ease);
        float ringDist = abs(length(pix - clickState.zw) - ringR) - (0.75 * dpi);
        float ringCov = 1.0 - smoothstep(-0.6 * dpi, 0.9 * dpi, ringDist);
        float ringA = ringCov * (1.0 - pulse) * (1.0 - pulse) * 0.34;
        if (ringA > 0.0005)
        {
            float3 cPremul = trailCoreColor.rgb * ringA;
            outRGB = cPremul + outRGB * (1.0 - ringA);
            outA = ringA + outA * (1.0 - ringA);
        }
    }

    // Layer F: Click pixel burst (ported from Mouse Trail 像素爆破)
    float burstT = burstState.x;
    if (burstT > 0.001 && burstT < 0.999)
    {
        int n = clamp((int)burstState.y, 1, 32);
        float ease = 1.0 - pow(1.0 - burstT, 3.0);
        float spread = burstParams.x;
        float bDpi = max(burstParams.z, 0.5);
        float rainbow = burstParams.w;
        float pxSize = max(1.0, 3.4 * bDpi) * (1.0 - 0.45 * burstT);
        float2 cpos = burstState.zw;
        float fade = (1.0 - burstT) * (1.0 - burstT);
        [loop]
        for (int i = 0; i < n; ++i)
        {
            float fi = (float)i;
            float h1 = frac(sin(fi * 12.9898 + 4.1414) * 43758.5453);
            float h2 = frac(sin(fi * 78.233 + 1.2345) * 24634.6345);
            float ang = h1 * 6.2831853;
            float dist = spread * ease * (0.28 + 0.72 * h2);
            float2 pp = cpos + float2(cos(ang), sin(ang)) * dist;
            pp.y += 16.0 * bDpi * burstT * burstT;
            float2 q = abs(pix - pp) - pxSize;
            float dBox = max(q.x, q.y);
            float cov = 1.0 - smoothstep(-0.9 * bDpi, 0.9 * bDpi, dBox);
            float a = cov * fade;
            if (a > 0.0005)
            {
                float3 col = (rainbow > 0.5) ? Hsv2Rgb(h1, 0.82, 1.0) : trailCoreColor.rgb;
                float gRadius = max(9.0 * bDpi * (0.5 + 0.35 * burstT), 1.0);
                float glowA = exp(-max(dBox, 0.0) / (gRadius * 0.42)) *
                              (1.0 - smoothstep(0.0, gRadius, max(dBox, 0.0))) * a * 0.45;
                if (glowA > 0.0005)
                {
                    float3 gPremul = col * glowA;
                    outRGB = gPremul + outRGB * (1.0 - glowA);
                    outA = glowA + outA * (1.0 - glowA);
                }
                float3 pPremul = col * a;
                outRGB = pPremul + outRGB * (1.0 - a);
                outA = a + outA * (1.0 - a);
            }
        }
    }

    outRGB *= masterOpacity;
    outA = saturate(outA * masterOpacity);
    outRGB = min(max(outRGB, 0.0), outA);
    return float4(outRGB, outA);
}
)HLSL";

inline std::string GetFluidCursorHLSL() {
    std::string src(kFluidCursorHLSL_Part1);
    src += kFluidCursorHLSL_Part2;
    src += kFluidCursorHLSL_Part3;
    return src;
}

} // namespace fc
