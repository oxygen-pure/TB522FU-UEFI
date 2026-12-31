#include <windows.h>
#include <d3d11.h>
#include <d3dcompiler.h>


extern "C" void *memcpy(void *d, const void *s, unsigned long long n) { char *a=(char*)d; const char *b=(const char*)s; while(n--) *a++=*b++; return d; }
extern "C" void *memset(void *d, int c, unsigned long long n) { char *a=(char*)d; while(n--) *a++=(char)c; return d; }
extern "C" void __stdcall ExitProcess(unsigned int);

static void out(const char *s);
static void outnum(const char *label, unsigned long long v);

static const char g_hlsl[] =
"struct VSOut { float4 pos : SV_POSITION; };\n"
"VSOut VSMain(uint id : SV_VertexID) {\n"
"  float2 p = float2((id << 1) & 2, id & 2);\n"
"  VSOut o; o.pos = float4(p * float2(2.0, -2.0) + float2(-1.0, 1.0), 0.0, 1.0); return o;\n"
"}\n"
"float4 PSMain(VSOut i) : SV_Target {\n"
"  float2 uv = i.pos.xy / float2(1920.0, 1080.0);\n"
"  float3 a = float3(uv, 0.5);\n"
"  for (int k = 0; k < 256; k++) {\n"
"    a = frac(a * 1.017 + float3(0.11, 0.07, 0.13)) * 0.98 + 0.01;\n"
"    a = float3(sin(a.x * 6.2831853), cos(a.y * 6.2831853), sin(a.z * 4.0)) * 0.5 + 0.5;\n"
"  }\n"
"  return float4(a, 1.0);\n"
"}\n";

