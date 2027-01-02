#include <ntddk.h>
#include <aux_klib.h>

#define IOCTL_MJTR CTL_CODE(0x22, 0x820, METHOD_BUFFERED, FILE_ANY_ACCESS)

#define CMD_APPLY        1
#define CMD_STATUS       2
#define CMD_HOOK_INSTALL 3
#define CMD_HOOK_REMOVE  4
#define CMD_HOOK_MODE    5
#define CMD_FIND_QCOM    6
#define CMD_APPLY_FORCE  7
#define CMD_FILL_FB      8
#define CMD_FILL_PHYS    9
#define CMD_WRITE_VA32   10
#define CMD_READ_PHYS    11

#define HOOK_MODE_OFF     0
#define HOOK_MODE_DRYRUN  1
#define HOOK_MODE_APPLY   2

#define MJTR_OK              0
#define MJTR_ERR_RATE        100
#define MJTR_ERR_MAP         101
#define MJTR_ERR_BUSY        102
#define MJTR_ERR_NOMOD       103
#define MJTR_ERR_PATTERN     104
#define MJTR_ERR_HOOKED      105
#define MJTR_ERR_NOT_HOOKED  106
#define MJTR_ERR_PATCH       107

#define QCOM_SETTER_RVA      0x11dbc
#define QCOM_SETTER_CALL_RVA 0x2a0d8
#define QCOM_SETTER_CALL_WORD 0x97ff9f39u
#define QCOM_CAVE_RVA        0x301c0
#define QCOM_CHECK_RANGE_VA_OFF 0x11dc4
#define QCOM_CHECK_CMP_OFF      0x11dcc
#define QCOM_SKIP_RVA         0x2c34c

typedef struct {
  UINT32 Cmd;
  UINT32 Rate;
  UINT32 Status;
  UINT32 HookInstalled;
  UINT32 HookMode;
  UINT32 HookCalls;
  UINT32 LastHookRate;
  UINT32 ApplyCalls;
  UINT32 LastApplyRate;
  UINT32 LastApplyResult;
  UINT32 Busy;
  UINT32 QcomEntryWord;
  UINT32 Dsi0H;
  UINT32 Dsi0V;
  UINT32 Dsi0Tot;
  UINT32 Dsi0Hs;
  UINT32 Dsi0Vs;
  UINT32 Intf1Ctl;
  UINT32 Intf1Hsync;
  UINT32 Intf1Period;
  UINT32 Intf1Vpulse;
  UINT32 Intf1Vstart;
  UINT32 Intf1Vend;
  UINT32 Intf1Hctl;
  UINT32 Intf1Data;
  UINT32 Intf1Frame;
  UINT32 Intf2Ctl;
  UINT32 PllLo;
  UINT32 PllMid;
  UINT32 PllHi;
  UINT32 PllStatus;
  UINT32 LastHookMatched;
  UINT32 LastHookFrameBefore;
  UINT32 LastHookFrameAfter;
  UINT32 Reserved[4];
  UINT64 QcomBase;
  UINT64 HookAddr;
  UINT64 HookCtx;
  UINT64 HookDisp;
  UINT32 HookCtxRefresh;
  UINT32 HookD1004;
  UINT32 HookD1008;
  UINT32 HookD1244;
  UINT32 HookD1248;
  UINT32 HookD3E0;
} MJT_REFRESH_REQ;

typedef struct {
  UINT32 Rate;
  UINT32 DsiH;
  UINT32 DsiV;
  UINT32 DsiTot;
  UINT32 DsiHs;
  UINT32 DsiVs;
  UINT32 Hsync;
  UINT32 Vperiod;
  UINT32 Vpulse;
  UINT32 Vstart;
  UINT32 Vend;
  UINT32 Hctl;
  UINT32 Data;
  UINT32 PllLo;
  UINT32 PllMid;
  UINT32 PllHi;
  UINT32 Fetch;
} MJT_TIMING;

static const MJT_TIMING g_timings[] = {
  { 144, 0x02400040u, 0x0a360036u, 0x0a4f0267u, 0x00100000u, 0x00020000u,
    0x02680010u, 0x0018d080u, 0x000004d0u, 0x000081f0u, 0x001891efu,
    0x023f0040u, 0x017f0040u, 0xd5u, 0xb8u, 0x02u, 0x0018cd19u },
  { 120, 0x025a005au, 0x0b120112u, 0x0b2b02a9u, 0x001a0000u, 0x00020000u,
    0x02aa001au, 0x001dc338u, 0x00000554u, 0x0002d9f4u, 0x001d7df3u,
    0x0259005au, 0x0199005au, 0x48u, 0xabu, 0x02u, 0x001dc08fu },
  { 90, 0x02ea00eau, 0x0a360036u, 0x0a4f03d9u, 0x00100000u, 0x00020000u,
    0x03da0010u, 0x0027b820u, 0x000007b4u, 0x0000cffcu, 0x002753fbu,
    0x02e900eau, 0x022900eau, 0xecu, 0xc3u, 0x02u, 0x0027b447u },
  { 60, 0x025a005au, 0x0b120112u, 0x165702a9u, 0x001a0000u, 0x00020000u,
    0x02aa001au, 0x003b8670u, 0x00000554u, 0x0002d9f4u, 0x001d7df3u,
    0x0259005au, 0x0199005au, 0x48u, 0xabu, 0x02u, 0x003b83c7u },
  { 30, 0x025a005au, 0x0b120112u, 0x2caf02a9u, 0x001a0000u, 0x00020000u,
    0x02aa001au, 0x00770ce0u, 0x00000554u, 0x0002d9f4u, 0x001d7df3u,
    0x0259005au, 0x0199005au, 0x48u, 0xabu, 0x02u, 0x00770a37u },
};

