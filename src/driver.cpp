#include <ntifs.h>
#include <ntimage.h>
#include <ntstrsafe.h>
#include <windef.h>
#include "shared.h"

#pragma warning(disable: 4117)

#define TAG    'luzA'
#define RW_HDR FIELD_OFFSET(ZULA_READ_MEMORY, Data)

/* ntoskrnl exportlari: WDK basliklari bunlari bildirmiyor */
extern "C" NTSTATUS MmCopyVirtualMemory(PEPROCESS SourceProcess, PVOID SourceAddress,
    PEPROCESS TargetProcess, PVOID TargetAddress, SIZE_T BufferSize,
    KPROCESSOR_MODE PreviousMode, PSIZE_T ReturnSize);

extern "C" PPEB PsGetProcessPeb(PEPROCESS Process);

/* WOW64 (32-bit) hedef tespiti: WOW64 olmayan surecte NULL doner.
   WDK basliklari bildirmiyor; ntoskrnl export tablosunda mevcut. */
extern "C" PVOID NTAPI PsGetProcessWow64Process(PEPROCESS Process);

extern "C" NTSTATUS ZwProtectVirtualMemory(HANDLE ProcessHandle, PVOID* BaseAddress,
    PSIZE_T RegionSize, ULONG NewProtect, PULONG OldProtect);

extern "C" PIMAGE_NT_HEADERS RtlImageNtHeader(PVOID Base);

typedef struct _MY_LDR_ENTRY {
    LIST_ENTRY     InLoadOrderLinks;
    LIST_ENTRY     InMemoryOrderLinks;
    LIST_ENTRY     InInitializationOrderLinks;
    PVOID          DllBase;
    PVOID          EntryPoint;
    ULONG          SizeOfImage;
    UNICODE_STRING FullDllName;
    UNICODE_STRING BaseDllName;
} MY_LDR_ENTRY;

typedef struct _MY_PEB {
    BYTE    Reserved1[2];
    BYTE    BeingDebugged;
    BYTE    Reserved2[1];
    PVOID   Reserved3[2];
    PVOID   Ldr;
} MY_PEB;

typedef struct _MY_PEB_LDR {
    ULONG      Length;
    BOOLEAN    Initialized;
    PVOID      SsHandle;
    LIST_ENTRY InLoadOrderModuleList;
} MY_PEB_LDR;

/* ---- 32-bit (WOW64) PEB/LDR duzeni ----
   PEB32.Ldr +0x0C; PEB_LDR_DATA32.InLoadOrderModuleList +0x0C;
   LDR_DATA_TABLE_ENTRY32: DllBase +0x18, BaseDllName(UNICODE_STRING32) +0x2C */
typedef struct _MY_LDR_ENTRY32 {
    ULONG InLoadOrderLinks[2];              /* +0x00 Flink/Blink */
    ULONG InMemoryOrderLinks[2];            /* +0x08 */
    ULONG InInitializationOrderLinks[2];    /* +0x10 */
    ULONG DllBase;                          /* +0x18 */
    ULONG EntryPoint;                       /* +0x1C */
    ULONG SizeOfImage;                      /* +0x20 */
    USHORT FullDllNameLen;                  /* +0x24 */
    USHORT FullDllNameMax;                  /* +0x26 */
    ULONG FullDllNameBuf;                   /* +0x28 */
    USHORT BaseDllNameLen;                  /* +0x2C (UNICODE_STRING32 uzunlugu, bayt) */
    USHORT BaseDllNameMax;                  /* +0x2E */
    ULONG BaseDllNameBuf;                   /* +0x30 */
} MY_LDR_ENTRY32;

typedef struct _MY_PEB32 {
    UCHAR InheritedAddressSpace;            /* +0x00 */
    UCHAR ReadImageFileExecOptions;         /* +0x01 */
    UCHAR BeingDebugged;                    /* +0x02 */
    UCHAR BitField;                         /* +0x03 */
    ULONG Mutant;                           /* +0x04 */
    ULONG ImageBaseAddress;                 /* +0x08 */
    ULONG Ldr;                              /* +0x0C */
} MY_PEB32;

typedef struct _MY_PEB_LDR_DATA32 {
    ULONG Length;                           /* +0x00 */
    BOOLEAN Initialized;                    /* +0x04 */
    ULONG SsHandle;                         /* +0x08 */
    ULONG InLoadOrderModuleList[2];         /* +0x0C Flink/Blink (LIST_ENTRY32) */
} MY_PEB_LDR_DATA32;

typedef struct _DRV { PDEVICE_OBJECT Device; } DRV;

static DRV* g_drv = NULL;

extern "C" NTSTATUS NTAPI RtlCreateUserThread(HANDLE ProcessHandle, PSECURITY_DESCRIPTOR Sd,
    BOOLEAN CreateSuspended, ULONG StackZeroBits, SIZE_T StackReserve,
    SIZE_T StackCommit, PVOID Start, PVOID Parameter, PHANDLE Thread, PCLIENT_ID Cid);

/* kullanici modu erisim sabitleri kernel basliklarinda tanimli degil */
#ifndef PROCESS_CREATE_THREAD
#define PROCESS_CREATE_THREAD      0x0002
#define PROCESS_QUERY_INFORMATION  0x0400
#define PROCESS_VM_OPERATION       0x0008
#define PROCESS_VM_READ            0x0010
#define PROCESS_VM_WRITE           0x0020
#endif

/* ASCII buyuk/kucuk harf duyarsiz eslestirme (PEB adlari import adiyla ayni yazimda olmayabilir) */
static WCHAR wlwr(WCHAR c)
{
    return (c >= L'A' && c <= L'Z') ? (WCHAR)(c + 32) : c;
}

static BOOLEAN weq(const WCHAR* a, const WCHAR* b)
{
    while (*a && wlwr(*a) == wlwr(*b)) { a++; b++; }
    return *a == *b;
}

/* UNICODE_STRING32 tamponlari null-terminated olmak zorunda degil:
   uzunluk (bayt) ile sinirli karsilastirma */
static BOOLEAN weqn(const WCHAR* a, ULONG bytes, const WCHAR* b)
{
    ULONG n = bytes / sizeof(WCHAR), i;
    if (!a || !b) return FALSE;
    for (i = 0; i < n; i++) {
        if (!*b || wlwr(a[i]) != wlwr(*b)) return FALSE;
        b++;
    }
    return *b == 0;
}

static NTSTATUS rw_copy(PEPROCESS proc, BOOLEAN write, PVOID local, PVOID remote, SIZE_T size)
{
    SIZE_T done = 0;
    if (!size || size > 0x20000000) return STATUS_INVALID_PARAMETER;
    if (write)
        return MmCopyVirtualMemory(PsGetCurrentProcess(), local, proc, remote, size, KernelMode, &done);
    return MmCopyVirtualMemory(proc, remote, PsGetCurrentProcess(), local, size, KernelMode, &done);
}

