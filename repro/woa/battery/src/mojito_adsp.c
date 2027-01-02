/*
 * Windows-side ADSP PAS/PIL loader for mojito (SM8750).
 *
 * Replaces the UEFI PrepareBoot MojitoAdspInit() handoff.  Reads the stock
 * Lenovo 076 ADSP firmware from \SystemRoot\System32\drivers\mojito_adsp\,
 * authenticates adsp_dtb (PAS 0x24) and adsp (PAS 1) into the fixed SLPI
 * carveouts, copies the split bNN segments, and releases the remote processor.
 * Metadata pages are left allocated for TZ/XPU protection.
 */
#include <ntddk.h>
#include "mojito_adsp.h"

#define MJT_ADSP_DIR L"\\SystemRoot\\System32\\drivers\\mojito_adsp\\"
#define MJT_ADSP_FILE_MAX (1024u * 1024u)
#define MJT_ADSP_SEGMENT_MAX (16u * 1024u * 1024u)
#define MJT_ADSP_MAX_PHDRS 128u
#define MJT_ADSP_MAIN_PAS 1u
#define MJT_ADSP_DTB_PAS 0x24u
#define MJT_ADSP_MAIN_BASE 0x9EE00000ULL
#define MJT_ADSP_MAIN_SIZE 0x5600000ULL
#define MJT_ADSP_DTB_BASE 0x9ED80000ULL
#define MJT_ADSP_DTB_SIZE 0x80000ULL
#define MJT_ADSP_MAGIC 0x5344414Du /* 'MADS' */
#define MJT_ELF_PT_LOAD 1u
#define MJT_MDT_TYPE_MASK (7u << 24)
#define MJT_MDT_TYPE_HASH (2u << 24)
#define MJT_MDT_RELOCATABLE (1u << 27)
#define MJT_SCM_PAS_INIT_IMAGE 0x02000201u
#define MJT_SCM_PAS_MEM_SETUP 0x02000202u
#define MJT_SCM_PAS_AUTH_RESET 0x02000205u
#define MJT_SCM_PARAM_INIT 0x82u
#define MJT_SCM_PARAM_SETUP 0x03u
#define MJT_SCM_PARAM_AUTH 0x01u

#pragma pack(push, 1)
typedef struct {
    UCHAR  e_ident[16];
    USHORT e_type;
    USHORT e_machine;
    ULONG  e_version;
    ULONG  e_entry;
    ULONG  e_phoff;
    ULONG  e_shoff;
    ULONG  e_flags;
    USHORT e_ehsize;
    USHORT e_phentsize;
    USHORT e_phnum;
    USHORT e_shentsize;
    USHORT e_shnum;
    USHORT e_shstrndx;
} MJT_ELF32_EHDR;
typedef struct {
    ULONG p_type;
    ULONG p_offset;
    ULONG p_vaddr;
    ULONG p_paddr;
    ULONG p_filesz;
    ULONG p_memsz;
    ULONG p_flags;
    ULONG p_align;
} MJT_ELF32_PHDR;
#pragma pack(pop)

typedef struct {
    ULONG     FileBytes;
    ULONG     Segments;
    ULONG     LoadedFiles;
    ULONG     Relocatable;
    ULONGLONG MinAddr;
    ULONGLONG MaxAddr;
    ULONGLONG MemSize;
    ULONGLONG MetadataPhys;
    ULONGLONG SmcA0[3];
    ULONGLONG TzResult[3];
    LONG      SmcStatus[3];
    ULONG     Retries;
    ULONG     Reserved;
    ULONGLONG LastToken;
} MJT_ADSP_IMAGE_DIAG;

typedef struct {
    ULONG                 Magic;
    ULONG                 Version;
    ULONG                 Stage;
    ULONG                 PasId;
    LONG                  Status;
    ULONG                 Reserved;
    MJT_ADSP_IMAGE_DIAG   Dtb;
    MJT_ADSP_IMAGE_DIAG   Main;
} MJT_ADSP_DIAG;

extern VOID MojitoAdspSmc(ULONGLONG *registers);

