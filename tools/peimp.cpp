/* peimp.exe - diskteki PE dosyasinin import tablosunu okur.
   Amac: oyunun fareyi hangi API'den okudugunu UAC'siz kanitlamak.
   Kullanim: peimp.exe <exe yolu> */
#include <Windows.h>
#include <ImageHlp.h>
#include <cstdio>
#include <cstring>
#include <string>

#pragma comment(lib, "imagehlp.lib")

int wmain(int argc, wchar_t** argv)
{
    if (argc < 2) { printf("kullanim: peimp.exe <exe>\n"); return 1; }
    char apath[MAX_PATH] = { 0 };
    WideCharToMultiByte(CP_ACP, 0, argv[1], -1, apath, MAX_PATH, nullptr, nullptr);
    LOADED_IMAGE li;
    if (!MapAndLoad(apath, nullptr, &li, FALSE, TRUE)) {
        printf("MapAndLoad HATA %lu\n", (unsigned long)GetLastError());
        return 2;
    }

    printf("machine=0x%04X ", li.FileHeader->FileHeader.Machine);
    printf("dllchar=0x%04X CFG=%d DYNAMICBASE=%d\n",
           li.FileHeader->OptionalHeader.DllCharacteristics,
           (li.FileHeader->OptionalHeader.DllCharacteristics & 0x4000) ? 1 : 0,
           (li.FileHeader->OptionalHeader.DllCharacteristics & 0x40) ? 1 : 0);

    const bool is64 = li.FileHeader->FileHeader.Machine == IMAGE_FILE_MACHINE_AMD64;
    ULONG size = 0;
    auto* imp = (PIMAGE_IMPORT_DESCRIPTOR)ImageDirectoryEntryToData(
        li.MappedAddress, FALSE, IMAGE_DIRECTORY_ENTRY_IMPORT, &size);
    if (!imp) { printf("import tablosu yok\n"); UnMapAndLoad(&li); return 3; }

    const char* keys[] = { "RawInput", "CursorPos", "mouse_event", "MouseEvent",
                           "GetAsyncKeyState", "DirectInput", "dinput", "Mouse",
                           "mouse", "ClipCursor", "SetCapture", "GetKeyState" };
    int total = 0, hits = 0;
    for (PIMAGE_IMPORT_DESCRIPTOR d = imp; d->Name; d++) {
        const char* dll = (const char*)ImageRvaToVa(li.FileHeader, li.MappedAddress, d->Name, nullptr);
        PIMAGE_THUNK_DATA thunk = (PIMAGE_THUNK_DATA)ImageRvaToVa(
            li.FileHeader, li.MappedAddress, d->OriginalFirstThunk ? d->OriginalFirstThunk : d->FirstThunk, nullptr);
        for (int i = 0; thunk && thunk[i].u1.AddressOfData; i++) {
            total++;
            ULONGLONG f = is64 ? thunk[i].u1.Ordinal : thunk[i].u1.AddressOfData;
            ULONGLONG flag = is64 ? IMAGE_ORDINAL_FLAG64 : IMAGE_ORDINAL_FLAG32;
            if (f & flag) continue;
            auto* bn = (PIMAGE_IMPORT_BY_NAME)ImageRvaToVa(
                li.FileHeader, li.MappedAddress, (DWORD)(f & 0x7FFFFFFF), nullptr);
            if (!bn) continue;
            const char* fn = (const char*)bn->Name;
            for (const char* k : keys) {
                if (strstr(fn, k)) {
                    printf("HIT %s!%s (IAT idx %d)\n", dll ? dll : "?", fn, i);
                    hits++;
                    break;
                }
            }
        }
        /* user32 importlarinin tamamini da yaz (fare API'lerini kacirmamak icin) */
        if (dll && (_stricmp(dll, "user32.dll") == 0)) {
            thunk = (PIMAGE_THUNK_DATA)ImageRvaToVa(li.FileHeader, li.MappedAddress,
                    d->OriginalFirstThunk ? d->OriginalFirstThunk : d->FirstThunk, nullptr);
            for (int i = 0; thunk && thunk[i].u1.AddressOfData; i++) {
                ULONGLONG f = is64 ? thunk[i].u1.Ordinal : thunk[i].u1.AddressOfData;
                ULONGLONG flag = is64 ? IMAGE_ORDINAL_FLAG64 : IMAGE_ORDINAL_FLAG32;
                if (f & flag) continue;
                auto* bn = (PIMAGE_IMPORT_BY_NAME)ImageRvaToVa(li.FileHeader, li.MappedAddress,
                            (DWORD)(f & 0x7FFFFFFF), nullptr);
                if (bn) printf("USER32 %s\n", (const char*)bn->Name);
            }
        }
    }
    printf("toplam import=%d, ilgili hit=%d\n", total, hits);

    UnMapAndLoad(&li);
    return 0;
}