/* PEB64 modul listesi (64-bit hedef) - caller bagli durumda olmali */
static PVOID mod_base64(const WCHAR* name)
{
    /* __try YOK: kdmapper ile pool'a map edilmis image'in .pdata'si
       inverted function table'de kayitli degildir, exception dispatch
       edilemez -> bugcheck. Bunun yerine MmIsAddressValid ile acik kontrol. */
    MY_PEB* peb = (MY_PEB*)PsGetProcessPeb(PsGetCurrentProcess());
    if (peb && MmIsAddressValid(peb)) {
        MY_PEB_LDR* ldr = (MY_PEB_LDR*)peb->Ldr;
        if (ldr && MmIsAddressValid(ldr)) {
            PLIST_ENTRY head = &ldr->InLoadOrderModuleList;
            for (PLIST_ENTRY e = ldr->InLoadOrderModuleList.Flink;
                 e && e != head && MmIsAddressValid(e); e = e->Flink) {
                MY_LDR_ENTRY* ent = CONTAINING_RECORD(e, MY_LDR_ENTRY, InLoadOrderLinks);
                if (!MmIsAddressValid(ent)) break;
                if (ent->BaseDllName.Buffer && MmIsAddressValid(ent->BaseDllName.Buffer) &&
                    weq(ent->BaseDllName.Buffer, name)) {
                    return ent->DllBase;
                }
            }
        }
    }
    return NULL;
}

/* Guvenli okuma: dogrudan isaretci cozme + MmIsAddressValid YOK.
   MmIsAddressValid user adreslerinde guvenilir degil (sayfa disa cikmissa
   FALSE doner) ve kdmapper image'inda __try exception dispatch edilemez ->
   bozuk adres bugcheck verir. MmCopyVirtualMemory ntoskrnl'nin kendi
   __try'i icinde calisir, bozuk adreste hata dondurur. */
static BOOLEAN uread(PEPROCESS proc, ULONGLONG addr, PVOID dst, SIZE_T n)
{
    SIZE_T done = 0;
    if (!addr || !n || addr > 0xFFFFFFFFULL) return FALSE;
    if (!NT_SUCCESS(MmCopyVirtualMemory(proc, (PVOID)(ULONG_PTR)addr,
                                        PsGetCurrentProcess(), dst, n,
                                        KernelMode, &done)))
        return FALSE;
    return done == n;
}

/* 32-bit gosterici gibi gorunup gorunmedigi (WOW64 user adresi) */
static BOOLEAN plausible32(ULONGLONG v)
{
    return v >= 0x10000ULL && v <= 0xFFFF0000ULL;
}

/* PEB32 modul listesi (WOW64 hedef) - caller bagli durumda olmali.
   PEB32 iki yorumla denenir:
     (a) wow = EWOW64PROCESS -> ilk 8 bayt Peb (PEB32 adresi)
     (b) wow = PEB32'nin kendisi (bazi surumler)
   why: 0=bulundu, 1=PsGetProcessWow64Process NULL, 2=wow okunamadi,
        3=PEB32 belirlenemedi, 4=Liste head okunamadi,
        5=liste bos, 6|(n<<16)=gezildi ama ad eslesmedi */
static PVOID mod_base32(PEPROCESS proc, const WCHAR* name, ULONG* why)
{
    PUCHAR wow = (PUCHAR)PsGetProcessWow64Process(PsGetCurrentProcess());
    PUCHAR peb = NULL;
    ULONG ldr32 = 0, head, e, guard = 0, seen = 0;

    if (why) *why = 1;
    if (!wow) return NULL;

    /* (a) EWOW64PROCESS.Peb */
    {
        ULONGLONG a = 0;
        ULONG l = 0;
        if (uread(proc, (ULONGLONG)(ULONG_PTR)wow, &a, sizeof(a)) && plausible32(a) &&
            uread(proc, a + 0x0C, &l, sizeof(l)) && plausible32(l)) {
            peb = (PUCHAR)(ULONG_PTR)a;
            ldr32 = l;
        }
    }
    /* (b) wow'un kendisi PEB32 */
    if (!peb) {
        ULONG l = 0;
        if (uread(proc, (ULONGLONG)(ULONG_PTR)wow + 0x0C, &l, sizeof(l)) && plausible32(l)) {
            peb = wow;
            ldr32 = l;
        }
    }
    if (!peb) { if (why) *why = 3; return NULL; }

    /* InLoadOrderModuleList head (PEB_LDR_DATA32 +0x0C) -> ilk Flink */
    head = ldr32 + 0x0C;
    if (!uread(proc, head, &e, sizeof(e))) { if (why) *why = 4; return NULL; }

    while (e && e != head && guard++ < 512) {
        MY_LDR_ENTRY32 ent;
        if (!uread(proc, e, &ent, sizeof(ent))) break;
        seen++;
        if (ent.DllBase && ent.BaseDllNameBuf && ent.BaseDllNameLen &&
            ent.BaseDllNameLen < 128) {
            WCHAR nm[64];
            ULONG nb = ent.BaseDllNameLen & ~1u;
            if (uread(proc, ent.BaseDllNameBuf, nm, nb)) {
                nm[nb / 2] = 0;
                if (weq(nm, name)) {
                    if (why) *why = 0;
                    return (PVOID)(ULONG_PTR)ent.DllBase;
                }
            }
        }
        if (!uread(proc, e, &e, sizeof(e))) break;   /* Flink */
    }
    /* 5 = liste bos, 6 = gezildi ama eslesmedi (adet ust 16 bitte) */
    if (why) *why = seen ? (6u | ((seen & 0xFFFFu) << 16)) : 5u;
    return NULL;
}

/* PEB32 listesindeki TUM modul adlarini topla (tanilama - il2cpp/unity izi).
   wow/PEB32 belirleme mod_base32 ile ayni; yalniz ad esleme yerine hepsi
   kopyalanir. donen: kopyalanan adet (0 = PEB32 belirlenemedi). */