static MJT_ADSP_DIAG gMojitoAdspDiag;

static VOID MojitoAdspDiagWrite(ULONG stage, LONG status) {
    gMojitoAdspDiag.Stage = stage;
    gMojitoAdspDiag.Status = status;
    RtlWriteRegistryValue(RTL_REGISTRY_SERVICES, L"mojito_batt\\Parameters",
                          L"AdspLoadDiag", REG_BINARY, &gMojitoAdspDiag, sizeof(gMojitoAdspDiag));
}

static VOID MojitoAdspPath(PWSTR out, ULONG chars, PCWSTR name) {
    static const WCHAR prefix[] = MJT_ADSP_DIR;
    ULONG i = 0;
    while (prefix[i] && i + 1 < chars) { out[i] = prefix[i]; ++i; }
    while (*name && i + 1 < chars) out[i++] = *name++;
    out[i] = 0;
}

static VOID MojitoAdspSegmentPath(PWSTR out, ULONG chars, PCWSTR stem, ULONG index) {
    WCHAR name[32];
    ULONG n = 0;
    while (*stem && n < 20) name[n++] = *stem++;
    name[n++] = L'.';
    name[n++] = L'b';
    name[n++] = (WCHAR)(L'0' + (index / 10) % 10);
    name[n++] = (WCHAR)(L'0' + index % 10);
    name[n] = 0;
    MojitoAdspPath(out, chars, name);
}


static VOID MojitoAdspWriteIo(PUCHAR dst, const UCHAR *src, ULONG len) {
    while (len && ((ULONG_PTR)dst & 3)) { WRITE_REGISTER_UCHAR(dst++, *src++); --len; }
    ULONG words = len / 4;
    if (words) {
        WRITE_REGISTER_BUFFER_ULONG((PULONG)dst, (PULONG)src, words);
        dst += words * 4; src += words * 4; len -= words * 4;
    }
    while (len--) WRITE_REGISTER_UCHAR(dst++, *src++);
}
static VOID MojitoAdspZeroIo(PUCHAR dst, ULONG len) {
    while (len && ((ULONG_PTR)dst & 3)) { WRITE_REGISTER_UCHAR(dst++, 0); --len; }
    ULONG words = len / 4;
    while (words--) { WRITE_REGISTER_ULONG((PULONG)dst, 0); dst += 4; }
    len &= 3;
    while (len--) WRITE_REGISTER_UCHAR(dst++, 0);
}

static NTSTATUS MojitoAdspRead(PCWSTR path, ULONG exactSize, ULONG maxSize,
                               PVOID *outBuffer, ULONG *outSize) {
    UNICODE_STRING us;
    OBJECT_ATTRIBUTES oa;
    IO_STATUS_BLOCK iosb;
    HANDLE file = NULL;
    FILE_STANDARD_INFORMATION info;
    PVOID buffer;
    ULONG size;
    NTSTATUS status;

    *outBuffer = NULL;
    *outSize = 0;
    RtlInitUnicodeString(&us, path);
    InitializeObjectAttributes(&oa, &us, OBJ_KERNEL_HANDLE | OBJ_CASE_INSENSITIVE, NULL, NULL);
    status = ZwCreateFile(&file, GENERIC_READ | SYNCHRONIZE, &oa, &iosb, NULL,
                          FILE_ATTRIBUTE_NORMAL, FILE_SHARE_READ, FILE_OPEN,
                          FILE_SYNCHRONOUS_IO_NONALERT, NULL, 0);
    if (!NT_SUCCESS(status)) return status;
    RtlZeroMemory(&info, sizeof(info));
    status = ZwQueryInformationFile(file, &iosb, &info, sizeof(info), FileStandardInformation);
    if (!NT_SUCCESS(status)) { ZwClose(file); return status; }
    if (info.EndOfFile.QuadPart == 0 || info.EndOfFile.QuadPart > maxSize ||
        (exactSize && info.EndOfFile.QuadPart != exactSize)) {
        ZwClose(file);
        return STATUS_FILE_CORRUPT_ERROR;
    }
    size = (ULONG)info.EndOfFile.QuadPart;
    buffer = ExAllocatePool2(POOL_FLAG_NON_PAGED, size, 'pdaM');
    if (!buffer) { ZwClose(file); return STATUS_INSUFFICIENT_RESOURCES; }
    RtlZeroMemory(&iosb, sizeof(iosb));
    status = ZwReadFile(file, NULL, NULL, NULL, &iosb, buffer, size, NULL, NULL);
    ZwClose(file);
    if (!NT_SUCCESS(status) || iosb.Information != size) {
        ExFreePoolWithTag(buffer, 'pdaM');
        return NT_SUCCESS(status) ? STATUS_FILE_CORRUPT_ERROR : status;
    }
    *outBuffer = buffer;
    *outSize = size;
    return STATUS_SUCCESS;
}

