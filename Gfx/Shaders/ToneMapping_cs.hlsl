// ALM_REQUIRE_VARIANT(ODT_MODE=0, TONEMAPPER=0)
// ODT_MODE: 0 = SDR (sRGB fit), 1..3 = HDR ODT peaks 1000/2000/4000 nits
// TONEMAPPER: 0 = ACES output transform, 1 = GT7 tone mapping

#include "Interop/RenderResources.h"
#include "BindlessRS.hlsli"
#include "Common.hlsli"
#include "Color.hlsli"

//**********************************************************************
// ACES 1.x output transform
//
// Portions ported from Unity's com.unity.render-pipelines.core ACES.hlsl,
// which is the realtime port of the reference CTL from
// https://github.com/ampas/aces-dev (Copyright 2015 A.M.P.A.S., Academy
// license). The SDR path uses Stephen Hill's (@self_shadow) single density
// fit of RRT+ODT (sRGB), as popularized by MJP's BakingLab.
//**********************************************************************

static const float ACES_PI = 3.1415926535897932;

// Precomputed matrices (pre-transposed), see aces-dev README-MATRIX.md
// sRGB => XYZ => D65_2_D60 => AP0
static const float3x3 sRGB_2_AP0 = {
    0.4397010, 0.3829780, 0.1773350,
    0.0897923, 0.8134230, 0.0967616,
    0.0175440, 0.1115440, 0.8707040
};

// sRGB => XYZ => D65_2_D60 => AP1 (equivalent to the Hill fit input matrix)
static const float3x3 sRGB_2_AP1 = {
    0.61319, 0.33951, 0.04737,
    0.07021, 0.91634, 0.01345,
    0.02062, 0.10957, 0.86961
};

static const float3x3 AP0_2_AP1_MAT = {
     1.4514393161, -0.2365107469, -0.2149285693,
    -0.0765537734,  1.1762296998, -0.0996759264,
     0.0083161484, -0.0060324498,  0.9977163014
};

static const float3x3 AP1_2_AP0_MAT = {
     0.6954522414, 0.1406786965, 0.1638690622,
     0.0447945634, 0.8596711185, 0.0955343182,
    -0.0055258826, 0.0040252103, 1.0015006723
};

static const float3x3 AP1_2_XYZ_MAT = {
     0.6624541811, 0.1340042065, 0.1561876870,
     0.2722287168, 0.6740817658, 0.0536895174,
    -0.0055746495, 0.0040607335, 1.0103391003
};

static const float3x3 XYZ_2_AP1_MAT = {
     1.6410233797, -0.3248032942, -0.2364246952,
    -0.6636628587,  1.6153315917,  0.0167563477,
     0.0117218943, -0.0082844420,  0.9883948585
};

static const float3x3 XYZ_2_REC2020_MAT = {
     1.7166511880, -0.3556707838, -0.2533662814,
    -0.6666843518,  1.6164812366,  0.0157685458,
     0.0176398574, -0.0427706133,  0.9421031212
};

static const float3x3 D60_2_D65_CAT = {
     0.98722400, -0.00611327, 0.0159533,
    -0.00759836,  1.00186000, 0.0053302,
     0.00307257, -0.00509595, 1.0816800
};

static const float3 AP1_RGB2Y = float3(0.272229, 0.674082, 0.0536895);

//**********************************************************************
// SDR path: Hill's single density fit of RRT + ODT (sRGB)
// rec.709 scene-linear in, rec.709 display-linear out
//**********************************************************************

// AP1 -> rec.709
static const float3x3 ACESOutputMatrix = {
    {  1.60475, -0.53108, -0.07367 },
    { -0.10208,  1.10813, -0.00605 },
    { -0.00327, -0.07276,  1.07602 }
};

float3 RRTAndODTFit(float3 v)
{
    float3 a = v * (v + 0.0245786) - 0.000090537;
    float3 b = v * (0.983729 * v + 0.4329510) + 0.238081;
    return a / b;
}

float3 ACESFitted(float3 color)
{
    color = mul(sRGB_2_AP1, color);
    color = RRTAndODTFit(color);
    color = mul(ACESOutputMatrix, color);
    return color;
}

//**********************************************************************
// RRT: full reference rendering transform (AP0 in, OCES out)
//**********************************************************************