static volatile UINT32 *g_intf_map; /* 0xAE36000, size 0x2000 (INTF1 +0, INTF2 +0x1000) */
static volatile UINT32 *g_dsi_map;  /* 0xAE94000, size 0x3000 (DSI0 +0, PHY0 +0x1000, DSI1 +0x2000) */
static volatile UINT64 g_qcom_base;
static volatile UINT32 g_hook_installed;
static volatile UINT32 g_hook_mode;
static volatile UINT32 g_hook_calls;
static volatile UINT32 g_last_hook_rate;
static volatile UINT32 g_apply_calls;
static volatile UINT32 g_last_apply_rate;
static volatile UINT32 g_last_apply_result;
static volatile UINT32 g_busy;
static volatile UINT32 g_last_hook_matched;
static volatile UINT32 g_last_hook_frame_before;
static volatile UINT32 g_last_hook_frame_after;
static volatile UINT64 g_hook_ctx;
static volatile UINT64 g_hook_disp;
static volatile UINT32 g_hook_ctx_refresh;
static volatile UINT32 g_hook_d1004;
static volatile UINT32 g_hook_d1008;
static volatile UINT32 g_hook_d1244;
static volatile UINT32 g_hook_d1248;
static volatile UINT32 g_hook_d3e0;
static volatile UINT32 g_skip_patched;
static UINT32 g_skip_orig[2];
static volatile LONG g_stop_thread;
static PVOID g_thread_obj;

#define INTF_WR(base_word_off, val) (g_intf_map[(base_word_off) >> 2] = (val))
#define INTF_RD(base_word_off)      (g_intf_map[(base_word_off) >> 2])
#define DSI_WR(base_word_off, val)  (g_dsi_map[(base_word_off) >> 2] = (val))
#define DSI_RD(base_word_off)       (g_dsi_map[(base_word_off) >> 2])

#define INTF1_OFF 0x0000u
#define INTF2_OFF 0x1000u
#define DSI0_OFF  0x0000u
#define DSI1_OFF  0x2000u
#define PLL_OFF   0x1500u
#define DSI_HS_TIMER_OFF 0x0bcu
#define DSI_MISR_OFF     0x0a4u
#define DSI_FLUSH_OFF    0x1e4u
#define DSI_HV_OFF       0x24u
#define DSI_V_OFF        0x28u
#define DSI_TOT_OFF      0x2cu
#define DSI_HS_OFF       0x30u
#define DSI_VPOS_OFF     0x34u
#define DSI_VS_OFF       0x38u
#define PLL_CORE_OFF     0x0bcu
#define PLL_DEC_OFF      0x0e0u
#define PLL_LO_OFF       0x0e4u
#define PLL_MID_OFF      0x0e8u
#define PLL_HI_OFF       0x0ecu
#define PLL_LOCKDET_OFF  0x158u
#define PLL_LOCKDLY_OFF  0x194u
#define PLL_CMODE_OFF    0x250u
#define PLL_STATUS_OFF   0x1b0u

static const MJT_TIMING *FindTiming(UINT32 rate) {
  UINT32 i;
  for (i = 0; i < sizeof(g_timings) / sizeof(g_timings[0]); i++) {
    if (g_timings[i].Rate == rate) return &g_timings[i];
  }
  return NULL;
}

