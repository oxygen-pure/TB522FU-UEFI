typedef unsigned int UINT; typedef unsigned long DWORD; typedef long HRESULT; typedef long LONG; typedef unsigned short WORD; typedef unsigned char BYTE;
typedef struct { DWORD Data1; WORD Data2; WORD Data3; BYTE Data4[8]; } GUID;
typedef void* HANDLE;
extern "C" __declspec(dllimport) HRESULT __stdcall D3D12CreateDevice(void* adapter, int minFeatureLevel, const GUID* riid, void** device);
extern "C" __declspec(dllimport) HANDLE __stdcall CreateFileW(const wchar_t*, DWORD, DWORD, void*, DWORD, DWORD, HANDLE);
extern "C" __declspec(dllimport) DWORD __stdcall WriteFile(HANDLE, const void*, DWORD, DWORD*, void*);
extern "C" __declspec(dllimport) int __stdcall CloseHandle(HANDLE);
extern "C" __declspec(dllimport) void __stdcall ExitProcess(UINT);
extern "C" void *memset(void *d, int c, unsigned long long n){char*a=(char*)d;while(n--)*a++=(char)c;return d;}
static HANDLE g_out;
static void out(const char*s){DWORD n=0,w=0;while(s[n])n++;WriteFile(g_out,s,n,&w,0);}
static void hex(const char*l,unsigned v){char b[64];int n=0,m=0;char t[16];while(*l)b[n++]=*l++;for(int i=7;i>=0;i--){unsigned d=(v>>(i*4))&15;b[n++]=(char)(d<10?'0'+d:'A'+d-10);}b[n++]='\r';b[n++]='\n';out(b);}
extern "C" void mainCRTStartup(void){
  g_out=CreateFileW(L"C:\\Windows\\Temp\\d3d12mini.txt",0x40000000,1,0,2,0x80,0);
  static const GUID iid={0x189819f1,0x1db6,0x4b57,{0xbe,0x54,0x18,0x21,0x33,0x9b,0x85,0xf7}};
  void* dev=0;
  HRESULT hr=D3D12CreateDevice(0,(int)0xc000,&iid,&dev);
  out("D3D12CreateDevice hr="); hex("",(unsigned)hr);
  if(hr>=0 && dev){ out("device ok\r\n"); void** vt=*(void***)dev; if(vt){ /* IUnknown::Release index 2 */ typedef unsigned long (__stdcall *Rel)(void*); Rel rel=(Rel)vt[2]; unsigned long r=rel(dev); out("release refs="); hex("",(unsigned)r); } }
  CloseHandle(g_out);
  ExitProcess(0);
}