float rgb_2_saturation(float3 rgb)
{
    const float TINY = 1e-4;
    float mi = min(min(rgb.r, rgb.g), rgb.b);
    float ma = max(max(rgb.r, rgb.g), rgb.b);
    return (max(ma, TINY) - max(mi, TINY)) / max(ma, 1e-2);
}

float rgb_2_yc(float3 rgb)
{
    const float ycRadiusWeight = 1.75;

    // YC is ~ Y + K * Chroma, a cone-shaped surface in RGB space with the tip
    // on the neutral axis towards white. Normalized: RGB 1 1 1 maps to YC = 1
    float r = rgb.x;
    float g = rgb.y;
    float b = rgb.z;
    float k = b * (b - g) + g * (g - r) + r * (r - b);
    k = max(k, 0.0); // avoid precision issues making sqrt(k) undefined
    float chroma = sqrt(k);
    return (b + g + r + ycRadiusWeight * chroma) / 3.0;
}

float rgb_2_hue(float3 rgb)
{
    // Geometric hue angle in degrees (0-360); neutral colors have undefined hue
    if (rgb.x == rgb.y && rgb.y == rgb.z)
        return 0.0;

    float hue = (180.0 / ACES_PI) * atan2(sqrt(3.0) * (rgb.y - rgb.z), 2.0 * rgb.x - rgb.y - rgb.z);
    if (hue < 0.0)
        hue += 360.0;
    return hue;
}

float center_hue(float hue, float centerH)
{
    float hueCentered = hue - centerH;
    if (hueCentered < -180.0)
        hueCentered += 360.0;
    else if (hueCentered > 180.0)
        hueCentered -= 360.0;
    return hueCentered;
}

float sigmoid_shaper(float x)
{
    // Sigmoid function in the range 0 to 1 spanning -2 to +2
    float t = max(1.0 - abs(x / 2.0), 0.0);
    float y = 1.0 + (x >= 0.0 ? 1.0 : -1.0) * (1.0 - t * t);
    return y / 2.0;
}

float glow_fwd(float ycIn, float glowGainIn, float glowMid)
{
    if (ycIn <= 2.0 / 3.0 * glowMid)
        return glowGainIn;
    else if (ycIn >= 2.0 * glowMid)
        return 0.0;
    else
        return glowGainIn * (glowMid / ycIn - 1.0 / 2.0);
}

// B-spline basis for the segmented splines
static const float3x3 SPLINE_M = {
     0.5, -1.0, 0.5,
    -1.0,  1.0, 0.0,
     0.5,  0.5, 0.0
};

float segmented_spline_c5_fwd(float x)
{
    const float coefsLow[6] = { -4.0000000000, -4.0000000000, -3.1573765773, -0.4852499958, 1.8477324706, 1.8477324706 }; // B-spline between minPoint and midPoint (log luminance)
    const float coefsHigh[6] = { -0.7185482425, 2.0810307172, 3.6681241237, 4.0000000000, 4.0000000000, 4.0000000000 }; // B-spline between midPoint and maxPoint (log luminance)
    const float2 minPoint = float2(0.18 * exp2(-15.0), 0.0001); // {luminance, luminance} linear extension below this
    const float2 midPoint = float2(0.18, 0.48);
    const float2 maxPoint = float2(0.18 * exp2(18.0), 10000.0); // linear extension above this
    const float slopeLow = 0.0;
    const float slopeHigh = 0.0;

    const int N_KNOTS_LOW = 4;
    const int N_KNOTS_HIGH = 4;

    // Check for negatives or zero before taking the log
    float xCheck = x;
    if (xCheck <= 0.0)
        xCheck = 1e-6;

    float logx = log10(xCheck);
    float logy;

    if (logx <= log10(minPoint.x))
    {
        logy = logx * slopeLow + (log10(minPoint.y) - slopeLow * log10(minPoint.x));
    }
    else if (logx < log10(midPoint.x))
    {
        float knot_coord = float(N_KNOTS_LOW - 1) * (logx - log10(minPoint.x)) / (log10(midPoint.x) - log10(minPoint.x));
        int j = int(knot_coord);
        float t = knot_coord - float(j);

        float3 cf = float3(coefsLow[j], coefsLow[j + 1], coefsLow[j + 2]);
        float3 monomials = float3(t * t, t, 1.0);
        logy = dot(monomials, mul(SPLINE_M, cf));
    }
    else if (logx < log10(maxPoint.x))
    {
        float knot_coord = float(N_KNOTS_HIGH - 1) * (logx - log10(midPoint.x)) / (log10(maxPoint.x) - log10(midPoint.x));
        int j = int(knot_coord);
        float t = knot_coord - float(j);

        float3 cf = float3(coefsHigh[j], coefsHigh[j + 1], coefsHigh[j + 2]);
        float3 monomials = float3(t * t, t, 1.0);
        logy = dot(monomials, mul(SPLINE_M, cf));
    }
    else
    {
        logy = logx * slopeHigh + (log10(maxPoint.y) - slopeHigh * log10(maxPoint.x));
    }

    return pow(10.0, logy);
}