static ULONG mod_list32(PEPROCESS proc, WCHAR out[][64], ULONG maxOut, ULONG* why)
{
    PUCHAR wow = (PUCHAR)PsGetProcessWow64Process(PsGetCurrentProcess());
    PUCHAR peb = NULL;
    ULONG ldr32 = 0, head, e, guard = 0, n = 0;

    if (why) *why = 1;
    if (!wow) return 0;

    /* (a) EWOW64PROCESS.Peb */
    {
        ULONGLONG a = 0;
        ULONG l = 0;
        if (uread(proc, (ULONGLONG)(ULONG_PTR)wow, &a, sizeof(a)) && plausible32(a) &&
            uread(proc, a + 0x0C, &l, sizeof(l)) && plausible32(l)) {
            peb = (PUCHAR)(ULONG_PTR)a;
            ldr32 = l;
        }
    }
    /* (b) wow'un kendisi PEB32 */
    if (!peb) {
        ULONG l = 0;
        if (uread(proc, (ULONGLONG)(ULONG_PTR)wow + 0x0C, &l, sizeof(l)) && plausible32(l)) {
            peb = wow;
            ldr32 = l;
        }
    }
    if (!peb) { if (why) *why = 3; return 0; }

    head = ldr32 + 0x0C;
    if (!uread(proc, head, &e, sizeof(e))) { if (why) *why = 4; return 0; }

    while (e && e != head && guard++ < 512 && n < maxOut) {
        MY_LDR_ENTRY32 ent;
        if (!uread(proc, e, &ent, sizeof(ent))) break;
        if (ent.BaseDllNameBuf && ent.BaseDllNameLen &&
            ent.BaseDllNameLen < 128) {
            WCHAR nm[64];
            ULONG nb = ent.BaseDllNameLen & ~1u;
            if (uread(proc, ent.BaseDllNameBuf, nm, nb)) {
                nm[nb / 2] = 0;
                for (ULONG i = 0; i < 64; i++) out[n][i] = nm[i];
                n++;
            }
        }
        if (!uread(proc, e, &e, sizeof(e))) break;   /* Flink */
    }
    if (why) *why = n ? 0 : 5;
    return n;
}

static PVOID mod_base(PEPROCESS proc, const WCHAR* name, ULONG* why)
{
    KAPC_STATE apc;
    PVOID base;

    KeStackAttachProcess(proc, &apc);
    if (PsGetProcessWow64Process(proc)) base = mod_base32(proc, name, why);
    else { base = mod_base64(name); if (why) *why = base ? 100u : 101u; }
    KeUnstackDetachProcess(&apc);
    return base;
}

static BOOLEAN ansi_eq(const char* a, const char* b)
{
    while (*a && *a == *b) { a++; b++; }
    return *a == *b;
}

static BOOLEAN wprefix(const WCHAR* s, const WCHAR* p)
{
    while (*p) { if (*s++ != *p++) return FALSE; }
    return TRUE;
}

/* Modul adini (import tanimi ya da forwarder parcasi) PEV tablosunda ara.
   API set contract'lari ucrtbase/kernelbase uzerinden cozulur. */
static PVOID name_mod(PEPROCESS proc, const char* name)
{
    WCHAR w[128];
    ULONG i, n = 0;

    /* kucuk harfe cevir */
    for (i = 0; name[i] && n < 126; i++) {
        char c = name[i];
        if (c >= 'A' && c <= 'Z') c = (char)(c + 32);
        w[n++] = (WCHAR)(UCHAR)c;
    }
    w[n] = 0;

    /* forwarder adlarinda ".dll" soneki olmayabilir */
    if (n < 4 || w[n - 4] != L'.' || w[n - 3] != L'd' || w[n - 2] != L'l' || w[n - 1] != L'l') {
        if (n < 123) {
            w[n++] = L'.'; w[n++] = L'd'; w[n++] = L'l'; w[n++] = L'l'; w[n] = 0;
        }
    }

    if (wprefix(w, L"api-ms-win-crt-"))  return mod_base(proc, L"ucrtbase.dll", NULL);
    if (wprefix(w, L"api-ms-win-core-rtlsupport-")) return mod_base(proc, L"ntdll.dll", NULL);
    if (wprefix(w, L"api-ms-win-core-")) return mod_base(proc, L"kernelbase.dll", NULL);
    return mod_base(proc, w, NULL);
}

/* Export tablosundan fonksiyon bul; forwarder'lari recursive cozer */
static PVOID find_export(PEPROCESS proc, PVOID base, const char* name, ULONG ord, ULONG depth)
{
    PIMAGE_NT_HEADERS nt;
    PIMAGE_DATA_DIRECTORY ed;
    PIMAGE_EXPORT_DIRECTORY exp;
    PULONG funcs, names;
    PUSHORT ords;
    ULONG i, rva = 0;

    if (!base || depth > 4) return NULL;

    /* RtlImageNtHeader PE32 gorselde de 64-bite tip dondurur; DataDirectory
       offseti PE32'de +96, PE32+'ta +112 -> magic ile dallan, 32-bit dalda
       her zaman PIMAGE_NT_HEADERS32 uzerinden oku. */
    {
        PUCHAR p = (PUCHAR)base;
        PIMAGE_DOS_HEADER dos;
        if (!MmIsAddressValid(p)) return NULL;
        dos = (PIMAGE_DOS_HEADER)p;
        if (dos->e_magic != IMAGE_DOS_SIGNATURE) return NULL;
        nt = (PIMAGE_NT_HEADERS)(p + dos->e_lfanew);
        if (!MmIsAddressValid(nt) || nt->Signature != IMAGE_NT_SIGNATURE) return NULL;
    }
    if (nt->OptionalHeader.Magic == IMAGE_NT_OPTIONAL_HDR32_MAGIC)
        ed = &((PIMAGE_NT_HEADERS32)nt)->OptionalHeader.DataDirectory[IMAGE_DIRECTORY_ENTRY_EXPORT];
    else
        ed = &nt->OptionalHeader.DataDirectory[IMAGE_DIRECTORY_ENTRY_EXPORT];
    if (!ed->Size) return NULL;

    exp = (PIMAGE_EXPORT_DIRECTORY)((PUCHAR)base + ed->VirtualAddress);
    funcs = (PULONG)((PUCHAR)base + exp->AddressOfFunctions);
    names = (PULONG)((PUCHAR)base + exp->AddressOfNames);
    ords  = (PUSHORT)((PUCHAR)base + exp->AddressOfNameOrdinals);

    if (name) {
        for (i = 0; i < exp->NumberOfNames; i++) {
            if (ansi_eq((const char*)((PUCHAR)base + names[i]), name)) {
                rva = funcs[ords[i]];
                break;
            }
        }
    } else if (ord >= exp->Base && (ord - exp->Base) < exp->NumberOfFunctions) {
        rva = funcs[ord - exp->Base];
    }
    if (!rva) return NULL;

    /* forwarder: "MOD.func" veya "MOD.#123" */
    if (rva >= ed->VirtualAddress && rva < ed->VirtualAddress + ed->Size) {
        const char* fwd = (const char*)((PUCHAR)base + rva);
        char modn[96];
        const char* dot = fwd;
        ULONG k = 0;
        PVOID fm;

        while (*dot && *dot != '.' && k < 95) modn[k++] = *dot++;
        if (*dot != '.') return NULL;
        modn[k] = 0;

        fm = name_mod(proc, modn);
        if (!fm) return NULL;

        if (dot[1] == '#') {
            ULONG o = 0;
            const char* p = dot + 2;
            while (*p >= '0' && *p <= '9' && o < 0x10000) o = o * 10 + (ULONG)(*p++ - '0');
            return find_export(proc, fm, NULL, o, depth + 1);
        }
        return find_export(proc, fm, dot + 1, 0, depth + 1);
    }

    return (PVOID)((PUCHAR)base + rva);
}

