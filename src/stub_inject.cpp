/* ============================================================
   stub_inject.cpp - x86 manual-map enjektoru
   shinput_stub.dll'i zula.exe surecine haritalar.
   Oyun klasorunde HIC dosya birakmaz; PEB modul listesine
   girmez (elle map'lenmis modul loader callback'ine girmez).

   Kullanim:
     stub_inject.exe [dll_yolu] [pid]
       dll_yolu yoksa: exe ile ayni klasor\shinput_stub.dll
       pid yoksa    : zula.exe 300 saniye beklenir, bulunur
                      bulunmaz hemen enjekte edilir

   Surec: dosya -> yerlesim (reloc) -> import cozumu (hedefte
   modul yoksa hedefe LoadLibrary ile acilir) -> tek WriteProcessMemory
   -> uzak shellcode DllMain(base, ATTACH, 0) cagirir.

   Derleme: vcvars32 -> build\shinput\stub_inject.exe
   Cikis kodu: 0 = DllMain TRUE dondu
   ============================================================ */
#define WIN32_LEAN_AND_MEAN
#include <windows.h>
#include <tlhelp32.h>
#include <cstdio>
#include <cstdarg>
#include <cstring>
#include <string>
#include <vector>

/* ---------- log: stdout + C:\zula\shinput.log ---------- */
static void flog(const char* fmt, ...)
{
    char buf[512];
    va_list ap;
    va_start(ap, fmt);
    int n = vsnprintf(buf, sizeof(buf), fmt, ap);
    va_end(ap);
    if (n < 0) return;
    printf("%s", buf);
    fflush(stdout);
    FILE* f = fopen("C:\\zula\\shinput.log", "a");
    if (f) {
        SYSTEMTIME t;
        GetLocalTime(&t);
        fprintf(f, "[%02d:%02d:%02d] [ij] %s",
                t.wHour, t.wMinute, t.wSecond, buf);
        fclose(f);
    }
}

/* ---------- hedef surec modul listesi ---------- */
struct ModInfo { std::string name; DWORD_PTR base; };

static bool snapshot_modules(DWORD pid, std::vector<ModInfo>& out)
{
    out.clear();
    HANDLE snap = CreateToolhelp32Snapshot(
        TH32CS_SNAPMODULE | TH32CS_SNAPMODULE32, pid);
    if (snap == INVALID_HANDLE_VALUE) {
        flog("[ij] modul listesi alinamadi err=%lu\n", GetLastError());
        return false;
    }
    MODULEENTRY32 me;
    me.dwSize = sizeof(me);
    if (Module32First(snap, &me)) {
        do {
            ModInfo m;
            m.name = me.szModule;
            m.base = (DWORD_PTR)me.modBaseAddr;
            out.push_back(m);
        } while (Module32Next(snap, &me));
    }
    CloseHandle(snap);
    return !out.empty();
}

static DWORD_PTR find_module(const std::vector<ModInfo>& v, const char* n)
{
    for (size_t i = 0; i < v.size(); i++)
        if (_stricmp(v[i].name.c_str(), n) == 0) return v[i].base;
    return 0;
}

/* ---------- hedefe LoadLibrary cagrisi (uzak thread) ---------- */
static DWORD_PTR remote_loadlibrary(HANDLE hp, DWORD_PTR targetK32,
                                    const char* dllName)
{
    HMODULE localK32 = GetModuleHandleA("kernel32.dll");
    FARPROC localLL = GetProcAddress(localK32, "LoadLibraryA");
    if (!localK32 || !localLL) return 0;

    /* API set gibi adlarda hedef snapshot'ta gorunmeyebilir;
       LoadLibrary halleder. adres = hedefKernel32 + RVA */
    DWORD_PTR targetLL = targetK32 +
        ((DWORD_PTR)localLL - (DWORD_PTR)localK32);

    size_t len = strlen(dllName) + 1;
    LPVOID remoteStr = VirtualAllocEx(hp, NULL, len,
        MEM_COMMIT | MEM_RESERVE, PAGE_READWRITE);
    if (!remoteStr) return 0;
    if (!WriteProcessMemory(hp, remoteStr, dllName, len, NULL)) {
        VirtualFreeEx(hp, remoteStr, 0, MEM_RELEASE);
        return 0;
    }

    HANDLE th = CreateRemoteThread(hp, NULL, 0,
        (LPTHREAD_START_ROUTINE)targetLL, remoteStr, 0, NULL);
    if (!th) {
        flog("[ij] uzak LoadLibrary thread acilamadi err=%lu\n",
             GetLastError());
        VirtualFreeEx(hp, remoteStr, 0, MEM_RELEASE);
        return 0;
    }
    WaitForSingleObject(th, 15000);
    DWORD code = 0;
    GetExitCodeThread(th, &code);
    CloseHandle(th);
    VirtualFreeEx(hp, remoteStr, 0, MEM_RELEASE);
    return (DWORD_PTR)code;      /* x86: HMODULE 32-bit */
}