int main() {
  ID3D11Device *dev = 0; ID3D11DeviceContext *ctx = 0; D3D_FEATURE_LEVEL fl = D3D_FEATURE_LEVEL_11_0;
  HRESULT hr = D3D11CreateDevice(0, D3D_DRIVER_TYPE_HARDWARE, 0, 0, 0, 0, D3D11_SDK_VERSION, &dev, &fl, &ctx);
  out("D3D11CreateDevice hr="); outnum("", (unsigned long long)(unsigned int)hr);
  if (FAILED(hr) || !dev || !ctx) return 1;
  out("feature_level="); outnum("", (unsigned long long)fl);

  ID3DBlob *vsb = 0, *psb = 0, *err = 0;
  hr = D3DCompile(g_hlsl, sizeof(g_hlsl)-1, "bench", 0, 0, "VSMain", "vs_5_0", D3DCOMPILE_OPTIMIZATION_LEVEL3, 0, &vsb, &err);
  out("vs_compile hr="); outnum("", (unsigned long long)(unsigned int)hr);
  if (FAILED(hr)) return 2;
  hr = D3DCompile(g_hlsl, sizeof(g_hlsl)-1, "bench", 0, 0, "PSMain", "ps_5_0", D3DCOMPILE_OPTIMIZATION_LEVEL3, 0, &psb, &err);
  out("ps_compile hr="); outnum("", (unsigned long long)(unsigned int)hr);
  if (FAILED(hr)) return 3;
  ID3D11VertexShader *vs = 0; ID3D11PixelShader *ps = 0;
  hr = dev->CreateVertexShader(vsb->GetBufferPointer(), vsb->GetBufferSize(), 0, &vs);
  if (FAILED(hr)) return 4;
  hr = dev->CreatePixelShader(psb->GetBufferPointer(), psb->GetBufferSize(), 0, &ps);
  if (FAILED(hr)) return 5;

  D3D11_TEXTURE2D_DESC td; ZeroMemory(&td, sizeof(td));
  td.Width = 1920; td.Height = 1080; td.MipLevels = 1; td.ArraySize = 1;
  td.Format = DXGI_FORMAT_R8G8B8A8_UNORM; td.SampleDesc.Count = 1;
  td.Usage = D3D11_USAGE_DEFAULT; td.BindFlags = D3D11_BIND_RENDER_TARGET;
  ID3D11Texture2D *rt = 0;
  hr = dev->CreateTexture2D(&td, 0, &rt);
  if (FAILED(hr)) return 6;
  ID3D11RenderTargetView *rtv = 0;
  hr = dev->CreateRenderTargetView(rt, 0, &rtv);
  if (FAILED(hr)) return 7;
  D3D11_QUERY_DESC qd = { D3D11_QUERY_EVENT, 0 };
  ID3D11Query *q = 0;
  hr = dev->CreateQuery(&qd, &q);
  if (FAILED(hr)) return 8;

  D3D11_VIEWPORT vp = { 0.f, 0.f, 1920.f, 1080.f, 0.f, 1.f };
  ctx->RSSetViewports(1, &vp);
  ctx->OMSetRenderTargets(1, &rtv, 0);
  ctx->VSSetShader(vs, 0, 0);
  ctx->PSSetShader(ps, 0, 0);
  ctx->IASetPrimitiveTopology(D3D11_PRIMITIVE_TOPOLOGY_TRIANGLELIST);
  float clear[4] = { 0, 0, 0, 1 };
  LARGE_INTEGER freq, t0, t1; QueryPerformanceFrequency(&freq);
  for (int i = 0; i < 4; i++) { ctx->ClearRenderTargetView(rtv, clear); ctx->Draw(3, 0); ctx->End(q); while (ctx->GetData(q, 0, 0, 0) != S_OK) Sleep(0); }
  const int N = 400;
  QueryPerformanceCounter(&t0);
  for (int i = 0; i < N; i++) {
    ctx->ClearRenderTargetView(rtv, clear);
    ctx->Draw(3, 0);
    ctx->End(q);
    while (ctx->GetData(q, 0, 0, 0) != S_OK) Sleep(0);
  }
  QueryPerformanceCounter(&t1);
  unsigned long long us_per_frame = ((unsigned long long)(t1.QuadPart - t0.QuadPart) * 1000000ULL) / (unsigned long long)freq.QuadPart / (unsigned long long)N;
  out("us_per_frame="); outnum("", us_per_frame);
  if (us_per_frame) outnum("fps_x100=", 100000000ULL / us_per_frame);
  {
    D3D11_TEXTURE2D_DESC sd; ZeroMemory(&sd, sizeof(sd));
    sd.Width = 1920; sd.Height = 1080; sd.MipLevels = 1; sd.ArraySize = 1;
    sd.Format = DXGI_FORMAT_R8G8B8A8_UNORM; sd.SampleDesc.Count = 1;
    sd.Usage = D3D11_USAGE_STAGING; sd.CPUAccessFlags = D3D11_CPU_ACCESS_READ;
    ID3D11Texture2D *st = 0; hr = dev->CreateTexture2D(&sd, 0, &st);
    out("staging_hr="); outnum("", (unsigned long long)(unsigned int)hr);
    if (SUCCEEDED(hr)) {
      ctx->CopyResource(st, rt);
      D3D11_MAPPED_SUBRESOURCE m;
      hr = ctx->Map(st, 0, D3D11_MAP_READ, 0, &m);
      out("map_hr="); outnum("", (unsigned long long)(unsigned int)hr);
      if (SUCCEEDED(hr)) {
        unsigned char *px = (unsigned char *)m.pData;
        outnum("px0=", (unsigned long long)px[0] | ((unsigned long long)px[1] << 8) | ((unsigned long long)px[2] << 16) | ((unsigned long long)px[3] << 24));
        outnum("px_center=", (unsigned long long)px[m.RowPitch*540+960*4]);
        ctx->Unmap(st, 0);
      }
      st->Release();
    }
  }
  if (q) q->Release(); if (rtv) rtv->Release(); if (rt) rt->Release();
  if (vs) vs->Release(); if (ps) ps->Release(); if (vsb) vsb->Release(); if (psb) psb->Release(); if (err) err->Release();
  ctx->Release(); dev->Release();
  return 0;
}

static HANDLE g_out;
static void out(const char *s) {
  if (g_out == INVALID_HANDLE_VALUE) return;
  DWORD n = 0, w = 0; while (s[n]) n++;
  WriteFile(g_out, s, n, &w, 0);
}
static void outnum(const char *label, unsigned long long v) {
  char buf[128]; int n = 0, m = 0; char t[32];
  while (label && *label) buf[n++] = *label++;
  if (!v) buf[n++] = '0';
  else { while (v) { t[m++] = (char)('0' + (v % 10)); v /= 10; } while (m) buf[n++] = t[--m]; }
  buf[n++] = '\r'; buf[n++] = '\n'; buf[n] = 0;
  out(buf);
}
extern "C" void mainCRTStartup(void) {
  g_out = CreateFileW(L"C:\\Windows\\Temp\\gpubench.txt", GENERIC_WRITE, FILE_SHARE_READ, 0, CREATE_ALWAYS, FILE_ATTRIBUTE_NORMAL, 0);
  int rc = main();
  if (g_out != INVALID_HANDLE_VALUE) CloseHandle(g_out);
  ExitProcess((unsigned int)rc);
}