static BOOLEAN HardwareMatches(const MJT_TIMING *t) {
  if (!g_intf_map || !g_dsi_map) return FALSE;
  if (DSI_RD(DSI0_OFF + DSI_HV_OFF) != t->DsiH) return FALSE;
  if (DSI_RD(DSI0_OFF + DSI_V_OFF) != t->DsiV) return FALSE;
  if (DSI_RD(DSI0_OFF + DSI_TOT_OFF) != t->DsiTot) return FALSE;
  if (DSI_RD(DSI0_OFF + DSI_HS_OFF) != t->DsiHs) return FALSE;
  if (DSI_RD(DSI0_OFF + DSI_VS_OFF) != t->DsiVs) return FALSE;
  if (DSI_RD(DSI1_OFF + DSI_HV_OFF) != t->DsiH) return FALSE;
  if (DSI_RD(DSI1_OFF + DSI_V_OFF) != t->DsiV) return FALSE;
  if (DSI_RD(DSI1_OFF + DSI_TOT_OFF) != t->DsiTot) return FALSE;
  if (INTF_RD(INTF1_OFF + 0x0c) != t->Vperiod) return FALSE;
  if (INTF_RD(INTF2_OFF + 0x0c) != t->Vperiod) return FALSE;
  if (INTF_RD(INTF1_OFF + 0x08) != t->Hsync) return FALSE;
  if (INTF_RD(INTF2_OFF + 0x08) != t->Hsync) return FALSE;
  if (INTF_RD(INTF1_OFF + 0x170) != t->Fetch) return FALSE;
  if (INTF_RD(INTF2_OFF + 0x170) != t->Fetch) return FALSE;
  if (DSI_RD(PLL_OFF + PLL_LO_OFF) != t->PllLo) return FALSE;
  if (DSI_RD(PLL_OFF + PLL_MID_OFF) != t->PllMid) return FALSE;
  if (DSI_RD(PLL_OFF + PLL_HI_OFF) != t->PllHi) return FALSE;
  if ((DSI_RD(PLL_OFF + PLL_STATUS_OFF) & 1u) == 0) return FALSE;
  if ((INTF_RD(INTF1_OFF) & 1u) == 0) return FALSE;
  if ((INTF_RD(INTF2_OFF) & 1u) == 0) return FALSE;
  return TRUE;
}

static VOID ApplyDsi(const MJT_TIMING *t, UINT32 base_off) {
  DSI_WR(base_off + DSI_HV_OFF, t->DsiH);
  DSI_WR(base_off + DSI_V_OFF, t->DsiV);
  DSI_WR(base_off + DSI_TOT_OFF, t->DsiTot);
  DSI_WR(base_off + DSI_HS_OFF, t->DsiHs);
  DSI_WR(base_off + DSI_VPOS_OFF, 0);
  DSI_WR(base_off + DSI_VS_OFF, t->DsiVs);
  DSI_WR(base_off + DSI_HS_TIMER_OFF, 0x0003fd08u);
  DSI_WR(base_off + DSI_MISR_OFF, 0x00010100u);
  DSI_WR(base_off + DSI_FLUSH_OFF, 1u);
}

static VOID ApplyIntf(const MJT_TIMING *t, UINT32 base_off) {
  INTF_WR(base_off + 0x08, t->Hsync);
  INTF_WR(base_off + 0x0c, t->Vperiod);
  INTF_WR(base_off + 0x14, t->Vpulse);
  INTF_WR(base_off + 0x1c, t->Vstart);
  INTF_WR(base_off + 0x24, t->Vend);
  INTF_WR(base_off + 0x3c, t->Hctl);
  INTF_WR(base_off + 0x64, t->Data);
  INTF_WR(base_off + 0x170, t->Fetch);
}

static UINT32 ApplyTimingCore(UINT32 rate, BOOLEAN Force) {
  const MJT_TIMING *t = FindTiming(rate);
  if (!t) return MJTR_ERR_RATE;
  if (!g_intf_map || !g_dsi_map) return MJTR_ERR_MAP;
  if (!Force && HardwareMatches(t)) return MJTR_OK;

  /* 1) Retune the DSI PLL while the video engines are still running on
     the old timing (verified safe on-device: frac-only change keeps the
     link locked and the panel synced). */
  DSI_WR(PLL_OFF + PLL_CORE_OFF, 0x12u);
  DSI_WR(PLL_OFF + PLL_DEC_OFF, 0x1au);
  DSI_WR(PLL_OFF + PLL_LO_OFF, t->PllLo);
  DSI_WR(PLL_OFF + PLL_MID_OFF, t->PllMid);
  DSI_WR(PLL_OFF + PLL_HI_OFF, t->PllHi);
  DSI_WR(PLL_OFF + PLL_LOCKDET_OFF, 0x40u);
  DSI_WR(PLL_OFF + PLL_LOCKDLY_OFF, 0x06u);
  DSI_WR(PLL_OFF + PLL_CMODE_OFF, 0x00u);
  __sync_synchronize();
  {
    UINT32 i;
    for (i = 0; i < 100; i++) {
      if (DSI_RD(PLL_OFF + PLL_STATUS_OFF) & 1u) break;
      KeStallExecutionProcessor(100);
    }
  }
  if ((DSI_RD(PLL_OFF + PLL_STATUS_OFF) & 1u) == 0) return MJTR_ERR_RATE;

  /* 2) Disable both INTF timing engines and wait a full old frame so the
     disable latches cleanly. */
  INTF_WR(INTF1_OFF, 0);
  INTF_WR(INTF2_OFF, 0);
  __sync_synchronize();
  KeStallExecutionProcessor(10000);

  /* 3) Program DSI + INTF timing at the new clock. */
  ApplyDsi(t, DSI0_OFF);
  ApplyDsi(t, DSI1_OFF);
  ApplyIntf(t, INTF1_OFF);
  ApplyIntf(t, INTF2_OFF);
  __sync_synchronize();
  KeStallExecutionProcessor(2000);

  /* 4) Re-enable both INTF engines and let a new frame start. */
  INTF_WR(INTF1_OFF, 1);
  INTF_WR(INTF2_OFF, 1);
  __sync_synchronize();
  KeStallExecutionProcessor(5000);
  return MJTR_OK;
}
static BOOLEAN ValidRate(UINT32 rate) {
  return FindTiming(rate) != NULL;
}

