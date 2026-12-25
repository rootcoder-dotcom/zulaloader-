/* zspy.exe - hedef oyunun PE import tablosunu okur.
   Amac: fare girdisinin hangi API'den geldigini KANITLAMAK
   (GetRawInputData / GetRawInputBuffer / GetCursorPos / dinput).
   Ayrica IAT slotunun yazilabilir olup olmadigini test eder.
   Kullanim: zspy.exe <pid> */
#include <Windows.h>
#include <TlHelp32.h>
#include <Psapi.h>
#include <cstdio>
#include <cstring>

static bool readmem(HANDLE h, void* addr, void* buf, SIZE_T n)
{
    SIZE_T got = 0;
    return ReadProcessMemory(h, addr, buf, n, &got) && got == n;
}

static const char* va(HANDLE h, BYTE* base, DWORD rva, char* out, SIZE_T cap)
{
    out[0] = 0;
    if (!rva) return out;
    if (!readmem(h, base + rva, out, cap - 1)) { strcpy_s(out, cap, "?"); return out; }
    out[cap - 1] = 0;
    return out;
}

struct Hit { unsigned idx; };

int wmain(int argc, wchar_t** argv)
{
    if (argc < 2) { printf("kullanim: zspy.exe <pid>\n"); return 1; }
    DWORD pid = (DWORD)wcstoul(argv[1], nullptr, 10);

    HANDLE hr = OpenProcess(PROCESS_QUERY_INFORMATION | PROCESS_VM_READ, FALSE, pid);
    printf("pid=%lu OpenProcess(read)=%p err=%lu\n", (unsigned long)pid, hr,
           (unsigned long)GetLastError());
    if (!hr) return 2;

    HANDLE hw = OpenProcess(PROCESS_VM_WRITE | PROCESS_VM_OPERATION |
                            PROCESS_CREATE_THREAD | PROCESS_QUERY_INFORMATION |
                            PROCESS_VM_READ, FALSE, pid);
    printf("OpenProcess(write+thread)=%p err=%lu\n", hw,
           (unsigned long)GetLastError());

    BOOL wow = FALSE;
    IsWow64Process(hr, &wow);
    printf("wow64(32bit)=%d\n", wow ? 1 : 0);

    HANDLE snap = CreateToolhelp32Snapshot(TH32CS_SNAPMODULE | TH32CS_SNAPMODULE32, pid);
    MODULEENTRY32W me; me.dwSize = sizeof(me);
    BYTE* base = nullptr;
    DWORD baseSize = 0;
    if (Module32FirstW(snap, &me)) {
        int n = 0;
        do {
            if (n < 60) wprintf(L"mod: %ls base=%p size=%lu\n", me.szModule, me.modBaseAddr, (unsigned long)me.modBaseSize);
            if (!base) { base = me.modBaseAddr; baseSize = me.modBaseSize; }
            n++;
        } while (Module32NextW(snap, &me));
        printf("modul sayisi=%d\n", n);
    }
    if (snap) CloseHandle(snap);
    if (!base) { printf("ana modul bulunamadi\n"); return 3; }

    wchar_t path[MAX_PATH] = L"?";
    GetModuleFileNameExW(hr, nullptr, path, MAX_PATH);
    wprintf(L"exe=%ls base=%p size=%lu\n", path, base, (unsigned long)baseSize);

    IMAGE_DOS_HEADER dos;
    if (!readmem(hr, base, &dos, sizeof(dos))) { printf("DOS okunamadi\n"); return 4; }
    IMAGE_NT_HEADERS64 nt;
    if (!readmem(hr, base + dos.e_lfanew, &nt, sizeof(nt))) { printf("NT okunamadi\n"); return 4; }
    const bool is64 = nt.FileHeader.Machine == IMAGE_FILE_MACHINE_AMD64;
    printf("machine=0x%04X (%s)\n", nt.FileHeader.Machine, is64 ? "x64" : "x86");

    DWORD impRva, impSize;
    if (is64) {
        impRva = nt.OptionalHeader.DataDirectory[IMAGE_DIRECTORY_ENTRY_IMPORT].VirtualAddress;
        impSize = nt.OptionalHeader.DataDirectory[IMAGE_DIRECTORY_ENTRY_IMPORT].Size;
    } else {
        IMAGE_NT_HEADERS32 n32;
        readmem(hr, base + dos.e_lfanew, &n32, sizeof(n32));
        impRva = n32.OptionalHeader.DataDirectory[IMAGE_DIRECTORY_ENTRY_IMPORT].VirtualAddress;
        impSize = n32.OptionalHeader.DataDirectory[IMAGE_DIRECTORY_ENTRY_IMPORT].Size;
    }
    printf("IMPORT rva=0x%X size=%u\n", impRva, impSize);

    const char* keys[] = { "RawInput", "CursorPos", "mouse_event", "MouseEvent",
                           "GetAsyncKeyState", "DirectInput", "dinput", "Mouse",
                           "mouse", "HID" };
    int hits = 0, user32n = 0;
    char name[256], dll[256];
    for (DWORD off = 0; off < impSize; off += sizeof(IMAGE_IMPORT_DESCRIPTOR)) {
        IMAGE_IMPORT_DESCRIPTOR d;
        if (!readmem(hr, base + impRva + off, &d, sizeof(d))) break;
        if (!d.Name) break;
        va(hr, base, d.Name, dll, sizeof(dll));
        const bool isU32 = _stricmp(dll, "user32.dll") == 0 || _stricmp(dll, "USER32.dll") == 0;
        DWORD thunkRva = d.OriginalFirstThunk ? d.OriginalFirstThunk : d.FirstThunk;
        for (unsigned i = 0; ; i++) {
            ULONGLONG val = 0;
            const SIZE_T tsz = is64 ? 8 : 4;
            if (!readmem(hr, base + thunkRva + i * tsz, &val, tsz)) break;
            if (!val) break;
            ULONGLONG flag = is64 ? IMAGE_ORDINAL_FLAG64 : IMAGE_ORDINAL_FLAG32;
            BYTE* slot = base + d.FirstThunk + i * tsz;
            if (isU32) user32n++;
            if (val & flag) continue;
            char imp[256];
            va(hr, base, (DWORD)(val & 0x7FFFFFFF) + 2, imp, sizeof(imp));
            for (const char* k : keys) {
                if (strstr(imp, k)) {
                    ULONGLONG cur = 0;
                    readmem(hr, slot, &cur, tsz);
                    printf("HIT %s!%s slot=%p cur=%p\n", dll, imp, slot, (void*)(uintptr_t)cur);
                    hits++;
                    break;
                }
            }
        }
    }
    printf("user32 import sayisi=%d, ilgili hit=%d\n", user32n, hits);

    if (hw) {
        /* IAT yazilabilirlik testi: ilk user32 import sayfasini RW yap */
        for (DWORD off = 0; off < impSize; off += sizeof(IMAGE_IMPORT_DESCRIPTOR)) {
            IMAGE_IMPORT_DESCRIPTOR d;
            if (!readmem(hr, base + impRva + off, &d, sizeof(d))) break;
            if (!d.Name) break;
            va(hr, base, d.Name, dll, sizeof(dll));
            if (_stricmp(dll, "user32.dll") != 0) continue;
            void* page = base + d.FirstThunk;
            DWORD oldp = 0;
            BOOL ok = VirtualProtectEx(hw, page, 16, PAGE_READWRITE, &oldp);
            printf("VirtualProtectEx(%p) RW=%d err=%lu old=0x%lX\n", page, ok ? 1 : 0,
                   (unsigned long)GetLastError(), (unsigned long)oldp);
            if (ok) VirtualProtectEx(hw, page, 16, oldp, &oldp);
            break;
        }
        CloseHandle(hw);
    }
    CloseHandle(hr);
    return 0;
}