struct SegmentedSplineParamsC9
{
    float coefsLow[10];  // B-spline between minPoint and midPoint (log luminance)
    float coefsHigh[10]; // B-spline between midPoint and maxPoint (log luminance)
    float2 minPoint;     // {luminance, luminance} linear extension below this
    float2 midPoint;
    float2 maxPoint;     // linear extension above this
    float slopeLow;
    float slopeHigh;
};

float segmented_spline_c9_fwd(float x, SegmentedSplineParamsC9 params)
{
    const int N_KNOTS_LOW = 8;
    const int N_KNOTS_HIGH = 8;

    float xCheck = x;
    if (xCheck <= 0.0)
        xCheck = 1e-4;

    float logx = log10(xCheck);
    float logy;

    if (logx <= log10(params.minPoint.x))
    {
        logy = logx * params.slopeLow + (log10(params.minPoint.y) - params.slopeLow * log10(params.minPoint.x));
    }
    else if (logx < log10(params.midPoint.x))
    {
        float knot_coord = float(N_KNOTS_LOW - 1) * (logx - log10(params.minPoint.x)) / (log10(params.midPoint.x) - log10(params.minPoint.x));
        int j = int(knot_coord);
        float t = knot_coord - float(j);

        float3 cf = float3(params.coefsLow[j], params.coefsLow[j + 1], params.coefsLow[j + 2]);
        float3 monomials = float3(t * t, t, 1.0);
        logy = dot(monomials, mul(SPLINE_M, cf));
    }
    else if (logx < log10(params.maxPoint.x))
    {
        float knot_coord = float(N_KNOTS_HIGH - 1) * (logx - log10(params.midPoint.x)) / (log10(params.maxPoint.x) - log10(params.midPoint.x));
        int j = int(knot_coord);
        float t = knot_coord - float(j);

        float3 cf = float3(params.coefsHigh[j], params.coefsHigh[j + 1], params.coefsHigh[j + 2]);
        float3 monomials = float3(t * t, t, 1.0);
        logy = dot(monomials, mul(SPLINE_M, cf));
    }
    else
    {
        logy = logx * params.slopeHigh + (log10(params.maxPoint.y) - params.slopeHigh * log10(params.maxPoint.x));
    }

    return pow(10.0, logy);
}

SegmentedSplineParamsC9 GetSplineParams_ODT1000Nits()
{
    const float coefsLow[10] = { -4.9706219331, -3.0293780669, -2.1262, -1.5105, -1.0578, -0.4668, 0.11938, 0.7088134201, 1.2911865799, 1.2911865799 };
    const float coefsHigh[10] = { 0.8089132070, 1.1910867930, 1.5683, 1.9483, 2.3083, 2.6384, 2.8595, 2.9872608805, 3.0127391195, 3.0127391195 };

    SegmentedSplineParamsC9 params;
    [unroll]
    for (int i = 0; i < 10; ++i)
    {
        params.coefsLow[i] = coefsLow[i];
        params.coefsHigh[i] = coefsHigh[i];
    }
    params.minPoint = float2(segmented_spline_c5_fwd(0.18 * exp2(-12.0)), 0.0001);
    params.midPoint = float2(segmented_spline_c5_fwd(0.18), 10.0);
    params.maxPoint = float2(segmented_spline_c5_fwd(0.18 * exp2(10.0)), 1000.0);
    params.slopeLow = 3.0;
    params.slopeHigh = 0.06;
    return params;
}