static NTSTATUS MojitoAdspScmCall(ULONG smcId, ULONG paramId, ULONGLONG p0, ULONGLONG p1,
                                  ULONGLONG p2, ULONGLONG p3, PULONGLONG tzResult,
                                  PULONGLONG rawA0, PULONG outRetries, PULONGLONG outToken) {
    ULONGLONG regs[8];
    ULONGLONG call = (ULONGLONG)(smcId | 0x40000000u);
    ULONGLONG token = 0;
    ULONG retry;
    for (retry = 0; retry < 1000000u; ++retry) {
        RtlZeroMemory(regs, sizeof(regs));
        regs[0] = call;
        regs[1] = paramId;
        regs[2] = p0;
        regs[3] = p1;
        regs[4] = p2;
        regs[5] = p3;
        regs[6] = token;
        MojitoAdspSmc(regs);
        if (rawA0) *rawA0 = regs[0];
        if (tzResult) *tzResult = regs[1];
        if ((LONGLONG)regs[0] > 0) {
            call = regs[0];
            token = regs[6];
            continue;
        }
        break;
    }
    if (outRetries) *outRetries = retry;
    if (outToken) *outToken = token;
    if (regs[0] != 0 || regs[1] != 0) return STATUS_DEVICE_DATA_ERROR;
    return STATUS_SUCCESS;
}

