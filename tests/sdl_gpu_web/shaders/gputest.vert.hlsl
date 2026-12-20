// The SDL GPU test's mesh vertex shader (tests/sdl_gpu_web): places a
// vertex, passes its colour and texture place on, and gives where it is
// seen from the light. With uOffset.w set it lifts the vertex by a value
// read with Load from a float texture, one texel a column.

cbuffer VertexUniforms : register(b0, space1) {
  float4x4 uMvp;
  float4x4 uLight;
  float4 uOffset; // xyz added to the position; w how far a fetched value lifts it
  float4 uScale;  // xyz scale of the position
};

Texture2D<float4> uFetch : register(t0, space0);
SamplerState uFetchSampler : register(s0, space0);

struct VSInput {
  float3 pos : TEXCOORD0;
  float2 uv : TEXCOORD1;
  float4 colour : TEXCOORD2;
};

struct VSOutput {
  float4 pos : SV_Position;
  float4 colour : TEXCOORD0;
  float2 uv : TEXCOORD1;
  float4 light : TEXCOORD2;
  float depth : TEXCOORD3;
};

VSOutput main(VSInput input, uint id : SV_VertexID) {
  VSOutput o;
  float3 p = input.pos * uScale.xyz + uOffset.xyz;
  float4 colour = input.colour;
  if (uOffset.w != 0.0) {
    float4 f = uFetch.Load(int3((int)(id % 64u), 0, 0));
    p.y += f.x * uOffset.w;
    colour.rgb = lerp(colour.rgb, f.yzw, 0.7);
  }
  o.pos = mul(uMvp, float4(p, 1.0));
  o.light = mul(uLight, float4(p, 1.0));
  o.colour = colour;
  o.uv = input.uv;
  o.depth = o.pos.w;
  return o;
}