SegmentedSplineParamsC9 GetSplineParams_ODT2000Nits()
{
    const float coefsLow[10] = { -4.9706219331, -3.0293780669, -2.1262, -1.5105, -1.0578, -0.4668, 0.11938, 0.7088134201, 1.2911865799, 1.2911865799 };
    const float coefsHigh[10] = { 0.8019952042, 1.1980047958, 1.5943000000, 1.9973000000, 2.3783000000, 2.7684000000, 3.0515000000, 3.2746293562, 3.3274306351, 3.3274306351 };

    SegmentedSplineParamsC9 params;
    [unroll]
    for (int i = 0; i < 10; ++i)
    {
        params.coefsLow[i] = coefsLow[i];
        params.coefsHigh[i] = coefsHigh[i];
    }
    params.minPoint = float2(segmented_spline_c5_fwd(0.18 * exp2(-12.0)), 0.0001);
    params.midPoint = float2(segmented_spline_c5_fwd(0.18), 10.0);
    params.maxPoint = float2(segmented_spline_c5_fwd(0.18 * exp2(11.0)), 2000.0);
    params.slopeLow = 3.0;
    params.slopeHigh = 0.12;
    return params;
}

SegmentedSplineParamsC9 GetSplineParams_ODT4000Nits()
{
    const float coefsLow[10] = { -4.9706219331, -3.0293780669, -2.1262, -1.5105, -1.0578, -0.4668, 0.11938, 0.7088134201, 1.2911865799, 1.2911865799 };
    const float coefsHigh[10] = { 0.7973186613, 1.2026813387, 1.6093000000, 2.0108000000, 2.4148000000, 2.8179000000, 3.1725000000, 3.5344995451, 3.6696204376, 3.6696204376 };

    SegmentedSplineParamsC9 params;
    [unroll]
    for (int i = 0; i < 10; ++i)
    {
        params.coefsLow[i] = coefsLow[i];
        params.coefsHigh[i] = coefsHigh[i];
    }
    params.minPoint = float2(segmented_spline_c5_fwd(0.18 * exp2(-12.0)), 0.0001);
    params.midPoint = float2(segmented_spline_c5_fwd(0.18), 10.0);
    params.maxPoint = float2(segmented_spline_c5_fwd(0.18 * exp2(12.0)), 4000.0);
    params.slopeLow = 3.0;
    params.slopeHigh = 0.3;
    return params;
}

static const float RRT_GLOW_GAIN = 0.05;
static const float RRT_GLOW_MID = 0.08;

static const float RRT_RED_SCALE = 0.82;
static const float RRT_RED_PIVOT = 0.03;
static const float RRT_RED_HUE = 0.0;
static const float RRT_RED_WIDTH = 135.0;

static const float RRT_SAT_FACTOR = 0.96;

// Full RRT: AP0 scene-linear in, OCES out
float3 RRT(float3 aces)
{
    // --- Glow module --- //
    float saturation = rgb_2_saturation(aces);
    float ycIn = rgb_2_yc(aces);
    float s = sigmoid_shaper((saturation - 0.4) / 0.2);
    float addedGlow = 1.0 + glow_fwd(ycIn, RRT_GLOW_GAIN * s, RRT_GLOW_MID);
    aces *= addedGlow;

    // --- Red modifier --- //
    float hue = rgb_2_hue(aces);
    float centeredHue = center_hue(hue, RRT_RED_HUE);
    float hueWeight = smoothstep(0.0, 1.0, 1.0 - abs(2.0 * centeredHue / RRT_RED_WIDTH));
    hueWeight *= hueWeight;

    aces.r += hueWeight * saturation * (RRT_RED_PIVOT - aces.r) * (1.0 - RRT_RED_SCALE);

    // --- ACES to RGB rendering space --- //
    aces = clamp(aces, 0.0, 65504.0); // avoids saturated negative colors becoming positive in the matrix
    float3 rgbPre = mul(AP0_2_AP1_MAT, aces);
    rgbPre = clamp(rgbPre, 0.0, 65504.0);

    // --- Global desaturation --- //
    rgbPre = lerp(dot(rgbPre, AP1_RGB2Y).xxx, rgbPre, RRT_SAT_FACTOR.xxx);

    // --- Apply the tonescale independently in rendering-space RGB --- //
    float3 rgbPost;
    rgbPost.x = segmented_spline_c5_fwd(rgbPre.x);
    rgbPost.y = segmented_spline_c5_fwd(rgbPre.y);
    rgbPost.z = segmented_spline_c5_fwd(rgbPre.z);

    // --- RGB rendering space to OCES --- //
    return mul(AP1_2_AP0_MAT, rgbPost);
}

//**********************************************************************
// ODT: Rec.2020 HDR output transforms (ST.2084 displays)
//**********************************************************************

