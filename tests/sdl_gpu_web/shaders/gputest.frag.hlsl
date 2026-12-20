// The SDL GPU test's mesh fragment shader (tests/sdl_gpu_web): vertex
// colour, times a layer of a 2D array texture, darkened where the shadow
// map (slot 1) holds something nearer the light, times two uniform blocks.
// GPUTEST_TWO_TARGETS also writes the distance into a second target.

Texture2DArray uArray : register(t0, space2);
SamplerState uArraySampler : register(s0, space2);
Texture2D uShadow : register(t1, space2);
SamplerState uShadowSampler : register(s1, space2);

cbuffer FragmentUniforms : register(b0, space3) {
  float4 uTint; // multiplies the colour
  float4 uMode; // x: texture share, y: layer, z: shadow share, w: alpha (0: keep)
};

cbuffer FragmentGlobal : register(b1, space3) {
  float4 uGlobal; // multiplies the colour; pushed once a command buffer
};

struct PSInput {
  float4 pos : SV_Position;
  float4 colour : TEXCOORD0;
  float2 uv : TEXCOORD1;
  float4 light : TEXCOORD2;
  float depth : TEXCOORD3;
};

struct PSOutput {
  float4 colour : SV_Target0;
#ifdef GPUTEST_TWO_TARGETS
  float distance : SV_Target1;
#endif
};

PSOutput main(PSInput input) {
  PSOutput o;
  float4 c = input.colour * uTint;
  if (uMode.x > 0.0) {
    float4 t = uArray.Sample(uArraySampler, float3(input.uv, uMode.y));
    c.rgb = lerp(c.rgb, c.rgb * t.rgb, uMode.x);
  }
  if (uMode.z > 0.0) {
    float3 l = input.light.xyz / input.light.w;
    float2 at = float2(l.x * 0.5 + 0.5, 0.5 - l.y * 0.5);
    float nearest = uShadow.SampleLevel(uShadowSampler, at, 0.0).r;
    float lit = (l.z - 0.01 <= nearest) ? 1.0 : 0.35;
    c.rgb *= lerp(1.0, lit, uMode.z);
  }
  if (uMode.w > 0.0) c.a = uMode.w;
  c.rgb *= uGlobal.rgb;
  o.colour = c;
#ifdef GPUTEST_TWO_TARGETS
  o.distance = input.depth;
#endif
  return o;
}