static NTSTATUS do_alloc(PEPROCESS proc, ULONGLONG size, ULONG prot, PULONGLONG out)
{
    KAPC_STATE apc;
    PVOID base = NULL;
    SIZE_T sz;
    NTSTATUS st;

    if (!size || size > 0x10000000) return STATUS_INVALID_PARAMETER;
    sz = (SIZE_T)size;

    KeStackAttachProcess(proc, &apc);

    if (PsGetProcessWow64Process(proc)) {
        /* WOW64 hedef: 32-bit isaretçiler 4 GB'i astirmamali (IAT/reloc
           truncate olur). Ilk bos bolgeyi dusuk adreslerde dene; DLL'in
           ImageBase'i (0x10000000) ilk tercih -> delta 0, reloc gerekmez. */
        static const ULONG hints[] = { 0x10000000, 0x08000000, 0x20000000,
                                       0x30000000, 0x40000000, 0x60000000 };
        ULONG h;
        st = STATUS_NO_MEMORY;
        for (h = 0; h < sizeof(hints) / sizeof(hints[0]) && !base; h++) {
            PVOID a = (PVOID)(ULONG_PTR)hints[h];
            SIZE_T s = sz;
            if (NT_SUCCESS(ZwAllocateVirtualMemory(ZwCurrentProcess(), &a, 0, &s,
                                                    MEM_COMMIT | MEM_RESERVE, prot))) {
                base = a;
                st = STATUS_SUCCESS;
            }
        }
        if (!base) {
            /* son sans: isaretci vermeden dene; 4 GB ustu cikarsa serbest birak */
            PVOID a = NULL;
            SIZE_T s = sz;
            st = ZwAllocateVirtualMemory(ZwCurrentProcess(), &a, 0, &s,
                                         MEM_COMMIT | MEM_RESERVE, prot);
            if (NT_SUCCESS(st)) {
                if ((ULONGLONG)(ULONG_PTR)a <= 0xFFFFFFFFULL - (ULONGLONG)sz) {
                    base = a;
                } else {
                    SIZE_T z = 0;
                    PVOID zp = a;
                    ZwFreeVirtualMemory(ZwCurrentProcess(), &zp, &z, MEM_RELEASE);
                    st = STATUS_NO_MEMORY;
                }
            }
        }
    } else {
        st = ZwAllocateVirtualMemory(ZwCurrentProcess(), &base, 0, &sz, MEM_COMMIT | MEM_RESERVE, prot);
    }

    KeUnstackDetachProcess(&apc);

    if (NT_SUCCESS(st)) *out = (ULONGLONG)(ULONG_PTR)base;
    return st;
}

/* LIST_ENTRY32 cikar (Flink->Blink = Blink, Blink->Flink = Flink) */
static void unlink32_node(ULONG node)
{
    ULONG fl = *(ULONG*)(ULONG_PTR)node;
    ULONG bl = *(ULONG*)(ULONG_PTR)(node + 4);
    if (!fl || !bl) return;
    if (!MmIsAddressValid((PVOID)(ULONG_PTR)fl) ||
        !MmIsAddressValid((PVOID)(ULONG_PTR)bl)) return;
    *(ULONG*)(ULONG_PTR)(fl + 4) = bl;
    *(ULONG*)(ULONG_PTR)bl = fl;
}

/* PEB32 listesinden cikar (WOW64 hedef) - caller bagli durumda olmali */
static void unlink32(PVOID image)
{
    PUCHAR wow = (PUCHAR)PsGetProcessWow64Process(PsGetCurrentProcess());
    PUCHAR peb, ldr;
    ULONG head, e, img, guard = 0;

    if (!wow || !MmIsAddressValid(wow)) return;
    peb = *(PUCHAR*)wow;
    if (!peb || !MmIsAddressValid(peb)) return;
    ldr = (PUCHAR)(ULONG_PTR)*(ULONG*)(peb + 0x0C);   /* PEB32.Ldr 4 bayt */
    if (!ldr || !MmIsAddressValid(ldr)) return;

    img = (ULONG)(ULONG_PTR)image;
    head = (ULONG)(ULONG_PTR)(ldr + 0x0C);
    e = *(ULONG*)(ldr + 0x0C);
    while (e && e != head && guard++ < 512 && MmIsAddressValid((PVOID)(ULONG_PTR)e)) {
        MY_LDR_ENTRY32* ent = (MY_LDR_ENTRY32*)(ULONG_PTR)e;
        if (ent->DllBase == img) {
            unlink32_node(e + 0x00);   /* InLoadOrder */
            unlink32_node(e + 0x08);   /* InMemoryOrder */
            unlink32_node(e + 0x10);   /* InInitializationOrder */
            return;
        }
        e = *(ULONG*)(ULONG_PTR)e;
    }
}

static void unlink(PVOID image)
{
    if (PsGetProcessWow64Process(PsGetCurrentProcess())) { unlink32(image); return; }

    MY_PEB* peb = (MY_PEB*)PsGetProcessPeb(PsGetCurrentProcess());
    if (!peb || !peb->Ldr) return;
    MY_PEB_LDR* ldr = (MY_PEB_LDR*)peb->Ldr;
    for (PLIST_ENTRY e = ldr->InLoadOrderModuleList.Flink;
         e != &ldr->InLoadOrderModuleList; e = e->Flink) {
        MY_LDR_ENTRY* ent = CONTAINING_RECORD(e, MY_LDR_ENTRY, InLoadOrderLinks);
        if (ent->DllBase == image) {
            RemoveEntryList(&ent->InLoadOrderLinks);
            RemoveEntryList(&ent->InMemoryOrderLinks);
            RemoveEntryList(&ent->InInitializationOrderLinks);
            return;
        }
    }
}