float3 Y_2_linCV(float3 Y, float Ymax, float Ymin)
{
    return (Y - Ymin) / (Ymax - Ymin);
}

static const float ODT_SAT_FACTOR = 0.93;

// OCES in, display-linear Rec.2020 out, normalized [0, 1] to the ODT peak
float3 ODT_Rec2020_ToLinear(float3 oces)
{
#if ODT_MODE == 1
    SegmentedSplineParamsC9 params = GetSplineParams_ODT1000Nits();
#elif ODT_MODE == 2
    SegmentedSplineParamsC9 params = GetSplineParams_ODT2000Nits();
#else
    SegmentedSplineParamsC9 params = GetSplineParams_ODT4000Nits();
#endif

    // OCES to RGB rendering space
    float3 rgbPre = mul(AP0_2_AP1_MAT, oces);

    // Apply the tonescale independently in rendering-space RGB
    float3 rgbPost;
    rgbPost.x = segmented_spline_c9_fwd(rgbPre.x, params);
    rgbPost.y = segmented_spline_c9_fwd(rgbPre.y, params);
    rgbPost.z = segmented_spline_c9_fwd(rgbPre.z, params);

    // Scale luminance to linear code value
    float3 linearCV = Y_2_linCV(rgbPost, params.maxPoint.y, params.minPoint.y);

    // Apply desaturation to compensate for luminance difference
    linearCV = lerp(dot(linearCV, AP1_RGB2Y).xxx, linearCV, ODT_SAT_FACTOR.xxx);

    // Convert to display primary encoding: rendering space RGB to XYZ
    float3 XYZ = mul(AP1_2_XYZ_MAT, linearCV);

    // Apply CAT from ACES white point to assumed observer adapted white point
    XYZ = mul(D60_2_D65_CAT, XYZ);

    // CIE XYZ to display primaries
    linearCV = mul(XYZ_2_REC2020_MAT, XYZ);

    // Handle out-of-gamut values (no high clamp: the ODT peak is the display max)
    return max(linearCV, 0.0);
}

//**********************************************************************
// GT7 tone mapping
//
// Port of Polyphony Digital's sample implementation "gt7_tone_mapping.cpp"
// (MIT, (c) 2025 Polyphony Digital Inc.), from the SIGGRAPH 2025 course
// "Driving Toward Reality: Physically Based Tone Mapping and Perceptual
// Fidelity in Gran Turismo 7". A color volume mapping operator: per-channel
// curve blended with a hue-preserving UCS (ICtCp) scaled result.
//
// Frame-buffer convention: 1.0 = 100 nits of physical luminance.
//**********************************************************************

static const float GT7_REF_LUMINANCE = 100.0;   // cd/m^2 <-> 1.0 frame-buffer
static const float GT7_CURVE_ALPHA = 0.25;
static const float GT7_CURVE_GRAY_POINT = 0.538;
static const float GT7_CURVE_LINEAR_SECTION = 0.444;
static const float GT7_CURVE_TOE_STRENGTH = 1.28;
static const float GT7_BLEND_RATIO = 0.6;
static const float GT7_FADE_START = 0.98;
static const float GT7_FADE_END = 1.16;

float GT7InvEotfSt2084(float v)
{
    // Inverse EOTF for ST-2084 (PQ), operating on frame-buffer units
    const float m1 = 0.1593017578125f;  // (2610 / 4096) / 4
    const float m2 = 78.84375f;         // (2523 / 4096) * 128
    const float c1 = 0.8359375f;        // 3424 / 4096
    const float c2 = 18.8515625f;       // (2413 / 4096) * 32
    const float c3 = 18.6875f;          // (2392 / 4096) * 32

    float physical = v * GT7_REF_LUMINANCE;
    float y = physical / 10000.0f;
    float ym = pow(y, m1);
    return exp2(m2 * (log2(c1 + c2 * ym) - log2(1.0f + c3 * ym)));
}

float GT7EotfSt2084(float n)
{
    // EOTF for ST-2084 (PQ), output in frame-buffer units
    const float m1 = 0.1593017578125f;
    const float m2 = 78.84375f;
    const float c1 = 0.8359375f;
    const float c2 = 18.8515625f;
    const float c3 = 18.6875f;

    float nn = clamp(n, 0.0, 1.0);
    float np = pow(nn, 1.0 / m2);
    float l = max(np - c1, 0.0f) / (c2 - c3 * np);
    return pow(l, 1.0 / m1) * GT7_REF_LUMINANCE;
}

