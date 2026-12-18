// Bloom composite shared by HLSL (post.hlsl, bloom.hlsl) and C++ (engine default, tests).
// Reference-style blend (docs/agent-reports/post.md "References"): the bloom is a normalized blur of
// the WHOLE exposed HDR picture (no bright-pass threshold), mixed in as lerp(scene, bloom, k).
// Because every filter in the chain sums to one, the blurred copy has the scene's mean, and the lerp
// moves a fraction k of each pixel's light to its neighbourhood instead of adding light.
#ifndef STALWART_POST_BLOOM_H
#define STALWART_POST_BLOOM_H

// The one blend factor's default. The engine reads data/scene.cfg [post] bloom_blend (clamped to 0..1, this value
// when the key is missing) into FrameConstants.bloomBlend, which post.hlsl uses for the composite and bloom_only.
#define POST_BLOOM_BLEND 0.04
// How the two reconstructed levels make up the blurred copy. They sum to one (energy conserving).
#define POST_BLOOM_QUARTER_WEIGHT 0.55
#define POST_BLOOM_SIXTEENTH_WEIGHT (1.0 - POST_BLOOM_QUARTER_WEIGHT)
// Firefly weight in the first downsample: each tap weighs 1 / (1 + POST_BLOOM_FIREFLY * luma), renormalized.
// Off (0). A flat region keeps its value at any setting, but a simulation of the pass (post.md "Verification")
// shows 0.25 removes 14-70 % of the light of 1-16 px sources at exposed luma 50, so it damps every small lamp,
// not just single-pixel fireflies, and the blend would no longer conserve energy. At a 0.04 blend a firefly's
// glow is 16x fainter than under the old 0.64x add, and the overlapping tent keeps a moving source's energy
// exact, so nothing needs damping. Raise it only if sub-pixel speculars shimmer in motion.
#define POST_BLOOM_FIREFLY 0.0

#ifdef __cplusplus
namespace sw {
inline float PostBloomComposite(float scene, float bloom, float k) { return scene + k * (bloom - scene); }
inline float PostBloomContribution(float bloom, float k) { return k * bloom; }
}  // namespace sw
#else
// What the composite does to the exposed HDR colour (before tone mapping).
float3 PostBloomComposite(float3 scene, float3 bloom, float k) { return lerp(scene, bloom, k); }
// What the composite blends in: shown by --debug-view bloom_only.
float3 PostBloomContribution(float3 bloom, float k) { return k * bloom; }
#endif

#endif
