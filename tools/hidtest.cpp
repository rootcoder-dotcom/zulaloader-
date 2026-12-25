/* hidtest.exe - HID fare/klavye dogrudan okunabilir mi?
   BlockInput(TRUE) iken bile HID ReadFile raporlari geliyor mu?
   Geliyorsa: menu acikken BlockInput + HID ile kesin girdi ayrimi yapilabilir.
   C:\zula\hidtest.log */
#include <Windows.h>
#include <SetupAPI.h>
#include <hidsdi.h>
#include <hidpi.h>
#include <cstdio>
#include <vector>

#pragma comment(lib, "setupapi.lib")
#pragma comment(lib, "hid.lib")

static FILE*        g_f = nullptr;
static volatile LONG g_stop = 0;
static volatile LONG g_mouseReports = 0, g_mouseBtn = 0, g_kbdReports = 0, g_insert = 0;

struct Dev {
    HANDLE h;
    PHIDP_PREPARSED_DATA prep;
    USHORT usagePage, usage;
    USHORT inLen;
    bool isMouse, isKbd;
    char path[512];
};

static DWORD WINAPI reader(LPVOID param)
{
    Dev* d = (Dev*)param;
    std::vector<BYTE> buf(d->inLen + 16);
    while (!g_stop) {
        DWORD got = 0;
        if (!ReadFile(d->h, buf.data(), (DWORD)buf.size(), &got, nullptr)) {
            if (GetLastError() == ERROR_OPERATION_ABORTED) break;
            Sleep(10);
            continue;
        }
        if (d->isMouse) {
            InterlockedIncrement(&g_mouseReports);
            ULONG v = 0;
            LONG dx = 0, dy = 0;
            if (HidP_GetUsageValue(HidP_Input, 0x01, 0, 0x30, &v, d->prep,
                                   (PCHAR)buf.data(), got) == HIDP_STATUS_SUCCESS)
                dx = (LONG)v;
            v = 0;
            if (HidP_GetUsageValue(HidP_Input, 0x01, 0, 0x31, &v, d->prep,
                                   (PCHAR)buf.data(), got) == HIDP_STATUS_SUCCESS)
                dy = (LONG)v;
            USAGE us[8]; ULONG n = 8;
            if (HidP_GetUsages(HidP_Input, 0x09, 0, us, &n, d->prep,
                               (PCHAR)buf.data(), got) == HIDP_STATUS_SUCCESS && n) {
                InterlockedIncrement(&g_mouseBtn);
                if (g_f) { fprintf(g_f, "mouse btn n=%lu dx=%ld dy=%ld\n", n, dx, dy); fflush(g_f); }
            }
            static LONG accX = 0, accY = 0;
            accX += dx; accY += dy;
            if ((accX || accY) && (g_mouseReports % 50) == 0 && g_f) {
                fprintf(g_f, "mouse hareket acc=%ld,%ld (rapor %ld)\n", accX, accY, g_mouseReports);
                fflush(g_f);
            }
        } else if (d->isKbd) {
            InterlockedIncrement(&g_kbdReports);
            USAGE us[32]; ULONG n = 32;
            if (HidP_GetUsages(HidP_Input, 0x07, 0, us, &n, d->prep,
                               (PCHAR)buf.data(), got) == HIDP_STATUS_SUCCESS) {
                for (ULONG i = 0; i < n; i++) {
                    if (us[i] == 0x49) {   /* INSERT */
                        InterlockedIncrement(&g_insert);
                        if (g_f) { fprintf(g_f, "KLAVYE INSERT basildi (rapor %ld)\n", g_kbdReports); fflush(g_f); }
                    }
                }
            }
        }
    }
    return 0;
}