// Linear Rec.2020 in, ICtCp out (ITU-T T.302)
float3 GT7RgbToICtCp(float3 rgb)
{
    float l = (rgb.r * 1688.0f + rgb.g * 2146.0f + rgb.b * 262.0f) / 4096.0f;
    float m = (rgb.r * 683.0f + rgb.g * 2951.0f + rgb.b * 462.0f) / 4096.0f;
    float s = (rgb.r * 99.0f + rgb.g * 309.0f + rgb.b * 3688.0f) / 4096.0f;

    float lPQ = GT7InvEotfSt2084(l);
    float mPQ = GT7InvEotfSt2084(m);
    float sPQ = GT7InvEotfSt2084(s);

    return float3((2048.0f * lPQ + 2048.0f * mPQ) / 4096.0f,
                  (6610.0f * lPQ - 13613.0f * mPQ + 7003.0f * sPQ) / 4096.0f,
                  (17933.0f * lPQ - 17390.0f * mPQ - 543.0f * sPQ) / 4096.0f);
}

// ICtCp in, linear Rec.2020 out (ITU-T T.302)
float3 GT7ICtCpToRgb(float3 ictCp)
{
    float l = ictCp.x + 0.00860904f * ictCp.y + 0.11103f * ictCp.z;
    float m = ictCp.x - 0.00860904f * ictCp.y - 0.11103f * ictCp.z;
    float s = ictCp.x + 0.560031f * ictCp.y - 0.320627f * ictCp.z;

    float lLin = GT7EotfSt2084(l);
    float mLin = GT7EotfSt2084(m);
    float sLin = GT7EotfSt2084(s);

    return float3(max(3.43661f * lLin - 2.50645f * mLin + 0.0698454f * sLin, 0.0f),
                  max(-0.79133f * lLin + 1.9836f * mLin - 0.192271f * sLin, 0.0f),
                  max(-0.0259499f * lLin - 0.0989137f * mLin + 1.12486f * sLin, 0.0f));
}

// "GT Tone Mapping" curve with convergent shoulder (per channel)
float GT7EvaluateCurve(float x, float peakFb)
{
    if (x < 0.0f)
        return 0.0f;

    // Pre-computed shoulder constants (GTToneMappingCurveV2::initializeCurve)
    const float k = (GT7_CURVE_LINEAR_SECTION - 1.0f) / (GT7_CURVE_ALPHA - 1.0f);
    const float kA = peakFb * GT7_CURVE_LINEAR_SECTION + peakFb * k;
    const float kB = -peakFb * k * exp(GT7_CURVE_LINEAR_SECTION / k);
    const float kC = -1.0f / (k * peakFb);

    float weightLinear = smoothstep(0.0f, GT7_CURVE_GRAY_POINT, x);
    float weightToe = 1.0f - weightLinear;

    // Shoulder mapping for highlights
    float shoulder = kA + kB * exp(x * kC);

    if (x < GT7_CURVE_LINEAR_SECTION * peakFb)
    {
        float toeMapped = GT7_CURVE_GRAY_POINT * pow(x / GT7_CURVE_GRAY_POINT, GT7_CURVE_TOE_STRENGTH);
        return weightToe * toeMapped + weightLinear * x;
    }
    else
    {
        return shoulder;
    }
}

// GT7 tone mapping operator.
// Input: linear Rec.2020 in frame-buffer units. Output: linear Rec.2020 in frame-buffer
// units multiplied by outScale:
//   SDR: outScale = 1/peakFb -> [0, 1], ready for the sRGB OETF
//   HDR: outScale = 100/203  -> 1.0 = 203 nits (the engine's ToneMapped contract)
float3 GT7ToneMapping(float3 rgb, float peakFb, float outScale)
{
    // Per-channel tone mapping ("skewed" color)
    float3 skewedRgb = float3(GT7EvaluateCurve(rgb.r, peakFb),
                              GT7EvaluateCurve(rgb.g, peakFb),
                              GT7EvaluateCurve(rgb.b, peakFb));

    // Hue-preserving UCS scaling
    float3 ucs = GT7RgbToICtCp(rgb);
    float3 skewedUcs = GT7RgbToICtCp(skewedRgb);

    float targetUcs = GT7InvEotfSt2084(peakFb); // I of a gray at the target luminance
    float chromaScale = 1.0f - smoothstep(GT7_FADE_START, GT7_FADE_END, ucs.x / targetUcs);

    float3 scaledUcs = float3(skewedUcs.x, ucs.y * chromaScale, ucs.z * chromaScale);
    float3 scaledRgb = GT7ICtCpToRgb(scaledUcs);

    float3 blended = (1.0f - GT7_BLEND_RATIO) * skewedRgb + GT7_BLEND_RATIO * scaledRgb;
    return min(blended, peakFb) * outScale;
}

