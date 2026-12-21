// aa_shared.h - how the samples of one multisampled pixel become one pixel (shaders/aa_resolve.hlsl, tools/aatest.cpp).
// One definition for the shader and its CPU test. Engine track.
//
// Colour. A plain mean of linear HDR samples fails where it matters most: at a lamp's edge one sample of 40 outweighs
// three of 0.02, the tone map clips the mean to white and the edge is a staircase again. Each sample is weighted by
// 1 / (1 + k * exposed luminance), the "tone mapped resolve" (credited to B. Karis in AMD's "Optimized Reversible
// Tonemapper for Resolve", gpuopen.com/learn/optimized-reversible-tonemapper-for-resolve, with k = 1), which is exactly
// the mean of x / (1 + k x) mapped back. So k belongs to the tone curve: over 105 mixes of a bright and a dark sample,
// k = 1 misses the mean of what post.hlsl shows by 0.123 of the display range on average, k = 2.5 by 0.050
// (tools/aatest.cpp sweeps it again). A flat pixel keeps its value for any k, so bloom and post still get true HDR.
#define AA_TONE_K 2.5f
//
// Glow. The weight shows an edge well by taking light away from its bright samples: right for the pixel, wrong for
// bloom, which spreads the light that is really there. A street lamp two samples wide lost its halo (claude-1's look
// verdict, 2026-12-21). So the resolve also writes what the weight removed, plain mean minus weighted mean, to
// SLOT_AA_GLOW, and only bloom's first downsample adds it back. Glass in front attenuates it like the picture (pass 11).
//
// Puddle tag (HDR alpha, ppr_shared.h). A tag is a class, not a quantity, so it is never averaged: 2.0 and 1.0 would
// blend to a code that means something else. The rule: any water sample makes the pixel a receiver whose weight is
// (sum of its samples' weights) / N, so the resolve swaps in exactly the reflection the visible share of the water owes;
// its depth is then a water sample's depth, because the reflection test needs the point on the plane. Else any lit bulb
// makes it an emitter (never a reflection source). Else neutral, with the nearest depth.
#ifndef STALWART_AA_SHARED_H
#define STALWART_AA_SHARED_H

#include "ppr_shared.h"

#ifdef __cplusplus
namespace sw {
#define AA_CFN constexpr
#else
#define AA_CFN
#endif

#define AA_MAX_SAMPLES 8u

// Weight of a sample whose exposed luminance is luma (>= 0). In (0, 1], so a sum of weights is never 0.
AA_CFN float AaSampleWeight(float luma) { return 1.0f / (1.0f + AA_TONE_K * (luma > 0.0f ? luma : 0.0f)); }

// What the weighted mean of a channel lost to the plain mean. A channel can gain a little where the bright samples are
// of another colour; that is not light to spread, and the target is unsigned.
AA_CFN float AaGlow(float plainMean, float weightedMean) { return plainMean > weightedMean ? plainMean - weightedMean : 0.0f; }

struct AaTag
{
    float weightSum;   // PprReceiverWeight summed over the water samples
    uint  water;       // water samples
    uint  emitter;     // lit bulb samples
    float waterZ;      // nearest water sample's device depth (1 = none)
    float nearZ;       // nearest sample's device depth
};

AA_CFN AaTag AaTagBegin()
{
    AaTag t = {0.0f, 0u, 0u, 1.0f, 1.0f};
    return t;
}

AA_CFN AaTag AaTagAdd(AaTag t, float alpha, float deviceZ)
{
    if (PprTagIsReceiver(alpha))
    {
        t.weightSum += PprReceiverWeight(alpha);
        t.water += 1u;
        t.waterZ = deviceZ < t.waterZ ? deviceZ : t.waterZ;
    }
    if (PprTagIsEmitter(alpha)) t.emitter += 1u;
    t.nearZ = deviceZ < t.nearZ ? deviceZ : t.nearZ;
    return t;
}

AA_CFN float AaTagResolve(AaTag t, uint samples)
{
    return t.water > 0u ? PprEncodeReceiver(t.weightSum / float(samples)) : (t.emitter > 0u ? PPR_TAG_EMITTER : PPR_TAG_NEUTRAL);
}

AA_CFN float AaDepthResolve(AaTag t) { return t.water > 0u ? t.waterZ : t.nearZ; }

#ifdef __cplusplus
} // namespace sw
#endif
#endif
