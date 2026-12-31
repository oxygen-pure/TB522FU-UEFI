typedef unsigned int UINT; typedef unsigned long DWORD; typedef long HRESULT; typedef void* HANDLE; typedef void* HMODULE; typedef int VkResult; typedef void* VkInstance; typedef unsigned int uint32_t;
extern "C" __declspec(dllimport) HMODULE __stdcall LoadLibraryW(const wchar_t*);
extern "C" __declspec(dllimport) void* __stdcall GetProcAddress(HMODULE, const char*);
extern "C" __declspec(dllimport) HANDLE __stdcall CreateFileW(const wchar_t*, DWORD, DWORD, void*, DWORD, DWORD, HANDLE);
extern "C" __declspec(dllimport) DWORD __stdcall WriteFile(HANDLE, const void*, DWORD, DWORD*, void*);
extern "C" __declspec(dllimport) int __stdcall CloseHandle(HANDLE);
extern "C" __declspec(dllimport) void __stdcall ExitProcess(UINT);
extern "C" void *memset(void *d, int c, unsigned long long n){char*a=(char*)d;while(n--)*a++=(char)c;return d;}
struct VkApplicationInfo{int sType;const void*pNext;const char*pApp;uint32_t appVer;const char*pEng;uint32_t engVer;uint32_t apiVer;};
struct VkInstanceCreateInfo{int sType;const void*pNext;uint32_t flags;const VkApplicationInfo*pAppInfo;uint32_t layerCount;const char*const*ppLayers;uint32_t extCount;const char*const*ppExts;};
static HANDLE g_out;
static void out(const char*s){DWORD n=0,w=0;while(s[n])n++;WriteFile(g_out,s,n,&w,0);}
static void hex(const char*l,unsigned v){char b[64];int n=0;while(*l)b[n++]=*l++;for(int i=7;i>=0;i--){unsigned d=(v>>(i*4))&15;b[n++]=(char)(d<10?'0'+d:'A'+d-10);}b[n++]='\r';b[n++]='\n';out(b);}
extern "C" void mainCRTStartup(void){
 g_out=CreateFileW(L"C:\\Windows\\Temp\\vkmini.txt",0x40000000,1,0,2,0x80,0);
 HMODULE m=LoadLibraryW(L"C:\\Windows\\System32\\vulkan-1.dll");
 out("vulkan-1.dll load="); hex("",(unsigned)(m!=0));
 if(m){
  typedef VkResult (__stdcall *PFN_Create)(const VkInstanceCreateInfo*,const void*,VkInstance*);
  typedef VkResult (__stdcall *PFN_Enum)(VkInstance,uint32_t*,void**);
  typedef void (__stdcall *PFN_Destroy)(VkInstance,const void*);
  PFN_Create cr=(PFN_Create)GetProcAddress(m,"vkCreateInstance");
  PFN_Enum en=(PFN_Enum)GetProcAddress(m,"vkEnumeratePhysicalDevices");
  PFN_Destroy de=(PFN_Destroy)GetProcAddress(m,"vkDestroyInstance");
  out("vkCreateInstance ptr="); hex("",(unsigned)(cr!=0));
  if(cr){
   VkApplicationInfo ai={0,0,"probe",1,"probe",1,0x00401000u};
   VkInstanceCreateInfo ci={1,0,0,&ai,0,0,0,0};
   VkInstance inst=0; VkResult r=cr(&ci,0,&inst);
   out("vkCreateInstance rc="); hex("",(unsigned)r);
   if(r>=0 && inst && en){
    uint32_t cnt=0; r=en(inst,&cnt,0);
    out("enumerate rc="); hex("",(unsigned)r); out("device count="); hex("",cnt);
    if(de) de(inst,0);
   }
  }
 }
 CloseHandle(g_out); ExitProcess(0);
}