//**********************************************************************
// Tonemapper
//**********************************************************************

// ODT output scale: normalized to the fixed 203 nits reference white (BT.2408)
static const float ODTPeakScale = ODT_MODE == 1 ? 1000.0 / 203.0 :
                                  ODT_MODE == 2 ? 2000.0 / 203.0 :
                                  ODT_MODE == 3 ? 4000.0 / 203.0 : 1.0;

// ACES creative trim: anchors mid gray at 18% of the paper white (the ACES ODTs
// would put it at 10 nits)
static const float ACESCreativeTrim = 203.0 * 0.18 / 10.0;

// GT7 HDR peak in frame-buffer units (peak nits / 100)
static const float GT7PeakFb = ODT_MODE >= 1 ? (ODTPeakScale * 203.0) / GT7_REF_LUMINANCE : 1.0;

// GT7 output scale: HDR output normalized to 1.0 = 203 nits
static const float GT7OutScale = GT7_REF_LUMINANCE / 203.0;

// Input anchor: our exposed mid gray (0.18) lands on the curve's gray point (0.538 fb =
// 53.8 nits with the 203 paper white), where Polyphony's auto-exposure expects it
static const float GT7InputScale = GT7_CURVE_GRAY_POINT / 0.18;

ConstantBuffer<interop::TonemapConstants> Constants : register(b0);

[RootSignature(BindlessRootSignature)]
[numthreads(16, 16, 1)]
void main(uint3 DTid : SV_DispatchThreadID)
{
    Texture2D<float4> inputTexture = ResourceDescriptorHeap[Constants.InputColorTextureDI];
    Texture2D<float> exposureRatioTexture = ResourceDescriptorHeap[Constants.InputExposureRatioTextureDI];
    RWTexture2D<float4> outputTexture = ResourceDescriptorHeap[Constants.OutputTextureDI];
    
    if (any(DTid.xy >= Constants.TextureDims))
        return;
            
    float4 color = inputTexture[DTid.xy];
    color.rgb *= exposureRatioTexture[uint2(0, 0)];
    color.rgb = ClampFP16(color.rgb); // FP16 max guard
    color.rgb = max(color.rgb, 0.0);

#if TONEMAPPER == 0

    // ============ ACES output transform ============

  #if ODT_MODE == 0
    // SDR: fitted RRT+ODT for sRGB
    color.rgb = saturate(ACESFitted(color.rgb));
  #else
    // HDR: full RRT + ODT for the display's peak luminance, normalized to the fixed
    // 203 nits reference white. The paper white acts as a creative white exposure
    // offset (the ACES ODTs would anchor mid gray at 10 nits)
    color.rgb *= Constants.PaperWhiteScale * ACESCreativeTrim;

    float3 oces = RRT(mul(sRGB_2_AP0, color.rgb));
    color.rgb = ODT_Rec2020_ToLinear(oces) * ODTPeakScale;
  #endif

#else

    // ============ GT7 tone mapping ============
    // Scene (rec.709, 1.0 = paper white) -> linear rec.2020 at 100-nit frame-buffer scale,
    // anchored so our mid gray hits the curve's gray point (see GT7InputScale)
    float3 fb2020 = Rec709ToRec2020(color.rgb) * Constants.PaperWhiteScale * GT7InputScale;

  #if ODT_MODE == 0
    // SDR: peak at the paper white, output mapped to [0, 1] for the sRGB OETF
    float sdrPeakFb = Constants.PaperWhiteScale * (203.0 / GT7_REF_LUMINANCE);
    color.rgb = Rec2020ToRec709(GT7ToneMapping(fb2020, sdrPeakFb, 1.0f / sdrPeakFb));
  #else
    // HDR: peak at the ODT peak luminance, output normalized to 1.0 = 203 nits
    color.rgb = GT7ToneMapping(fb2020, GT7PeakFb, GT7OutScale);
  #endif

#endif

    outputTexture[DTid.xy] = color;
}