static NTSTATUS MojitoAdspLoadImage(PCWSTR stem, ULONG pasId, ULONGLONG carveoutBase,
                                    ULONGLONG carveoutSize, const UCHAR *mdt, ULONG mdtSize,
                                    MJT_ADSP_IMAGE_DIAG *diag) {
    const MJT_ELF32_EHDR *ehdr;
    const MJT_ELF32_PHDR *phdrs;
    ULONG headerSize, hashIndex = 0, hashSize = 0, hashOffset = 0, metadataSize, pages;
    ULONG loadable = 0, loaded = 0;
    BOOLEAN relocatable = FALSE;
    ULONGLONG minAddr = ~0ULL, maxAddr = 0, memSize = 0;
    PVOID metadata = NULL;
    PHYSICAL_ADDRESS metaPa, low, high, align;
    NTSTATUS status = STATUS_SUCCESS;

    diag->FileBytes = mdtSize;
    if (mdtSize < sizeof(MJT_ELF32_EHDR)) return STATUS_FILE_CORRUPT_ERROR;
    ehdr = (const MJT_ELF32_EHDR *)mdt;
    if (ehdr->e_ident[0] != 0x7f || ehdr->e_ident[1] != 'E' || ehdr->e_ident[2] != 'L' || ehdr->e_ident[3] != 'F' ||
        ehdr->e_ident[4] != 1 || ehdr->e_ident[5] != 1 || ehdr->e_phentsize != sizeof(MJT_ELF32_PHDR) ||
        ehdr->e_phnum < 2 || ehdr->e_phnum > MJT_ADSP_MAX_PHDRS ||
        (ULONGLONG)ehdr->e_phoff + (ULONGLONG)ehdr->e_phnum * sizeof(MJT_ELF32_PHDR) > mdtSize)
        return STATUS_FILE_CORRUPT_ERROR;
    phdrs = (const MJT_ELF32_PHDR *)((const UCHAR *)mdt + ehdr->e_phoff);
    if (phdrs[0].p_type == MJT_ELF_PT_LOAD) return STATUS_FILE_CORRUPT_ERROR;
    headerSize = phdrs[0].p_filesz;
    if (headerSize < sizeof(MJT_ELF32_EHDR) || headerSize > mdtSize) return STATUS_FILE_CORRUPT_ERROR;
    for (ULONG i = 1; i < ehdr->e_phnum; ++i) {
        if ((phdrs[i].p_flags & MJT_MDT_TYPE_MASK) == MJT_MDT_TYPE_HASH) { hashIndex = i; break; }
    }
    if (!hashIndex) return STATUS_FILE_CORRUPT_ERROR;
    hashSize = phdrs[hashIndex].p_filesz;
    if (!hashSize || hashSize > MJT_ADSP_FILE_MAX || headerSize + hashSize > MJT_ADSP_FILE_MAX)
        return STATUS_FILE_CORRUPT_ERROR;
    if ((ULONGLONG)phdrs[hashIndex].p_offset + hashSize <= mdtSize) {
        hashOffset = phdrs[hashIndex].p_offset;
    } else if (headerSize + hashSize == mdtSize) {
        hashOffset = headerSize;
    } else {
        WCHAR path[128];
        PVOID hashData = NULL;
        ULONG hashBytes = 0;
        MojitoAdspSegmentPath(path, ARRAYSIZE(path), stem, hashIndex);
        status = MojitoAdspRead(path, hashSize, MJT_ADSP_SEGMENT_MAX, &hashData, &hashBytes);
        if (!NT_SUCCESS(status)) return status;
        hashOffset = 0;
        /* Use a temporary metadata allocation directly from hashData below. */
        metadataSize = headerSize + hashSize;
        pages = (metadataSize + 4095u) / 4096u;
        low.QuadPart = 0; high.QuadPart = 0xFFFFFFFFULL; align.QuadPart = 0;
        metadata = MmAllocateContiguousMemorySpecifyCache((SIZE_T)pages * 4096u, low, high, align, MmNonCached);
        if (!metadata) { ExFreePoolWithTag(hashData, 'pdaM'); return STATUS_INSUFFICIENT_RESOURCES; }
        metaPa = MmGetPhysicalAddress(metadata);
        diag->MetadataPhys = metaPa.QuadPart;
        for (ULONG z = 0; z < pages * 4096u; ++z) WRITE_REGISTER_UCHAR((PUCHAR)metadata + z, 0);
        WRITE_REGISTER_BUFFER_UCHAR((PUCHAR)metadata, (PUCHAR)mdt, headerSize);
        WRITE_REGISTER_BUFFER_UCHAR((PUCHAR)metadata + headerSize, (PUCHAR)hashData, hashSize);
        ExFreePoolWithTag(hashData, 'pdaM');
        goto HaveMetadata;
    }
    metadataSize = headerSize + hashSize;
    pages = (metadataSize + 4095u) / 4096u;
    low.QuadPart = 0; high.QuadPart = 0xFFFFFFFFULL; align.QuadPart = 0;
    metadata = MmAllocateContiguousMemorySpecifyCache((SIZE_T)pages * 4096u, low, high, align, MmNonCached);
    if (!metadata) return STATUS_INSUFFICIENT_RESOURCES;
    metaPa = MmGetPhysicalAddress(metadata);
    diag->MetadataPhys = metaPa.QuadPart;
    for (ULONG z = 0; z < pages * 4096u; ++z) WRITE_REGISTER_UCHAR((PUCHAR)metadata + z, 0);
    WRITE_REGISTER_BUFFER_UCHAR((PUCHAR)metadata, (PUCHAR)mdt, headerSize);
    WRITE_REGISTER_BUFFER_UCHAR((PUCHAR)metadata + headerSize, (PUCHAR)mdt + hashOffset, hashSize);

HaveMetadata:
    for (ULONG i = 0; i < ehdr->e_phnum; ++i) {
        const MJT_ELF32_PHDR *p = &phdrs[i];
        if (p->p_type != MJT_ELF_PT_LOAD || (p->p_flags & MJT_MDT_TYPE_MASK) == MJT_MDT_TYPE_HASH || p->p_memsz == 0)
            continue;
        ++loadable;
        if (p->p_flags & MJT_MDT_RELOCATABLE) relocatable = TRUE;
        if ((ULONGLONG)p->p_paddr < minAddr) minAddr = p->p_paddr;
        ULONGLONG end = (ULONGLONG)p->p_paddr + p->p_memsz;
        end = (end + 4095ULL) & ~4095ULL;
        if (end > maxAddr) maxAddr = end;
    }
    if (!loadable || maxAddr <= minAddr) { status = STATUS_FILE_CORRUPT_ERROR; goto Done; }
    memSize = maxAddr - minAddr;
    if (memSize > carveoutSize) { status = STATUS_BUFFER_TOO_SMALL; goto Done; }
    diag->Segments = loadable;
    diag->Relocatable = relocatable ? 1u : 0u;
    diag->MinAddr = minAddr;
    diag->MaxAddr = maxAddr;
    diag->MemSize = memSize;
    KeMemoryBarrier();

    status = MojitoAdspScmCall(MJT_SCM_PAS_INIT_IMAGE, MJT_SCM_PARAM_INIT, pasId,
                               metaPa.QuadPart, 0, 0, &diag->TzResult[0], &diag->SmcA0[0], &diag->Retries, &diag->LastToken);
    diag->SmcStatus[0] = (LONG)status;
    if (!NT_SUCCESS(status)) goto Done;

    if (relocatable) {
        status = MojitoAdspScmCall(MJT_SCM_PAS_MEM_SETUP, MJT_SCM_PARAM_SETUP, pasId,
                                   carveoutBase, memSize, 0, &diag->TzResult[1], &diag->SmcA0[1], NULL, NULL);
        diag->SmcStatus[1] = (LONG)status;
        if (!NT_SUCCESS(status)) goto Done;
    }

    for (ULONG i = 0; i < ehdr->e_phnum; ++i) {
        const MJT_ELF32_PHDR *p = &phdrs[i];
        PVOID carveMap = NULL;
        ULONGLONG mapSize;
        if (p->p_type != MJT_ELF_PT_LOAD || (p->p_flags & MJT_MDT_TYPE_MASK) == MJT_MDT_TYPE_HASH || p->p_memsz == 0)
            continue;
        if (p->p_filesz > p->p_memsz) { status = STATUS_FILE_CORRUPT_ERROR; goto Done; }
        ULONGLONG offset = relocatable ? (ULONGLONG)p->p_paddr - minAddr : (ULONGLONG)p->p_paddr - carveoutBase;
        if (relocatable && (ULONGLONG)p->p_paddr < minAddr) { status = STATUS_FILE_CORRUPT_ERROR; goto Done; }
        if (!relocatable && (ULONGLONG)p->p_paddr < carveoutBase) { status = STATUS_FILE_CORRUPT_ERROR; goto Done; }
        if (offset + p->p_memsz > carveoutSize || offset + p->p_memsz > memSize) {
            status = STATUS_FILE_CORRUPT_ERROR;
            goto Done;
        }
        ULONGLONG segPhys = carveoutBase + offset;
        ULONGLONG pageOff = segPhys & 4095ULL;
        PHYSICAL_ADDRESS mapPa;
        mapPa.QuadPart = segPhys & ~4095ULL;
        mapSize = (pageOff + p->p_memsz + 4095ULL) & ~4095ULL;
        carveMap = MmMapIoSpaceEx(mapPa, (SIZE_T)mapSize, PAGE_READWRITE | PAGE_NOCACHE);
        if (!carveMap) { status = STATUS_INSUFFICIENT_RESOURCES; goto Done; }
        PUCHAR dst = (PUCHAR)carveMap + pageOff;
        if (p->p_filesz) {
            WCHAR path[128];
            PVOID segData = NULL;
            ULONG segBytes = 0;
            MojitoAdspSegmentPath(path, ARRAYSIZE(path), stem, i);
            status = MojitoAdspRead(path, p->p_filesz, MJT_ADSP_SEGMENT_MAX, &segData, &segBytes);
            if (!NT_SUCCESS(status)) { MmUnmapIoSpace(carveMap, (SIZE_T)mapSize); goto Done; }
            MojitoAdspWriteIo(dst, (const UCHAR *)segData, p->p_filesz);
            ExFreePoolWithTag(segData, 'pdaM');
            ++loaded;
        }
        if (p->p_memsz > p->p_filesz) MojitoAdspZeroIo(dst + p->p_filesz, p->p_memsz - p->p_filesz);
        MmUnmapIoSpace(carveMap, (SIZE_T)mapSize);
    }
    diag->LoadedFiles = loaded;
    KeMemoryBarrier();
    status = MojitoAdspScmCall(MJT_SCM_PAS_AUTH_RESET, MJT_SCM_PARAM_AUTH, pasId,
                               0, 0, 0, &diag->TzResult[2], &diag->SmcA0[2], &diag->Retries, &diag->LastToken);
    diag->SmcStatus[2] = (LONG)status;

Done:
    return status;
}