/* ---------- tek seferde haritalama ---------- */
static int map_dll(DWORD pid, const char* dllPath)
{
    /* 0] dosyayi oku */
    HANDLE hf = CreateFileA(dllPath, GENERIC_READ, FILE_SHARE_READ,
                            NULL, OPEN_EXISTING, 0, NULL);
    if (hf == INVALID_HANDLE_VALUE) {
        flog("[ij] dll okunamadi: %s err=%lu\n", dllPath, GetLastError());
        return 1;
    }
    LARGE_INTEGER sz;
    GetFileSizeEx(hf, &sz);
    if (sz.QuadPart < 0x200 || sz.QuadPart > 64 * 1024 * 1024) {
        flog("[ij] dll boyutu gecersiz: %lld\n", (long long)sz.QuadPart);
        CloseHandle(hf);
        return 1;
    }
    std::vector<BYTE> file((size_t)sz.QuadPart);
    DWORD rd = 0;
    if (!ReadFile(hf, file.data(), (DWORD)file.size(), &rd, NULL) ||
        rd != file.size()) {
        flog("[ij] dll okuma hatasi err=%lu\n", GetLastError());
        CloseHandle(hf);
        return 1;
    }
    CloseHandle(hf);

    /* 1] PE dogrulama (x86) */
    IMAGE_DOS_HEADER* dos = (IMAGE_DOS_HEADER*)file.data();
    if (dos->e_magic != IMAGE_DOS_SIGNATURE) {
        flog("[ij] gecersiz DOS head\n");
        return 1;
    }
    IMAGE_NT_HEADERS* nt =
        (IMAGE_NT_HEADERS*)(file.data() + dos->e_lfanew);
    if (nt->Signature != IMAGE_NT_SIGNATURE ||
        nt->FileHeader.Machine != IMAGE_FILE_MACHINE_I386) {
        flog("[ij] PE x86 degil\n");
        return 1;
    }
    const DWORD sizeImage = nt->OptionalHeader.SizeOfImage;
    const DWORD_PTR prefBase = nt->OptionalHeader.ImageBase;
    const DWORD entryRva = nt->OptionalHeader.AddressOfEntryPoint;

    /* 2] hedef surec */
    HANDLE hp = OpenProcess(PROCESS_CREATE_THREAD |
        PROCESS_QUERY_INFORMATION | PROCESS_VM_OPERATION |
        PROCESS_VM_WRITE | PROCESS_VM_READ, FALSE, pid);
    if (!hp) {
        flog("[ij] OpenProcess pid=%lu hatasi err=%lu\n",
             pid, GetLastError());
        return 1;
    }

    /* 2a] zaten haritlendi mi? */
    std::vector<ModInfo> mods;
    if (snapshot_modules(pid, mods)) {
        const char* fname = strrchr(dllPath, '\\');
        fname = fname ? fname + 1 : dllPath;
        if (find_module(mods, fname)) {
            flog("[ij] modul zaten hedefte: %s\n", fname);
            CloseHandle(hp);
            return 0;
        }
    }

    /* 3] hedefte yer ac (once tercih edilen taban, olmazsa rastgele) */
    LPVOID remote = VirtualAllocEx(hp, (LPVOID)prefBase, sizeImage,
        MEM_COMMIT | MEM_RESERVE, PAGE_EXECUTE_READWRITE);
    if (!remote)
        remote = VirtualAllocEx(hp, NULL, sizeImage,
            MEM_COMMIT | MEM_RESERVE, PAGE_EXECUTE_READWRITE);
    if (!remote) {
        flog("[ij] VirtualAllocEx hatasi err=%lu\n", GetLastError());
        CloseHandle(hp);
        return 1;
    }
    const DWORD_PTR remoteBase = (DWORD_PTR)remote;
    const ptrdiff_t delta =
        (ptrdiff_t)(remoteBase - prefBase);

    /* 4] gorsel olustur: baslik + bolumler */
    std::vector<BYTE> img(sizeImage, 0);
    memcpy(img.data(), file.data(),
           nt->OptionalHeader.SizeOfHeaders);
    IMAGE_SECTION_HEADER* sec =
        IMAGE_FIRST_SECTION(nt);
    for (int i = 0; i < nt->FileHeader.NumberOfSections; i++) {
        if (!sec[i].SizeOfRawData) continue;
        if ((size_t)sec[i].VirtualAddress + sec[i].SizeOfRawData
            > sizeImage) {
            flog("[ij] bolum siniri asiyor\n");
            VirtualFreeEx(hp, remote, 0, MEM_RELEASE);
            CloseHandle(hp);
            return 1;
        }
        memcpy(img.data() + sec[i].VirtualAddress,
               file.data() + sec[i].PointerToRawData,
               sec[i].SizeOfRawData);
    }

    /* 5] relocations */
    if (delta != 0) {
        IMAGE_DATA_DIRECTORY rd_ =
            nt->OptionalHeader.DataDirectory[
                IMAGE_DIRECTORY_ENTRY_BASERELOC];
        if (!rd_.VirtualAddress || !rd_.Size) {
            flog("[ij] reloc yok ve tercih edilen taban kullanilamadi\n");
            VirtualFreeEx(hp, remote, 0, MEM_RELEASE);
            CloseHandle(hp);
            return 1;
        }
        DWORD off = 0;
        int applied = 0, skipped = 0;
        while (off + sizeof(IMAGE_BASE_RELOCATION) <= rd_.Size) {
            IMAGE_BASE_RELOCATION* b = (IMAGE_BASE_RELOCATION*)
                (img.data() + rd_.VirtualAddress + off);
            if (!b->SizeOfBlock) break;
            DWORD cnt = (b->SizeOfBlock - sizeof(IMAGE_BASE_RELOCATION))
                        / sizeof(WORD);
            WORD* list = (WORD*)((BYTE*)b + sizeof(IMAGE_BASE_RELOCATION));
            for (DWORD j = 0; j < cnt; j++) {
                int type = list[j] >> 12;
                int o = list[j] & 0x0FFF;
                if (type == IMAGE_REL_BASED_ABSOLUTE) continue;
                if (type == IMAGE_REL_BASED_HIGHLOW) {
                    DWORD* p = (DWORD*)(img.data() + b->VirtualAddress + o);
                    *p += (DWORD)delta;
                    applied++;
                } else {
                    skipped++;       /* x86'da baska tip beklenmez */
                }
            }
            off += b->SizeOfBlock;
        }
        if (!applied) {
            flog("[ij] hic reloc uygulanamadi\n");
            VirtualFreeEx(hp, remote, 0, MEM_RELEASE);
            CloseHandle(hp);
            return 1;
        }
        flog("[ij] reloc: %d uygulandi, %d atlandi\n", applied, skipped);
    }

    /* 6] import cozumu */
    IMAGE_DATA_DIRECTORY impDir =
        nt->OptionalHeader.DataDirectory[IMAGE_DIRECTORY_ENTRY_IMPORT];
    int impDlls = 0, impFns = 0;
    if (impDir.VirtualAddress) {
        /* hedef modul listesi taze olsun (3. adimda alinmisti) */
        if (mods.empty()) snapshot_modules(pid, mods);
        DWORD_PTR targetK32 = find_module(mods, "kernel32.dll");
        if (!targetK32) {
            flog("[ij] hedefte kernel32 yok\n");
            VirtualFreeEx(hp, remote, 0, MEM_RELEASE);
            CloseHandle(hp);
            return 1;
        }

        IMAGE_IMPORT_DESCRIPTOR* d = (IMAGE_IMPORT_DESCRIPTOR*)
            (img.data() + impDir.VirtualAddress);
        for (; d->Name; d++) {
            const char* dllName = (const char*)(img.data() + d->Name);

            DWORD_PTR targetBase = find_module(mods, dllName);
            if (!targetBase) {
                flog("[ij] hedefte yok, uzak LoadLibrary: %s\n", dllName);
                targetBase = remote_loadlibrary(hp, targetK32, dllName);
                if (!targetBase) {
                    flog("[ij] uzak LoadLibrary basarisiz: %s\n", dllName);
                    VirtualFreeEx(hp, remote, 0, MEM_RELEASE);
                    CloseHandle(hp);
                    return 1;
                }
                ModInfo m;
                m.name = dllName;
                m.base = targetBase;
                mods.push_back(m);
            }

            HMODULE localMod = LoadLibraryA(dllName);
            if (!localMod) {
                flog("[ij] yerel LoadLibrary basarisiz: %s\n", dllName);
                VirtualFreeEx(hp, remote, 0, MEM_RELEASE);
                CloseHandle(hp);
                return 1;
            }
            DWORD_PTR localBase = (DWORD_PTR)localMod;

            if (!d->OriginalFirstThunk) {
                flog("[ij] import adi yok (OFT=0): %s - atlandi\n",
                     dllName);
                continue;
            }
            IMAGE_THUNK_DATA* oft = (IMAGE_THUNK_DATA*)
                (img.data() + d->OriginalFirstThunk);
            IMAGE_THUNK_DATA* ft = (IMAGE_THUNK_DATA*)
                (img.data() + d->FirstThunk);
            for (int i = 0; oft[i].u1.AddressOfData; i++) {
                FARPROC localFn = NULL;
                if (IMAGE_SNAP_BY_ORDINAL(oft[i].u1.Ordinal)) {
                    localFn = GetProcAddress(localMod,
                        MAKEINTRESOURCEA(
                            (WORD)IMAGE_ORDINAL(oft[i].u1.Ordinal)));
                } else {
                    IMAGE_IMPORT_BY_NAME* ibn = (IMAGE_IMPORT_BY_NAME*)
                        (img.data() + oft[i].u1.AddressOfData);
                    localFn = GetProcAddress(localMod,
                        (const char*)ibn->Name);
                }
                if (!localFn) {
                    flog("[ij] cozulemedi: %s #%d\n", dllName, i);
                    VirtualFreeEx(hp, remote, 0, MEM_RELEASE);
                    CloseHandle(hp);
                    return 1;
                }
                /* RVA hesabi ASLR'den bagimsiz */
                ft[i].u1.Function = (ULONG32)(
                    targetBase +
                    ((DWORD_PTR)localFn - localBase));
                impFns++;
            }
            impDlls++;
        }
    }

    /* 7] tek yazma */
    if (!WriteProcessMemory(hp, remote, img.data(), sizeImage, NULL)) {
        flog("[ij] WriteProcessMemory hatasi err=%lu\n", GetLastError());
        VirtualFreeEx(hp, remote, 0, MEM_RELEASE);
        CloseHandle(hp);
        return 1;
    }
    FlushInstructionCache(hp, remote, sizeImage);

    /* 8] DllMain cagir (uzak shellcode):
          push 0 / push 1 / push base / mov eax,entry / call eax / ret 4 */
    const DWORD_PTR entry = remoteBase + entryRva;
    unsigned char sc[32];
    int k = 0;
    sc[k++] = 0x6A; sc[k++] = 0x00;                 /* push 0 */
    sc[k++] = 0x6A; sc[k++] = 0x01;                 /* push 1 ATTACH */
    sc[k++] = 0x68;                                 /* push base */
    memcpy(sc + k, &remoteBase, 4); k += 4;
    sc[k++] = 0xB8;                                 /* mov eax, entry */
    memcpy(sc + k, &entry, 4); k += 4;
    sc[k++] = 0xFF; sc[k++] = 0xD0;                 /* call eax */
    sc[k++] = 0xC2; sc[k++] = 0x04; sc[k++] = 0x00; /* ret 4 */

    LPVOID remoteSc = VirtualAllocEx(hp, NULL, sizeof(sc),
        MEM_COMMIT | MEM_RESERVE, PAGE_EXECUTE_READWRITE);
    if (!remoteSc ||
        !WriteProcessMemory(hp, remoteSc, sc, sizeof(sc), NULL)) {
        flog("[ij] shellcode yazilamadi err=%lu\n", GetLastError());
        if (remoteSc) VirtualFreeEx(hp, remoteSc, 0, MEM_RELEASE);
        VirtualFreeEx(hp, remote, 0, MEM_RELEASE);
        CloseHandle(hp);
        return 1;
    }
    FlushInstructionCache(hp, remoteSc, sizeof(sc));

    HANDLE th = CreateRemoteThread(hp, NULL, 0,
        (LPTHREAD_START_ROUTINE)remoteSc, NULL, 0, NULL);
    if (!th) {
        flog("[ij] DllMain thread acilamadi err=%lu\n", GetLastError());
        VirtualFreeEx(hp, remoteSc, 0, MEM_RELEASE);
        VirtualFreeEx(hp, remote, 0, MEM_RELEASE);
        CloseHandle(hp);
        return 1;
    }
    WaitForSingleObject(th, 15000);
    DWORD dmainRet = 0;
    GetExitCodeThread(th, &dmainRet);
    CloseHandle(th);
    VirtualFreeEx(hp, remoteSc, 0, MEM_RELEASE);

    if (dmainRet != 1) {
        flog("[ij] DllMain FALSE dondu (ret=%lu) - image serbest\n",
             dmainRet);
        VirtualFreeEx(hp, remote, 0, MEM_RELEASE);
        CloseHandle(hp);
        return 1;
    }

    flog("[ij] HARITALAMA OK pid=%lu base=0x%lX import=%d dll/%d fn "
         "entry=0x%lX\n",
         pid, (unsigned long)remoteBase, impDlls, impFns,
         (unsigned long)entry);
    CloseHandle(hp);
    return 0;
}