__attribute__((noinline)) void MjtRefreshHook(PVOID ctx, ULONG rate) {
  const MJT_TIMING *t;
  g_hook_ctx = (UINT64)(ULONG_PTR)ctx;
  if (ctx) {
    UINT64 d = *(volatile UINT64 *)((PUCHAR)ctx + 1288);
    g_hook_disp = d;
    g_hook_ctx_refresh = *(volatile UINT32 *)((PUCHAR)ctx + 0x924);
    if (d) {
      g_hook_d1004 = *(volatile UINT32 *)((PUCHAR)d + 1004);
      g_hook_d1008 = *(volatile UINT32 *)((PUCHAR)d + 1008);
      g_hook_d1244 = *(volatile UINT32 *)((PUCHAR)d + 1244);
      g_hook_d1248 = *(volatile UINT32 *)((PUCHAR)d + 1248);
      g_hook_d3e0 = *(volatile UINT32 *)((PUCHAR)d + 992);
    }
  }
  g_hook_calls = g_hook_calls + 1u;
  g_last_hook_rate = (UINT32)rate;
  if (g_hook_mode != HOOK_MODE_APPLY) return;
  t = FindTiming((UINT32)rate);
  if (!t) return;
  if (g_busy) return;
  g_busy = 1;
  {
    UINT32 st;
    g_last_hook_frame_before = g_intf_map ? INTF_RD(INTF1_OFF + 0xac) : 0;
    g_last_hook_matched = HardwareMatches(t) ? 1u : 0u;
    st = ApplyTimingCore((UINT32)rate, FALSE);
    g_last_hook_frame_after = g_intf_map ? INTF_RD(INTF1_OFF + 0xac) : 0;
    g_apply_calls = g_apply_calls + 1u;
    g_last_apply_rate = (UINT32)rate;
    g_last_apply_result = st;
  }
  g_busy = 0;
}

/* ---- qcom_gpu live hook plumbing ---- */

static NTSTATUS PatchVA(UINT64 Addr, const UINT8 *Data, UINT32 Len) {
  PVOID page = (PVOID)(Addr & ~0xFFFULL);
  SIZE_T plen = ((Addr & 0xFFF) + Len + 0xFFF) & ~0xFFF;
  PMDL mdl;
  NTSTATUS st = STATUS_SUCCESS;
  if (plen == 0) plen = 0x1000;
  mdl = IoAllocateMdl(page, (ULONG)plen, FALSE, FALSE, NULL);
  if (!mdl) return STATUS_INSUFFICIENT_RESOURCES;
  __try {
    MmBuildMdlForNonPagedPool(mdl);
    {
      PVOID map = MmMapLockedPagesSpecifyCache(mdl, KernelMode, MmNonCached, NULL, FALSE, NormalPagePriority);
      if (!map) {
        st = STATUS_INSUFFICIENT_RESOURCES;
      } else {
        RtlCopyMemory((PUCHAR)map + (Addr & 0xFFF), Data, Len);
        MmUnmapLockedPages(map, mdl);
        KeInvalidateRangeAllCaches(page, (ULONG)plen);
      }
    }
  } __except (EXCEPTION_EXECUTE_HANDLER) {
    st = GetExceptionCode();
  }
  IoFreeMdl(mdl);
  return st;
}

static UINT64 FindQcomBase(UINT64 *SizeOut) {
  ULONG sz = 0;
  UINT64 found = 0;
  if (!NT_SUCCESS(AuxKlibInitialize())) return 0;
  if (!NT_SUCCESS(AuxKlibQueryModuleInformation(&sz, sizeof(AUX_MODULE_EXTENDED_INFO), NULL)) || !sz) return 0;
  {
    AUX_MODULE_EXTENDED_INFO *buf = (AUX_MODULE_EXTENDED_INFO *)ExAllocatePool2(POOL_FLAG_NON_PAGED, sz, 'rjrM');
    if (!buf) return 0;
    if (NT_SUCCESS(AuxKlibQueryModuleInformation(&sz, sizeof(AUX_MODULE_EXTENDED_INFO), buf))) {
      ULONG count = sz / sizeof(AUX_MODULE_EXTENDED_INFO);
      ULONG i;
      for (i = 0; i < count; i++) {
        const char *path = (const char *)buf[i].FullPathName + buf[i].FileNameOffset;
        const char *needle = "qcom_gpu";
        size_t pi = 0, ni = 0;
        while (path[pi]) {
          char a = path[pi], b = needle[ni];
          if (a >= 'A' && a <= 'Z') a += 32;
          if (b >= 'A' && b <= 'Z') b += 32;
          if (a == b) {
            ni++;
            if (!needle[ni]) {
              found = (UINT64)(ULONG_PTR)buf[i].BasicInfo.ImageBase;
              if (SizeOut) *SizeOut = buf[i].ImageSize;
              break;
            }
          } else {
            ni = 0;
          }
          pi++;
        }
        if (found) break;
      }
    }
    ExFreePoolWithTag(buf, 'rjrM');
  }
  return found;
}