static NTSTATUS map_dll(ZULA_MANUAL_MAP* m)
{
    PEPROCESS proc = NULL;
    PVOID kbuf = NULL, base = NULL;
    SIZE_T size;
    NTSTATUS st;
    KAPC_STATE apc;
    PIMAGE_NT_HEADERS nt;
    PIMAGE_NT_HEADERS32 nt32;
    PIMAGE_SECTION_HEADER sec;
    ULONG i, nsec;
    BOOLEAN pe32 = FALSE;
    ULONG hdrSize = 0, entryRva = 0;
    ULONGLONG imageBase = 0;

    st = PsLookupProcessByProcessId(ULongToHandle(m->Pid), &proc);
    if (!NT_SUCCESS(st)) return st;

    kbuf = ExAllocatePoolWithTag(NonPagedPool, (SIZE_T)m->DataSize, TAG);
    if (!kbuf) { ObDereferenceObject(proc); return STATUS_INSUFFICIENT_RESOURCES; }

    st = STATUS_SUCCESS;
    /* __try YOK (kdmapper: exception dispatch edilemez).
       DataVa HEDEF process'in (Zula) adres uzayinda; MmIsAddressValid ise
       mevcut baglama bakar -> loader baglaminda hep FALSE verip
       STATUS_ACCESS_VIOLATION (Win32 998) donduruyordu. Kopya kaynagi
       hedef baglamindan MmCopyVirtualMemory ile alinir. */
    if (!m->DataVa || !m->DataSize || m->DataSize > 0x10000000) {
        st = STATUS_INVALID_PARAMETER;
    } else {
        SIZE_T done = 0;
        st = MmCopyVirtualMemory(proc, (PVOID)m->DataVa,
                                 PsGetCurrentProcess(), kbuf,
                                 (SIZE_T)m->DataSize, KernelMode, &done);
        if (NT_SUCCESS(st) && done != (SIZE_T)m->DataSize)
            st = STATUS_PARTIAL_COPY;
    }
    if (!NT_SUCCESS(st)) goto out;

    nt = RtlImageNtHeader(kbuf);
    if (!nt) { st = STATUS_INVALID_IMAGE_FORMAT; goto out; }

    /* mimari eslesmesi: WOW64 hedef <-> PE32, digeri <-> PE32+ */
    {
        USHORT magic = nt->OptionalHeader.Magic;
        if (magic == IMAGE_NT_OPTIONAL_HDR32_MAGIC) pe32 = TRUE;
        else if (magic == IMAGE_NT_OPTIONAL_HDR64_MAGIC) pe32 = FALSE;
        else { st = STATUS_INVALID_IMAGE_FORMAT; goto out; }
    }
    if (pe32 != (PsGetProcessWow64Process(proc) != NULL)) {
        st = STATUS_INVALID_IMAGE_FORMAT;   /* x86 DLL x64 surece, tersi olmaz */
        goto out;
    }

    /* SizeOfImage/SizeOfHeaders/AddressOfEntryPoint offsetleri ayni olsa da
       32-bit dalda her yerde PIMAGE_NT_HEADERS32 uzerinden okunur */
    nt32 = (PIMAGE_NT_HEADERS32)nt;
    if (pe32) {
        size      = nt32->OptionalHeader.SizeOfImage;
        hdrSize   = nt32->OptionalHeader.SizeOfHeaders;
        imageBase = nt32->OptionalHeader.ImageBase;
        entryRva  = nt32->OptionalHeader.AddressOfEntryPoint;
    } else {
        size      = nt->OptionalHeader.SizeOfImage;
        hdrSize   = nt->OptionalHeader.SizeOfHeaders;
        imageBase = nt->OptionalHeader.ImageBase;
        entryRva  = nt->OptionalHeader.AddressOfEntryPoint;
    }
    if (size < hdrSize || size > 0x10000000) { st = STATUS_INVALID_IMAGE_FORMAT; goto out; }

    st = do_alloc(proc, size, PAGE_EXECUTE_READWRITE, (PULONGLONG)&base);
    if (!NT_SUCCESS(st)) goto out;

    /* hedef process baglaminda kopya + relocate + import + TLS
       __try YOK (kdmapper: exception dispatch edilemez) - adreslerin
       tamami gecerli: kbuf NonPagedPool, base ZwAllocateVirtualMemory,
       nt kbuf uzerinde. */
    KeStackAttachProcess(proc, &apc);
    {
        RtlCopyMemory(base, kbuf, hdrSize);
        sec = IMAGE_FIRST_SECTION(nt);   /* SizeOfOptionalHeader kullanir, guvenli */
        nsec = nt->FileHeader.NumberOfSections;
        for (i = 0; i < nsec; i++) {
            if (!sec[i].SizeOfRawData) continue;
            if (sec[i].PointerToRawData + sec[i].SizeOfRawData > (ULONG)m->DataSize) continue;
            RtlCopyMemory((PUCHAR)base + sec[i].VirtualAddress,
                          (PUCHAR)kbuf + sec[i].PointerToRawData,
                          min(sec[i].SizeOfRawData, sec[i].Misc.VirtualSize));
        }

        /* relocations: PE32+ -> IMAGE_REL_BASED_DIR64, PE32 -> HIGHLOW(3) */
        {
            PIMAGE_DATA_DIRECTORY rd = pe32
                ? &nt32->OptionalHeader.DataDirectory[IMAGE_DIRECTORY_ENTRY_BASERELOC]
                : &nt->OptionalHeader.DataDirectory[IMAGE_DIRECTORY_ENTRY_BASERELOC];
            ULONGLONG delta = (ULONGLONG)(ULONG_PTR)base - imageBase;
            if (rd->Size && delta) {
                PIMAGE_BASE_RELOCATION rel = (PIMAGE_BASE_RELOCATION)((PUCHAR)base + rd->VirtualAddress);
                ULONG guard = 0;
                while (rel->SizeOfBlock && rel->VirtualAddress && guard++ < 4096) {
                    ULONG cnt = (rel->SizeOfBlock - sizeof(IMAGE_BASE_RELOCATION)) / sizeof(USHORT);
                    PUSHORT ent = (PUSHORT)(rel + 1);
                    for (i = 0; i < cnt; i++) {
                        USHORT t = (USHORT)(ent[i] >> 12);
                        if (t == IMAGE_REL_BASED_ABSOLUTE) continue;      /* dolgu kaydi */
                        if (t == IMAGE_REL_BASED_DIR64 && !pe32) {
                            PULONGLONG f = (PULONGLONG)((PUCHAR)base + rel->VirtualAddress + (ent[i] & 0xFFF));
                            *f += delta;
                        } else if (t == IMAGE_REL_BASED_HIGHLOW && pe32) {
                            PULONG f = (PULONG)((PUCHAR)base + rel->VirtualAddress + (ent[i] & 0xFFF));
                            *f += (ULONG)delta;
                        }
                    }
                    rel = (PIMAGE_BASE_RELOCATION)((PUCHAR)rel + rel->SizeOfBlock);
                }
            }
        }

        /* imports (forwarder + api-set cozumlemeli; PE32'de thunk 4 bayt,
           ordinal bayti 0x80000000) */
        {
            PIMAGE_DATA_DIRECTORY id = pe32
                ? &nt32->OptionalHeader.DataDirectory[IMAGE_DIRECTORY_ENTRY_IMPORT]
                : &nt->OptionalHeader.DataDirectory[IMAGE_DIRECTORY_ENTRY_IMPORT];
            if (id->Size) {
                PIMAGE_IMPORT_DESCRIPTOR d = (PIMAGE_IMPORT_DESCRIPTOR)((PUCHAR)base + id->VirtualAddress);
                for (; d->Name; d++) {
                    PVOID mod;

                    mod = name_mod(proc, (const char*)((PUCHAR)base + d->Name));
                    if (!mod) continue;

                    if (pe32) {
                        PIMAGE_THUNK_DATA32 oft = (PIMAGE_THUNK_DATA32)((PUCHAR)base +
                            (d->OriginalFirstThunk ? d->OriginalFirstThunk : d->FirstThunk));
                        PIMAGE_THUNK_DATA32 ft = (PIMAGE_THUNK_DATA32)((PUCHAR)base + d->FirstThunk);

                        for (; oft->u1.AddressOfData; oft++, ft++) {
                            PVOID fn;
                            if (IMAGE_SNAP_BY_ORDINAL32(oft->u1.Ordinal)) {
                                fn = find_export(proc, mod, NULL, (ULONG)IMAGE_ORDINAL32(oft->u1.Ordinal), 0);
                            } else {
                                PIMAGE_IMPORT_BY_NAME ibn = (PIMAGE_IMPORT_BY_NAME)((PUCHAR)base + oft->u1.AddressOfData);
                                fn = find_export(proc, mod, (const char*)ibn->Name, 0, 0);
                            }
                            if (fn) ft->u1.Function = (ULONG)(ULONG_PTR)fn;
                        }
                    } else {
                        PIMAGE_THUNK_DATA oft = (PIMAGE_THUNK_DATA)((PUCHAR)base +
                            (d->OriginalFirstThunk ? d->OriginalFirstThunk : d->FirstThunk));
                        PIMAGE_THUNK_DATA ft = (PIMAGE_THUNK_DATA)((PUCHAR)base + d->FirstThunk);

                        for (; oft->u1.AddressOfData; oft++, ft++) {
                            PVOID fn;
                            if (IMAGE_SNAP_BY_ORDINAL(oft->u1.Ordinal)) {
                                fn = find_export(proc, mod, NULL, (ULONG)IMAGE_ORDINAL(oft->u1.Ordinal), 0);
                            } else {
                                PIMAGE_IMPORT_BY_NAME ibn = (PIMAGE_IMPORT_BY_NAME)((PUCHAR)base + oft->u1.AddressOfData);
                                fn = find_export(proc, mod, (const char*)ibn->Name, 0, 0);
                            }
                            if (fn) ft->u1.Function = (ULONG_PTR)fn;
                        }
                    }
                }
            }
        }

        /* TLS: WOW64 (x86) hedefte callback'ler 32-bit koddur; kernel'den
           yanlis arguman/stack ile cagirmak yerine init DllMain'e birakilir
           (cheat.dll'de __declspec(thread) yok -> TLS dizini bos beklenir). */
        if (!pe32) {
            PIMAGE_DATA_DIRECTORY td = &nt->OptionalHeader.DataDirectory[IMAGE_DIRECTORY_ENTRY_TLS];
            if (td->Size) {
                PIMAGE_TLS_DIRECTORY tls = (PIMAGE_TLS_DIRECTORY)((PUCHAR)base + td->VirtualAddress);
                PULONGLONG cb = (PULONGLONG)tls->AddressOfCallBacks;
                if (cb) {
                    for (; *cb; cb++)
                        ((void(NTAPI*)(PVOID, ULONG, PVOID))*cb)(base, 1, NULL);
                }
            }
        }
    }
    KeUnstackDetachProcess(&apc);
    if (!NT_SUCCESS(st)) goto out;

    /* section bazli koruma */
    {
        sec = IMAGE_FIRST_SECTION(nt);
        for (i = 0; i < nt->FileHeader.NumberOfSections; i++) {
            ULONG ch = sec[i].Characteristics;
            ULONG prot = PAGE_READONLY;
            PVOID a;
            SIZE_T s;

            if (ch & IMAGE_SCN_MEM_EXECUTE)
                prot = (ch & IMAGE_SCN_MEM_WRITE) ? PAGE_EXECUTE_READWRITE : PAGE_EXECUTE_READ;
            else if (ch & IMAGE_SCN_MEM_WRITE)
                prot = PAGE_READWRITE;

            a = (PVOID)((PUCHAR)base + sec[i].VirtualAddress);
            s = sec[i].Misc.VirtualSize;

            KeStackAttachProcess(proc, &apc);
            ZwProtectVirtualMemory(ZwCurrentProcess(), &a, &s, prot, NULL);
            KeUnstackDetachProcess(&apc);
        }
    }

    /* PEB unlink + header silme */
    KeStackAttachProcess(proc, &apc);
    unlink(base);
    RtlZeroMemory(base, hdrSize);
    KeUnstackDetachProcess(&apc);

    KeInvalidateAllCaches();

    m->Base = (ULONGLONG)(ULONG_PTR)base;
    m->Entry = (ULONGLONG)(ULONG_PTR)base + entryRva;
    m->ImageSize = size;

out:
    if (kbuf) ExFreePoolWithTag(kbuf, TAG);
    ObDereferenceObject(proc);
    return st;
}