int main(int argc, char** argv)
{
    char dllPath[MAX_PATH] = { 0 };
    if (argc >= 2) {
        lstrcpynA(dllPath, argv[1], MAX_PATH);
    } else {
        GetModuleFileNameA(NULL, dllPath, MAX_PATH);
        char* slash = strrchr(dllPath, '\\');
        if (slash) *(slash + 1) = 0;
        lstrcatA(dllPath, "shinput_stub.dll");
    }
    DWORD pid = 0;
    if (argc >= 3) pid = (DWORD)strtoul(argv[2], NULL, 10);

    flog("[ij] basladi dll=%s pid=%lu\n", dllPath, pid);

    if (!pid) {
        /* zula.exe'yi bekle (300sn), gorur gormez enjekte et */
        for (int i = 0; i < 3000; i++) {
            HANDLE snap = CreateToolhelp32Snapshot(
                TH32CS_SNAPPROCESS, 0);
            if (snap != INVALID_HANDLE_VALUE) {
                PROCESSENTRY32 pe;
                pe.dwSize = sizeof(pe);
                if (Process32First(snap, &pe)) {
                    do {
                        if (_stricmp(pe.szExeFile, "zula.exe") == 0) {
                            pid = pe.th32ProcessID;
                            break;
                        }
                    } while (Process32Next(snap, &pe));
                }
                CloseHandle(snap);
            }
            if (pid) break;
            Sleep(100);
        }
        if (!pid) {
            flog("[ij] zula.exe 300sn icinde bulunamadi\n");
            return 1;
        }
        flog("[ij] zula.exe bulundu pid=%lu\n", pid);
    }

    int rc = map_dll(pid, dllPath);
    if (rc == 0) flog("[ij] TAMAM\n");
    else        flog("[ij] BASARISIZ rc=%d\n", rc);
    return rc;
}
