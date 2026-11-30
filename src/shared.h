#pragma once

#ifdef _KERNEL_MODE
#include <ntifs.h>
#else
#include <Windows.h>
#endif

/* Cihaz adi NEDEN "zuladrv2": onceki (hatali) elle-map'lenmis kopya
   \Device\zuladrv adini tutuyor ve kdmapper ile map'lenen surec
   NtUnloadDriver ile indirilemiyor -> ad geri alinamiyor (reboot'a kadar).
   Bu build IOCTL_ZULA_UNLOAD ekledigi icin sonraki tum iterasyonlar temiz;   ad bir kez tasinir, bir daha degismez. */
#define ZULA_DEVICE_NAME     L"\\Device\\zuladrv2"
#define ZULA_SYMLINK_NAME    L"\\DosDevices\\zuladrv2"
#define ZULA_WIN32_NAME      "\\\\.\\zuladrv2"
/* kdmapper manuel map'te symlink yalnizca elevation baglaminda gorunuyor;
   cihaz nesnesine GLOBALROOT uzerinden her baglamdan ulasilabilir */
#define ZULA_GLOBAL_NAME     "\\\\.\\GLOBALROOT\\Device\\zuladrv2"
#define ZULA_SERVICE_NAME    L"zuladrv2"
#define ZULA_TARGET          "Zula.exe"
/* hedef mimariye gore loader dogru olanı secer (zula.exe x86/WOW64) */
#define ZULA_DLL_PATH32      "C:\\zula\\cheat32.dll"
#define ZULA_DLL_PATH64      "C:\\zula\\cheat64.dll"
#define ZULA_DRIVER_VERSION  0x00020000u
#define ZULA_MAGIC           0x5A554C41u

/* IOCTL kodlari: isimlendirme cakismasini onlemek icin IOCTL_ on eki */
#define IOCTL_ZULA_VERIFY_VERSION  CTL_CODE(FILE_DEVICE_UNKNOWN, 0x800, METHOD_BUFFERED, FILE_ANY_ACCESS)
#define IOCTL_ZULA_READ_MEMORY     CTL_CODE(FILE_DEVICE_UNKNOWN, 0x801, METHOD_BUFFERED, FILE_ANY_ACCESS)
#define IOCTL_ZULA_WRITE_MEMORY    CTL_CODE(FILE_DEVICE_UNKNOWN, 0x802, METHOD_BUFFERED, FILE_ANY_ACCESS)
#define IOCTL_ZULA_GET_MODULE      CTL_CODE(FILE_DEVICE_UNKNOWN, 0x803, METHOD_BUFFERED, FILE_ANY_ACCESS)
#define IOCTL_ZULA_ALLOC_MEMORY    CTL_CODE(FILE_DEVICE_UNKNOWN, 0x804, METHOD_BUFFERED, FILE_ANY_ACCESS)
#define IOCTL_ZULA_CREATE_THREAD   CTL_CODE(FILE_DEVICE_UNKNOWN, 0x805, METHOD_BUFFERED, FILE_ANY_ACCESS)
#define IOCTL_ZULA_MANUAL_MAP_DLL  CTL_CODE(FILE_DEVICE_UNKNOWN, 0x806, METHOD_BUFFERED, FILE_ANY_ACCESS)
/* gelistirme dongusu: cihaz adini birak ki kdmapper yeniden mapleyebilsin
   (elle map'lenmis surec NtUnloadDriver ile indirilemez) */
#define IOCTL_ZULA_UNLOAD          CTL_CODE(FILE_DEVICE_UNKNOWN, 0x807, METHOD_BUFFERED, FILE_ANY_ACCESS)

/* LIST_MODULES: PEB32'deki TUM modul adlarini dondur (tanilama).
   TEST/DEBUG amaclidir - aday modul izlerini (il2cpp/unity) aramak icin. */
#define IOCTL_ZULA_LIST_MODULES    CTL_CODE(FILE_DEVICE_UNKNOWN, 0x808, METHOD_BUFFERED, FILE_ANY_ACCESS)
#define ZULA_MAX_LIST_MODS 256

#pragma pack(push, 8)

typedef struct _ZULA_VERIFY {
    ULONG Magic;
    ULONG Version;
} ZULA_VERIFY;

typedef struct _ZULA_READ_MEMORY {
    ULONG     Pid;
    ULONG     Pad;
    ULONGLONG Address;
    ULONGLONG Size;
    UCHAR     Data[1];
} ZULA_READ_MEMORY;

typedef struct _ZULA_WRITE_MEMORY {
    ULONG     Pid;
    ULONG     Pad;
    ULONGLONG Address;
    ULONGLONG Size;
    UCHAR     Data[1];
} ZULA_WRITE_MEMORY;

typedef struct _ZULA_GET_MODULE {
    ULONG     Pid;
    ULONG     Pad;
    WCHAR     ModuleName[64];
    ULONGLONG Base;
    ULONGLONG Size;
} ZULA_GET_MODULE;

/* LIST_MODULES: giris Pid+Pad, cikis Count + adlar */
typedef struct _ZULA_LIST_MODULES {
    ULONG     Pid;
    ULONG     Pad;
    ULONG     Count;                        /* out: kopyalanan adet */
    ULONG     Resv;
    WCHAR     Names[ZULA_MAX_LIST_MODS][64];
} ZULA_LIST_MODULES;

typedef struct _ZULA_ALLOC_MEMORY {
    ULONG     Pid;
    ULONG     Pad;
    ULONGLONG Size;
    ULONG     Protection;
    ULONG     Pad2;
    ULONGLONG Address;
} ZULA_ALLOC_MEMORY;

typedef struct _ZULA_CREATE_THREAD {
    ULONG     Pid;
    ULONG     Pad;
    ULONGLONG Start;
    ULONGLONG Parameter;
    ULONG     CreateSuspended;
    ULONG     Pad2;
} ZULA_CREATE_THREAD;

typedef struct _ZULA_MANUAL_MAP {
    ULONG     Pid;
    ULONG     Pad;
    ULONGLONG DataVa;
    ULONGLONG DataSize;
    WCHAR     ModuleName[64];
    ULONGLONG Base;
    ULONGLONG Entry;
    ULONGLONG ImageSize;
} ZULA_MANUAL_MAP;

#pragma pack(pop)