static NTSTATUS CC(PDEVICE_OBJECT dev, PIRP irp)
{
    PIO_STACK_LOCATION s = IoGetCurrentIrpStackLocation(irp);
    PVOID  buf    = irp->AssociatedIrp.SystemBuffer;
    ULONG  inLen  = s->Parameters.DeviceIoControl.InputBufferLength;
    ULONG  outLen = s->Parameters.DeviceIoControl.OutputBufferLength;
    ULONG  code   = s->Parameters.DeviceIoControl.IoControlCode;
    ULONG  out    = 0;
    NTSTATUS st   = STATUS_SUCCESS;
    PEPROCESS proc = NULL;

    UNREFERENCED_PARAMETER(dev);

    if (s->MajorFunction == IRP_MJ_CREATE || s->MajorFunction == IRP_MJ_CLOSE) goto done;
    if (s->MajorFunction != IRP_MJ_DEVICE_CONTROL) { st = STATUS_INVALID_DEVICE_REQUEST; goto done; }
    if (!buf) { st = STATUS_INVALID_PARAMETER; goto done; }

    switch (code) {

    case IOCTL_ZULA_VERIFY_VERSION: {
        ZULA_VERIFY* v;
        if (outLen < sizeof(ZULA_VERIFY)) { st = STATUS_BUFFER_TOO_SMALL; break; }
        v = (ZULA_VERIFY*)buf;
        v->Magic = ZULA_MAGIC;
        v->Version = ZULA_DRIVER_VERSION;
        out = sizeof(ZULA_VERIFY);
        break;
    }

    case IOCTL_ZULA_READ_MEMORY: {
        ZULA_READ_MEMORY* r;
        ULONG cap;
        ULONGLONG n;
        if (inLen < RW_HDR) { st = STATUS_BUFFER_TOO_SMALL; break; }
        r = (ZULA_READ_MEMORY*)buf;
        cap = outLen > RW_HDR ? outLen - RW_HDR : 0;
        n = min(r->Size, (ULONGLONG)cap);
        if (!n) { st = STATUS_BUFFER_TOO_SMALL; break; }
        st = PsLookupProcessByProcessId(ULongToHandle(r->Pid), &proc);
        if (!NT_SUCCESS(st)) break;
        st = rw_copy(proc, FALSE, r->Data, (PVOID)r->Address, (SIZE_T)n);
        ObDereferenceObject(proc);
        if (NT_SUCCESS(st)) out = RW_HDR + (ULONG)n;
        break;
    }

    case IOCTL_ZULA_WRITE_MEMORY: {
        ZULA_WRITE_MEMORY* w;
        if (inLen < RW_HDR) { st = STATUS_BUFFER_TOO_SMALL; break; }
        w = (ZULA_WRITE_MEMORY*)buf;
        if (inLen < RW_HDR + w->Size) { st = STATUS_BUFFER_TOO_SMALL; break; }
        st = PsLookupProcessByProcessId(ULongToHandle(w->Pid), &proc);
        if (!NT_SUCCESS(st)) break;
        st = rw_copy(proc, TRUE, w->Data, (PVOID)w->Address, (SIZE_T)w->Size);
        ObDereferenceObject(proc);
        break;
    }

    case IOCTL_ZULA_GET_MODULE: {
        ZULA_GET_MODULE* g;
        PIMAGE_NT_HEADERS nt;
        if (inLen < sizeof(ZULA_GET_MODULE) || outLen < sizeof(ZULA_GET_MODULE)) { st = STATUS_BUFFER_TOO_SMALL; break; }
        g = (ZULA_GET_MODULE*)buf;
        g->ModuleName[63] = 0;
        st = PsLookupProcessByProcessId(ULongToHandle(g->Pid), &proc);
        if (!NT_SUCCESS(st)) break;
        g->Base = (ULONGLONG)mod_base(proc, g->ModuleName, &g->Pad);
        if (g->Base) {
            /* NT header'i HEDEF baglaminda oku: 32-bit modul adresi (orn.
               0x76xxxxxx) loader baglaminda eslesmemistir - baglamsiz okuma
               kdmapper'da (__try yok) bugcheck verir. SizeOfImage offseti
               PE32/PE32+ aynidir (+56). */
            KAPC_STATE apc2;
            KeStackAttachProcess(proc, &apc2);
            nt = RtlImageNtHeader((PVOID)g->Base);
            g->Size = nt ? nt->OptionalHeader.SizeOfImage : 0;
            KeUnstackDetachProcess(&apc2);
        } else {
            g->Size = 0;
            /* STATUS_SUCCESS bilincli: hata durumunda I/O manager tamponu
               geri kopyalamayabilir; neden kodu (Pad) caller'a ulasmasin.
               Caller Base==0 gorunce "bulunamadi" diye yorumlar. */
        }
        /* Tampon HER ZAMAN geri doner: bulunamasa bile neden kodu (Pad)
           caller'a ulassin; caller Base==0 kontrolu yapar. */
        out = sizeof(ZULA_GET_MODULE);
        ObDereferenceObject(proc);
        break;
    }

    case IOCTL_ZULA_LIST_MODULES: {
        ZULA_LIST_MODULES* lm;
        if (inLen < sizeof(ZULA_LIST_MODULES) || outLen < sizeof(ZULA_LIST_MODULES)) { st = STATUS_BUFFER_TOO_SMALL; break; }
        lm = (ZULA_LIST_MODULES*)buf;
        RtlZeroMemory(lm->Names, sizeof(lm->Names));
        lm->Count = 0;
        st = PsLookupProcessByProcessId(ULongToHandle(lm->Pid), &proc);
        if (!NT_SUCCESS(st)) break;
        {
            KAPC_STATE apc3;
            ULONG why = 0, n;
            KeStackAttachProcess(proc, &apc3);
            if (PsGetProcessWow64Process(proc))
                n = mod_list32(proc, lm->Names, ZULA_MAX_LIST_MODS, &why);
            else n = 0;
            KeUnstackDetachProcess(&apc3);
            lm->Count = n;
            lm->Pad = why;
        }
        out = sizeof(ZULA_LIST_MODULES);
        ObDereferenceObject(proc);
        break;
    }

    case IOCTL_ZULA_ALLOC_MEMORY: {
        ZULA_ALLOC_MEMORY* a;
        if (inLen < sizeof(ZULA_ALLOC_MEMORY) || outLen < sizeof(ZULA_ALLOC_MEMORY)) { st = STATUS_BUFFER_TOO_SMALL; break; }
        a = (ZULA_ALLOC_MEMORY*)buf;
        st = PsLookupProcessByProcessId(ULongToHandle(a->Pid), &proc);
        if (!NT_SUCCESS(st)) break;
        st = do_alloc(proc, a->Size, a->Protection, &a->Address);
        ObDereferenceObject(proc);
        if (NT_SUCCESS(st)) out = sizeof(ZULA_ALLOC_MEMORY);
        break;
    }

    case IOCTL_ZULA_CREATE_THREAD: {
        ZULA_CREATE_THREAD* t;
        HANDLE h = NULL, hp = NULL;
        if (inLen < sizeof(ZULA_CREATE_THREAD)) { st = STATUS_BUFFER_TOO_SMALL; break; }
        t = (ZULA_CREATE_THREAD*)buf;
        st = PsLookupProcessByProcessId(ULongToHandle(t->Pid), &proc);
        if (!NT_SUCCESS(st)) break;
        /* RtlCreateUserThread prosesi HANDLE olarak bekler, PEPROCESS degil */
        st = ObOpenObjectByPointer(proc, OBJ_KERNEL_HANDLE, NULL,
                                   PROCESS_CREATE_THREAD | PROCESS_QUERY_INFORMATION |
                                   PROCESS_VM_OPERATION | PROCESS_VM_READ | PROCESS_VM_WRITE,
                                   *PsProcessType, KernelMode, &hp);
        if (NT_SUCCESS(st)) {
            st = RtlCreateUserThread(hp, NULL, (BOOLEAN)t->CreateSuspended, 0, 0, 0,
                                     (PVOID)t->Start, (PVOID)t->Parameter, &h, NULL);
            ZwClose(hp);
        }
        ObDereferenceObject(proc);
        if (NT_SUCCESS(st) && h) ZwClose(h);
        break;
    }

    case IOCTL_ZULA_MANUAL_MAP_DLL: {
        ZULA_MANUAL_MAP* m;
        if (inLen < sizeof(ZULA_MANUAL_MAP) || outLen < sizeof(ZULA_MANUAL_MAP)) { st = STATUS_BUFFER_TOO_SMALL; break; }
        m = (ZULA_MANUAL_MAP*)buf;
        st = map_dll(m);
        if (NT_SUCCESS(st)) out = sizeof(ZULA_MANUAL_MAP);
        break;
    }

    case IOCTL_ZULA_UNLOAD: {
        /* cihaz adini ve symlink'i birak; handle'lar kapatinca govde de gider.
           Eski image havuzda kalir (kernel'e zarari yok) - yalnizca gelistirme
           amaclidir, boylece kdmapper yeniden mapleyebilir.
           Donus: IoDeleteSymbolicLink'in NTSTATUS'u (caller loglar). */
        UNICODE_STRING lnk;
        RtlInitUnicodeString(&lnk, ZULA_SYMLINK_NAME);
        st = IoDeleteSymbolicLink(&lnk);
        if (g_drv && g_drv->Device) {
            IoDeleteDevice(g_drv->Device);
            g_drv->Device = NULL;
        }
        break;
    }

    default:
        st = STATUS_INVALID_DEVICE_REQUEST;
        break;
    }

done:
    irp->IoStatus.Status = st;
    irp->IoStatus.Information = out;
    IoCompleteRequest(irp, IO_NO_INCREMENT);
    return st;
}