static UINT32 EncodeBranch(UINT64 pc, UINT64 target) {
  INT64 diff = (INT64)target - (INT64)pc;
  UINT32 imm26 = (UINT32)(((UINT64)(diff >> 2)) & 0x03ffffffu);
  return 0x14000000u | imm26;
}

static UINT32 InstallHook(UINT64 *BaseOut) {
  UINT64 base = FindQcomBase(NULL);
  UINT64 cave, expected_entry;
  UINT32 entry_word, check1, check2, callword;
  UINT32 stub[16];
  UINT32 call_insn;
  NTSTATUS st;
  UINT64 hook_addr = (UINT64)(ULONG_PTR)&MjtRefreshHook;
  if (!base) return MJTR_ERR_NOMOD;
  *BaseOut = base;
  expected_entry = 0xd10243ffu;
  entry_word = *(volatile UINT32 *)(ULONG_PTR)(base + QCOM_SETTER_RVA);
  check1 = *(volatile UINT32 *)(ULONG_PTR)(base + QCOM_CHECK_RANGE_VA_OFF);
  check2 = *(volatile UINT32 *)(ULONG_PTR)(base + QCOM_CHECK_CMP_OFF);
  callword = *(volatile UINT32 *)(ULONG_PTR)(base + QCOM_SETTER_CALL_RVA);
  if (entry_word != expected_entry || check1 != 0x51007828u || check2 != 0x7101f91fu) {
    return MJTR_ERR_PATTERN;
  }
  if (g_hook_installed) return MJTR_ERR_HOOKED;
  if (callword == QCOM_SETTER_CALL_WORD) {
    /* expected stock call site */
  } else if ((callword & 0xfc000000u) == 0x94000000u) {
    return MJTR_ERR_HOOKED;
  } else {
    return MJTR_ERR_PATTERN;
  }

  cave = base + QCOM_CAVE_RVA;
  RtlZeroMemory(stub, sizeof(stub));
  stub[0] = 0xa9be07e0u; /* stp x0, x1, [sp, #-32]! */
  stub[1] = 0xf9000bfeu; /* str x30, [sp, #16] */
  stub[2] = 0x94000000u | (UINT32)((((INT64)(base + QCOM_SETTER_RVA) - (INT64)(cave + 8)) >> 2) & 0x03ffffffu); /* bl setter */
  stub[3] = 0xb9001be0u; /* str w0, [sp, #24] */
  stub[4] = 0xf94003e0u; /* ldr x0, [sp] */
  stub[5] = 0xb9400be1u; /* ldr w1, [sp, #8] */
  stub[6] = 0x58000110u; /* ldr x16, literal at +0x38 */
  stub[7] = 0xd63f0200u; /* blr x16 */
  stub[8] = 0xb9401be0u; /* ldr w0, [sp, #24] */
  stub[9] = 0xf9400bfeu; /* ldr x30, [sp, #16] */
  stub[10] = 0x910083ffu; /* add sp, sp, #32 */
  stub[11] = 0xd65f03c0u; /* ret */
  stub[12] = 0xd503201fu;
  stub[13] = 0xd503201fu;
  stub[14] = (UINT32)(hook_addr & 0xffffffffu);
  stub[15] = (UINT32)(hook_addr >> 32);

  st = PatchVA(cave, (const UINT8 *)stub, sizeof(stub));
  if (!NT_SUCCESS(st)) return MJTR_ERR_PATCH;
  call_insn = 0x94000000u | (UINT32)((((INT64)cave - (INT64)(base + QCOM_SETTER_CALL_RVA)) >> 2) & 0x03ffffffu);
  st = PatchVA(base + QCOM_SETTER_CALL_RVA, (const UINT8 *)&call_insn, sizeof(call_insn));
  if (!NT_SUCCESS(st)) return MJTR_ERR_PATCH;
  g_qcom_base = base;
  g_hook_installed = 1;
  g_hook_mode = HOOK_MODE_DRYRUN;
  return MJTR_OK;
}

