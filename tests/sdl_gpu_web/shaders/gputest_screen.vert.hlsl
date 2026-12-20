// The SDL GPU test's full-screen triangle (tests/sdl_gpu_web), with no
// vertex buffer; uv 0,0 at the top left.
struct VSOutput {
  float4 pos : SV_Position;
  float2 uv : TEXCOORD0;
};

VSOutput main(uint id : SV_VertexID) {
  VSOutput o;
  float2 p = float2((float)((id << 1) & 2u), (float)(id & 2u));
  o.pos = float4(p.x * 2.0 - 1.0, 1.0 - p.y * 2.0, 0.0, 1.0);
  o.uv = p;
  return o;
}