static VOID unload(PDRIVER_OBJECT drv)
{
    UNICODE_STRING link;
    RtlInitUnicodeString(&link, ZULA_SYMLINK_NAME);
    IoDeleteSymbolicLink(&link);
    if (g_drv && g_drv->Device) IoDeleteDevice(g_drv->Device);
    if (g_drv) { ExFreePoolWithTag(g_drv, TAG); g_drv = NULL; }
    UNREFERENCED_PARAMETER(drv);
}

/* kdmapper manuel map: DriverEntry NULL DriverObject ile cagrilir
   (kdmapper README: "DriverObject and RegistryPath are NULL").
   IoCreateDevice DriverObject'u ObReferenceObject ile referanslar; o islem
   govdenin tam 0x30 oncesindeki OBJECT_HEADER.PointerCount uzerinde
   "lock xadd" yapar ve eski deger <= 0 ise BSOD 0x18 verir
   (nt!ObfReferenceObjectWithTag+0x60 -> jle KeBugCheckEx).
   Bu yuzden sahte govdenin onune elle bir OBJECT_HEADER duzeni koyulur.
   TypeIndex doldurulmaz: yalnizca ObGetObjectType/Security yollarinda
   okunur, IoCreateDevice o yolu kullanmaz; InfoMask=0 ise opsiyonel
   header (quota/security) aramasi da yapilmaz. */