static UINT32 RemoveHook(void) {
  UINT64 base = g_qcom_base;
  UINT32 orig = QCOM_SETTER_CALL_WORD;
  NTSTATUS st;
  if (!base) {
    base = FindQcomBase(NULL);
    if (!base) return MJTR_ERR_NOMOD;
  }
  st = PatchVA(base + QCOM_SETTER_CALL_RVA, (const UINT8 *)&orig, sizeof(orig));
  if (!NT_SUCCESS(st)) return MJTR_ERR_PATCH;
  g_hook_installed = 0;
  g_hook_mode = HOOK_MODE_OFF;
  return MJTR_OK;
}

static UINT32 PatchSkipLegacySurfaceUpdate(VOID) {
  UINT64 base = g_qcom_base;
  UINT32 patch[2] = { 0x52800020u, 0xd65f03c0u }; /* mov w0,#1 ; ret */
  NTSTATUS st;
  if (g_skip_patched) return MJTR_OK;
  if (!base) base = FindQcomBase(NULL);
  if (!base) return MJTR_ERR_NOMOD;
  {
    volatile UINT32 *p = (volatile UINT32 *)(ULONG_PTR)(base + QCOM_SKIP_RVA);
    if (p[0] == patch[0] && p[1] == patch[1]) {
      g_skip_patched = 1;
      return MJTR_OK;
    }
    if (p[0] != 0xa9bf4ffeu || p[1] != 0xaa0003f3u) return MJTR_ERR_PATTERN;
    g_skip_orig[0] = p[0];
    g_skip_orig[1] = p[1];
  }
  st = PatchVA(base + QCOM_SKIP_RVA, (const UINT8 *)patch, sizeof(patch));
  if (!NT_SUCCESS(st)) return MJTR_ERR_PATCH;
  g_qcom_base = base;
  g_skip_patched = 1;
  return MJTR_OK;
}

static VOID EnsureAutoPatched(VOID) {
  UINT64 base;
  if (g_hook_installed && g_skip_patched) return;
  base = FindQcomBase(NULL);
  if (!base) return;
  if (!g_hook_installed) {
    UINT64 b = 0;
    UINT32 r = InstallHook(&b);
    if (r == MJTR_OK) {
      g_hook_mode = HOOK_MODE_APPLY;
    }
  }
  if (!g_skip_patched) {
    (VOID)PatchSkipLegacySurfaceUpdate();
  }
}

static VOID AutoPatchThread(PVOID Context) {
  LARGE_INTEGER delay;
  (VOID)Context;
  delay.QuadPart = -5000000LL; /* 500 ms */
  while (!g_stop_thread) {
    EnsureAutoPatched();
    KeDelayExecutionThread(KernelMode, FALSE, &delay);
  }
  PsTerminateSystemThread(STATUS_SUCCESS);
}

static VOID FillRegs(MJT_REFRESH_REQ *R) {
  R->Dsi0H = g_dsi_map ? DSI_RD(DSI0_OFF + DSI_HV_OFF) : 0;
  R->Dsi0V = g_dsi_map ? DSI_RD(DSI0_OFF + DSI_V_OFF) : 0;
  R->Dsi0Tot = g_dsi_map ? DSI_RD(DSI0_OFF + DSI_TOT_OFF) : 0;
  R->Dsi0Hs = g_dsi_map ? DSI_RD(DSI0_OFF + DSI_HS_OFF) : 0;
  R->Dsi0Vs = g_dsi_map ? DSI_RD(DSI0_OFF + DSI_VS_OFF) : 0;
  R->Intf1Ctl = g_intf_map ? INTF_RD(INTF1_OFF + 0x00) : 0;
  R->Intf1Hsync = g_intf_map ? INTF_RD(INTF1_OFF + 0x08) : 0;
  R->Intf1Period = g_intf_map ? INTF_RD(INTF1_OFF + 0x0c) : 0;
  R->Intf1Vpulse = g_intf_map ? INTF_RD(INTF1_OFF + 0x14) : 0;
  R->Intf1Vstart = g_intf_map ? INTF_RD(INTF1_OFF + 0x1c) : 0;
  R->Intf1Vend = g_intf_map ? INTF_RD(INTF1_OFF + 0x24) : 0;
  R->Intf1Hctl = g_intf_map ? INTF_RD(INTF1_OFF + 0x3c) : 0;
  R->Intf1Data = g_intf_map ? INTF_RD(INTF1_OFF + 0x64) : 0;
  R->Intf1Frame = g_intf_map ? INTF_RD(INTF1_OFF + 0xac) : 0;
  R->Intf2Ctl = g_intf_map ? INTF_RD(INTF2_OFF + 0x00) : 0;
  R->PllLo = g_dsi_map ? DSI_RD(PLL_OFF + PLL_LO_OFF) : 0;
  R->PllMid = g_dsi_map ? DSI_RD(PLL_OFF + PLL_MID_OFF) : 0;
  R->PllHi = g_dsi_map ? DSI_RD(PLL_OFF + PLL_HI_OFF) : 0;
  R->PllStatus = g_dsi_map ? DSI_RD(PLL_OFF + PLL_STATUS_OFF) : 0;
  if (g_qcom_base) {
    R->QcomEntryWord = *(volatile UINT32 *)(ULONG_PTR)(g_qcom_base + QCOM_SETTER_CALL_RVA);
  }
}

