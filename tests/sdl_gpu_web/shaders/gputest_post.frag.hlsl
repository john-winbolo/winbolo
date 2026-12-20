// The SDL GPU test's finishing pass (tests/sdl_gpu_web): the first image
// scaled, or the first image on the left and the second (one float a
// pixel) as grey on the right.
Texture2D uSource : register(t0, space2);
SamplerState uSourceSampler : register(s0, space2);
Texture2D uSecond : register(t1, space2);
SamplerState uSecondSampler : register(s1, space2);

cbuffer PostUniforms : register(b0, space3) {
  float4 uPost; // x: scale of the first, y: 1 for the split view, z: scale of the second
};

struct PSInput {
  float4 pos : SV_Position;
  float2 uv : TEXCOORD0;
};

float4 main(PSInput input) : SV_Target0 {
  float4 c = uSource.Sample(uSourceSampler, input.uv);
  c.rgb *= uPost.x;
  if (uPost.y > 0.5 && input.uv.x > 0.5) {
    float d = uSecond.Sample(uSecondSampler, input.uv).r * uPost.z;
    c = float4(d, d, d, 1.0);
  }
  return float4(c.rgb, 1.0);
}