typedef struct FAKE_OBJ_HEADER {
    LONG_PTR PointerCount;    /* +0x00  xadd hedefi, >0 olmali */
    LONG_PTR HandleCount;     /* +0x08 */
    void* Lock;               /* +0x10  _EX_PUSH_LOCK, 0 = acik */
    UCHAR TypeIndex;          /* +0x18 */
    UCHAR TraceFlags;         /* +0x19 */
    UCHAR InfoMask;           /* +0x1a  0 = opsiyonel bilgi yok */
    UCHAR Flags;              /* +0x1b  KernelObject = 0x02 */
    ULONG Reserved;           /* +0x1c */
    void* ObjectCreateInfo;   /* +0x20 */
    void* SecurityDescriptor; /* +0x28 */
    /* Body +0x30 -> DRIVER_OBJECT burada baslar */
} FAKE_OBJ_HEADER;

typedef struct FAKE_DRIVER {
    FAKE_OBJ_HEADER Header;
    DRIVER_OBJECT Driver;
} FAKE_DRIVER;

static_assert(sizeof(FAKE_OBJ_HEADER) == 0x30, "OBJECT_HEADER 0x30 olmali");
static_assert(FIELD_OFFSET(FAKE_DRIVER, Driver) == 0x30, "govde header+0x30");

static FAKE_DRIVER g_fakeDrv;
static DRIVER_EXTENSION g_fakeExt;

NTSTATUS DriverEntry(PDRIVER_OBJECT drv, PUNICODE_STRING reg)
{
    UNICODE_STRING dev, link;
    NTSTATUS st;
    ULONG i;

    UNREFERENCED_PARAMETER(reg);

    if (!drv) {
        RtlZeroMemory(&g_fakeDrv, sizeof(g_fakeDrv));
        RtlZeroMemory(&g_fakeExt, sizeof(g_fakeExt));
        /* ObfReferenceObject: eski PointerCount <= 0 ise bugcheck 0x18 */
        g_fakeDrv.Header.PointerCount = 0x1000;
        g_fakeDrv.Header.Flags = 0x02; /* KernelObject */
        g_fakeExt.DriverObject = &g_fakeDrv.Driver;
        g_fakeDrv.Driver.DriverExtension = &g_fakeExt;
        g_fakeDrv.Driver.Type = 4;    /* IO_TYPE_DRIVER */
        g_fakeDrv.Driver.Size = (CSHORT)sizeof(DRIVER_OBJECT);
        drv = &g_fakeDrv.Driver;
    }

    g_drv = (DRV*)ExAllocatePoolWithTag(NonPagedPool, sizeof(DRV), TAG);
    if (!g_drv) return STATUS_INSUFFICIENT_RESOURCES;
    RtlZeroMemory(g_drv, sizeof(DRV));

    RtlInitUnicodeString(&dev, ZULA_DEVICE_NAME);
    RtlInitUnicodeString(&link, ZULA_SYMLINK_NAME);

    st = IoCreateDevice(drv, 0, &dev, FILE_DEVICE_UNKNOWN, FILE_DEVICE_SECURE_OPEN, FALSE, &g_drv->Device);
    if (st == STATUS_OBJECT_NAME_COLLISION) {
        /* Bir onceki instance'in cihaz nesnesi kalmis (handle acikken
           IoDeleteDevice adi hemen serbest birakmaz). Bul, sil, tekrar dene. */
        PFILE_OBJECT fo = NULL;
        PDEVICE_OBJECT oldDev = NULL;
        if (NT_SUCCESS(IoGetDeviceObjectPointer(&dev, FILE_READ_ATTRIBUTES, &fo, &oldDev))) {
            IoDeleteDevice(oldDev);
            if (fo) ObDereferenceObject(fo);
            st = IoCreateDevice(drv, 0, &dev, FILE_DEVICE_UNKNOWN, FILE_DEVICE_SECURE_OPEN,
                                FALSE, &g_drv->Device);
        }
        if (!NT_SUCCESS(st)) { ExFreePoolWithTag(g_drv, TAG); g_drv = NULL;
                               return STATUS_OBJECT_NAME_COLLISION; }  /* 0xC0000035 */
    }
    if (!NT_SUCCESS(st)) { ExFreePoolWithTag(g_drv, TAG); g_drv = NULL; return st; }

    st = IoCreateSymbolicLink(&link, &dev);
    if (st == STATUS_OBJECT_NAME_COLLISION) {
        /* Onceki instance'in symlink'i kalmis olabilir (unload sirasinda
           silinemeyen orphan link). Sil ve tekrar dene. */
        IoDeleteSymbolicLink(&link);
        st = IoCreateSymbolicLink(&link, &dev);
    }
    if (!NT_SUCCESS(st)) {
        IoDeleteDevice(g_drv->Device);
        ExFreePoolWithTag(g_drv, TAG);
        g_drv = NULL;
        return STATUS_OBJECT_NAME_EXISTS;      /* 0xC000003A -> symlink tarafinda kaldi */
    }

    for (i = 0; i <= IRP_MJ_MAXIMUM_FUNCTION; i++) drv->MajorFunction[i] = CC;
    drv->DriverUnload = unload;
    g_drv->Device->Flags &= ~DO_DEVICE_INITIALIZING;

    return STATUS_SUCCESS;
}