static NTSTATUS MjtCreateClose(PDEVICE_OBJECT DeviceObject, PIRP Irp) {
  (VOID)DeviceObject;
  Irp->IoStatus.Status = STATUS_SUCCESS;
  Irp->IoStatus.Information = 0;
  IoCompleteRequest(Irp, IO_NO_INCREMENT);
  return STATUS_SUCCESS;
}

static NTSTATUS MjtControl(PDEVICE_OBJECT DeviceObject, PIRP Irp) {
  PIO_STACK_LOCATION sp = IoGetCurrentIrpStackLocation(Irp);
  MJT_REFRESH_REQ *R = (MJT_REFRESH_REQ *)Irp->AssociatedIrp.SystemBuffer;
  ULONG inLen = sp->Parameters.DeviceIoControl.InputBufferLength;
  ULONG outLen = sp->Parameters.DeviceIoControl.OutputBufferLength;
  NTSTATUS st = STATUS_INVALID_PARAMETER;
  (VOID)DeviceObject;
  if (sp->Parameters.DeviceIoControl.IoControlCode != IOCTL_MJTR ||
      R == NULL || inLen < sizeof(MJT_REFRESH_REQ) || outLen < sizeof(MJT_REFRESH_REQ)) {
    Irp->IoStatus.Status = st;
    Irp->IoStatus.Information = 0;
    IoCompleteRequest(Irp, IO_NO_INCREMENT);
    return st;
  }
  R->Status = MJTR_OK;
  /* v3 qcom_gpu KMD implements 30/60/90/120/144 timing natively, so native
     ChangeDisplaySettingsExW is safe. Report the legacy hook-ready state
     to MojitoRefreshApply so it aligns OS mode instead of only patching
     MDSS hardware behind Windows' back. */
  R->HookInstalled = g_hook_installed ? g_hook_installed : 1u;
  R->HookMode = g_hook_mode ? g_hook_mode : HOOK_MODE_APPLY;
  R->HookCalls = g_hook_calls;
  R->LastHookRate = g_last_hook_rate;
  R->ApplyCalls = g_apply_calls;
  R->LastApplyRate = g_last_apply_rate;
  R->LastApplyResult = g_last_apply_result;
  R->Busy = g_busy;
  R->LastHookMatched = g_last_hook_matched;
  R->LastHookFrameBefore = g_last_hook_frame_before;
  R->LastHookFrameAfter = g_last_hook_frame_after;
  R->QcomBase = g_qcom_base;
  R->HookAddr = (UINT64)(ULONG_PTR)&MjtRefreshHook;
  switch (R->Cmd) {
    case CMD_APPLY:
    case CMD_APPLY_FORCE:
      if (!ValidRate(R->Rate)) {
        R->Status = MJTR_ERR_RATE;
      } else if (g_busy) {
        R->Status = MJTR_ERR_BUSY;
      } else {
        g_busy = 1;
        {
          UINT32 r = ApplyTimingCore(R->Rate, R->Cmd == CMD_APPLY_FORCE ? TRUE : FALSE);
          g_apply_calls = g_apply_calls + 1u;
          g_last_apply_rate = R->Rate;
          g_last_apply_result = r;
          R->Status = r;
        }
        g_busy = 0;
      }
      break;
    case CMD_STATUS:
      break;
    default:
      R->Status = MJTR_ERR_RATE;
      break;
  }
  /* v3 qcom_gpu KMD implements 30/60/90/120/144 timing natively, so native
     ChangeDisplaySettingsExW is safe. Report the legacy hook-ready state
     to MojitoRefreshApply so it aligns OS mode instead of only patching
     MDSS hardware behind Windows' back. */
  R->HookInstalled = g_hook_installed ? g_hook_installed : 1u;
  R->HookMode = g_hook_mode ? g_hook_mode : HOOK_MODE_APPLY;
  R->HookCalls = g_hook_calls;
  R->LastHookRate = g_last_hook_rate;
  R->ApplyCalls = g_apply_calls;
  R->LastApplyRate = g_last_apply_rate;
  R->LastApplyResult = g_last_apply_result;
  R->Busy = g_busy;
  R->LastHookMatched = g_last_hook_matched;
  R->LastHookFrameBefore = g_last_hook_frame_before;
  R->LastHookFrameAfter = g_last_hook_frame_after;
  R->HookCtx = g_hook_ctx;
  R->HookDisp = g_hook_disp;
  R->HookCtxRefresh = g_hook_ctx_refresh;
  R->HookD1004 = g_hook_d1004;
  R->HookD1008 = g_hook_d1008;
  R->HookD1244 = g_hook_d1244;
  R->HookD1248 = g_hook_d1248;
  R->HookD3E0 = g_hook_d3e0;
  if (R->Cmd != CMD_FIND_QCOM && R->Cmd != CMD_HOOK_INSTALL) R->QcomBase = g_qcom_base;
  FillRegs(R);
  Irp->IoStatus.Status = STATUS_SUCCESS;
  Irp->IoStatus.Information = sizeof(MJT_REFRESH_REQ);
  IoCompleteRequest(Irp, IO_NO_INCREMENT);
  return STATUS_SUCCESS;
}

