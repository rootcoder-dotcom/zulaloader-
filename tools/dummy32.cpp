/* 32-bit dummy hedef: FAZ 0 esleme zinciri testi icin.
   Amac: pd3ddev YOK; sadece ALLOC->WRITE->MANUAL_MAP->CREATE_THREAD
   ve [cheat] entry satirinin gelip gelmedigini gormek. */
#include <windows.h>
#include <cstdio>

int main()
{
    FILE* f = fopen("C:\\zula\\dummy32_ready.txt", "w");
    if (f) { fprintf(f, "pid=%lu\n", (unsigned long)GetCurrentProcessId()); fclose(f); }
    for (;;) Sleep(1000);
    return 0;
}