int wmain()
{
    g_f = fopen("C:\\zula\\hidtest.log", "w");
    GUID guid;
    HidD_GetHidGuid(&guid);
    HDEVINFO set = SetupDiGetClassDevsW(&guid, nullptr, nullptr,
                                        DIGCF_PRESENT | DIGCF_DEVICEINTERFACE);
    std::vector<Dev> devs;
    if (set != INVALID_HANDLE_VALUE) {
        SP_DEVICE_INTERFACE_DATA ifd; ifd.cbSize = sizeof(ifd);
        for (DWORD i = 0; SetupDiEnumDeviceInterfaces(set, nullptr, &guid, i, &ifd); i++) {
            DWORD need = 0;
            SetupDiGetDeviceInterfaceDetailW(set, &ifd, nullptr, 0, &need, nullptr);
            std::vector<BYTE> det(need);
            auto* dd = (PSP_DEVICE_INTERFACE_DETAIL_DATA_W)det.data();
            dd->cbSize = sizeof(*dd);
            if (!SetupDiGetDeviceInterfaceDetailW(set, &ifd, dd, need, nullptr, nullptr)) continue;
            Dev d{}; d.h = INVALID_HANDLE_VALUE;
            d.h = CreateFileW(dd->DevicePath, GENERIC_READ | GENERIC_WRITE,
                              FILE_SHARE_READ | FILE_SHARE_WRITE, nullptr,
                              OPEN_EXISTING, 0, nullptr);
            if (d.h == INVALID_HANDLE_VALUE)
                d.h = CreateFileW(dd->DevicePath, GENERIC_READ,
                                  FILE_SHARE_READ | FILE_SHARE_WRITE, nullptr,
                                  OPEN_EXISTING, 0, nullptr);
            DWORD err = GetLastError();
            if (d.h == INVALID_HANDLE_VALUE) {
                if (g_f) { fprintf(g_f, "acilamadi err=%lu path=%ls\n", (unsigned long)err, dd->DevicePath); fflush(g_f); }
                continue;
            }
            HIDD_ATTRIBUTES at; at.Size = sizeof(at);
            HidD_GetAttributes(d.h, &at);
            if (!HidD_GetPreparsedData(d.h, &d.prep)) { CloseHandle(d.h); continue; }
            HIDP_CAPS caps{};
            if (HidP_GetCaps(d.prep, &caps) != HIDP_STATUS_SUCCESS) {
                HidD_FreePreparsedData(d.prep); CloseHandle(d.h); continue;
            }
            d.usagePage = caps.UsagePage;
            d.usage = caps.Usage;
            d.inLen = caps.InputReportByteLength;
            d.isMouse = (caps.UsagePage == 0x01 && caps.Usage == 0x02);
            d.isKbd   = (caps.UsagePage == 0x01 && caps.Usage == 0x06);
            WideCharToMultiByte(CP_ACP, 0, dd->DevicePath, -1, d.path, sizeof(d.path), nullptr, nullptr);
            if (g_f) { fprintf(g_f, "ACIK vid=%04X pid=%04X page=%04X usage=%04X inLen=%u mouse=%d kbd=%d path=%s\n",
                     at.VendorID, at.ProductID, caps.UsagePage, caps.Usage, d.inLen,
                     d.isMouse, d.isKbd, d.path); fflush(g_f); }
            devs.push_back(d);
        }
        SetupDiDestroyDeviceInfoList(set);
    }

    if (g_f) { fprintf(g_f, "toplam acilan=%zu\n", devs.size()); fflush(g_f); }

    std::vector<HANDLE> threads;
    for (auto& d : devs) {
        if (!d.isMouse && !d.isKbd) continue;
        HANDLE t = CreateThread(nullptr, 0, reader, &d, 0, nullptr);
        if (t) { threads.push_back(t); }
        else if (g_f) { fprintf(g_f, "thread HATA %lu\n", (unsigned long)GetLastError()); fflush(g_f); }
    }

    SetLastError(0);
    BOOL b = BlockInput(TRUE);
    if (g_f) { fprintf(g_f, "BlockInput=%d err=%lu - 12 sn: fare + INSERT bas\n", b ? 1 : 0,
                        (unsigned long)GetLastError()); fflush(g_f); }
    MessageBeep(0xFFFFFFFF); MessageBeep(0xFFFFFFFF);
    Sleep(12000);
    BlockInput(FALSE);
    InterlockedExchange(&g_stop, 1);
    for (auto& d : devs) if (d.h != INVALID_HANDLE_VALUE) CancelIo(d.h);
    Sleep(200);
    for (auto& d : devs) if (d.h != INVALID_HANDLE_VALUE) CloseHandle(d.h);
    for (HANDLE t : threads) { WaitForSingleObject(t, 500); CloseHandle(t); }

    if (g_f) {
        fprintf(g_f, "SONUC mouseReports=%ld mouseBtn=%ld kbdReports=%ld insert=%ld\n",
                g_mouseReports, g_mouseBtn, g_kbdReports, g_insert);
        fflush(g_f); fclose(g_f);
    }
    MessageBeep(0xFFFFFFFF);
    return 0;
}