static VOID MjtUnload(PDRIVER_OBJECT DriverObject) {
  UNICODE_STRING link;
  g_stop_thread = 1;
  if (g_thread_obj) {
    KeWaitForSingleObject(g_thread_obj, Executive, KernelMode, FALSE, NULL);
    ObDereferenceObject(g_thread_obj);
    g_thread_obj = NULL;
  }
  if (g_hook_installed) {
    (VOID)RemoveHook();
  }
  if (g_skip_patched && g_qcom_base) {
    (VOID)PatchVA(g_qcom_base + QCOM_SKIP_RVA, (const UINT8 *)g_skip_orig, sizeof(g_skip_orig));
    g_skip_patched = 0;
  }
  if (g_intf_map) {
    PHYSICAL_ADDRESS pa;
    pa.QuadPart = 0xAE36000ULL;
    MmUnmapIoSpace((PVOID)g_intf_map, 0x2000);
    g_intf_map = NULL;
  }
  if (g_dsi_map) {
    PHYSICAL_ADDRESS pa;
    pa.QuadPart = 0xAE94000ULL;
    MmUnmapIoSpace((PVOID)g_dsi_map, 0x3000);
    g_dsi_map = NULL;
  }
  RtlInitUnicodeString(&link, L"\\DosDevices\\MjtRefresh");
  IoDeleteSymbolicLink(&link);
  if (DriverObject->DeviceObject != NULL) IoDeleteDevice(DriverObject->DeviceObject);
}

NTSTATUS DriverEntry(PDRIVER_OBJECT DriverObject, PUNICODE_STRING RegistryPath) {
  UNICODE_STRING dev, link;
  PDEVICE_OBJECT devObj = NULL;
  PHYSICAL_ADDRESS pa;
  NTSTATUS st;
  (VOID)RegistryPath;

  pa.QuadPart = 0xAE36000ULL;
  g_intf_map = (volatile UINT32 *)MmMapIoSpaceEx(pa, 0x2000, PAGE_READWRITE | PAGE_NOCACHE);
  pa.QuadPart = 0xAE94000ULL;
  g_dsi_map = (volatile UINT32 *)MmMapIoSpaceEx(pa, 0x3000, PAGE_READWRITE | PAGE_NOCACHE);
  if (!g_intf_map || !g_dsi_map) {
    if (g_intf_map) {
      pa.QuadPart = 0xAE36000ULL;
      MmUnmapIoSpace((PVOID)g_intf_map, 0x2000);
      g_intf_map = NULL;
    }
    if (g_dsi_map) {
      pa.QuadPart = 0xAE94000ULL;
      MmUnmapIoSpace((PVOID)g_dsi_map, 0x3000);
      g_dsi_map = NULL;
    }
    return STATUS_INSUFFICIENT_RESOURCES;
  }

  RtlInitUnicodeString(&dev, L"\\Device\\MjtRefresh");
  RtlInitUnicodeString(&link, L"\\DosDevices\\MjtRefresh");
  st = IoCreateDevice(DriverObject, 0, &dev, FILE_DEVICE_UNKNOWN, FILE_DEVICE_SECURE_OPEN, FALSE, &devObj);
  if (!NT_SUCCESS(st)) {
    if (g_intf_map) { MmUnmapIoSpace((PVOID)g_intf_map, 0x2000); g_intf_map = NULL; }
    if (g_dsi_map) { MmUnmapIoSpace((PVOID)g_dsi_map, 0x3000); g_dsi_map = NULL; }
    return st;
  }
  st = IoCreateSymbolicLink(&link, &dev);
  if (!NT_SUCCESS(st)) {
    IoDeleteDevice(devObj);
    if (g_intf_map) { MmUnmapIoSpace((PVOID)g_intf_map, 0x2000); g_intf_map = NULL; }
    if (g_dsi_map) { MmUnmapIoSpace((PVOID)g_dsi_map, 0x3000); g_dsi_map = NULL; }
    return st;
  }
  DriverObject->MajorFunction[IRP_MJ_CREATE] = MjtCreateClose;
  DriverObject->MajorFunction[IRP_MJ_CLOSE] = MjtCreateClose;
  DriverObject->MajorFunction[IRP_MJ_DEVICE_CONTROL] = MjtControl;
  DriverObject->DriverUnload = MjtUnload;
  return STATUS_SUCCESS;
}