NTSTATUS MojitoAdspLoad(VOID) {
    PVOID mainData = NULL, dtbData = NULL;
    ULONG mainSize = 0, dtbSize = 0;
    WCHAR path[128];
    NTSTATUS status;
    ULONG cpu = KeGetCurrentProcessorNumber();
    KAFFINITY oldAffinity = KeSetSystemAffinityThreadEx((KAFFINITY)1ULL << (cpu & 63u));

    RtlZeroMemory(&gMojitoAdspDiag, sizeof(gMojitoAdspDiag));
    gMojitoAdspDiag.Reserved = cpu;
    gMojitoAdspDiag.Magic = MJT_ADSP_MAGIC;
    gMojitoAdspDiag.Version = 1;
    gMojitoAdspDiag.PasId = MJT_ADSP_MAIN_PAS;
    MojitoAdspDiagWrite(1, STATUS_SUCCESS);

    MojitoAdspPath(path, ARRAYSIZE(path), L"adsp_dtb.mdt");
    status = MojitoAdspRead(path, 0, MJT_ADSP_FILE_MAX, &dtbData, &dtbSize);
    if (NT_SUCCESS(status)) {
        MojitoAdspPath(path, ARRAYSIZE(path), L"adsp.mdt");
        status = MojitoAdspRead(path, 0, MJT_ADSP_FILE_MAX, &mainData, &mainSize);
    }
    if (!NT_SUCCESS(status)) { MojitoAdspDiagWrite(2, (LONG)status); goto Done; }
    MojitoAdspDiagWrite(3, STATUS_SUCCESS);

    status = MojitoAdspLoadImage(L"adsp_dtb", MJT_ADSP_DTB_PAS, MJT_ADSP_DTB_BASE,
                                 MJT_ADSP_DTB_SIZE, (const UCHAR *)dtbData, dtbSize,
                                 &gMojitoAdspDiag.Dtb);
    if (!NT_SUCCESS(status)) { MojitoAdspDiagWrite(4, (LONG)status); goto Done; }
    MojitoAdspDiagWrite(5, STATUS_SUCCESS);

    status = MojitoAdspLoadImage(L"adsp", MJT_ADSP_MAIN_PAS, MJT_ADSP_MAIN_BASE,
                                 MJT_ADSP_MAIN_SIZE, (const UCHAR *)mainData, mainSize,
                                 &gMojitoAdspDiag.Main);
    if (!NT_SUCCESS(status)) { MojitoAdspDiagWrite(6, (LONG)status); goto Done; }
    MojitoAdspDiagWrite(7, STATUS_SUCCESS);

Done:
    if (mainData) ExFreePoolWithTag(mainData, 'pdaM');
    if (dtbData) ExFreePoolWithTag(dtbData, 'pdaM');
    KeRevertToUserAffinityThreadEx(oldAffinity);
    return status;
}
