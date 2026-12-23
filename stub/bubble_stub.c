#include <psp2/io/stat.h>
#include <psp2/kernel/processmgr.h>
#include <taihen.h>

int main(int argc, char *argv[]) {
    (void)argc;
    (void)argv;

    SceIoStat st;
    if (sceIoGetstat("ux0:app/PSPEMUCFW/eboot.bin", &st) >= 0 ||
        sceIoGetstat("ux0:app/PSPEMUCFW/eboot.pbp", &st) >= 0) {
        if (sceIoGetstat("ux0:app/PSPEMUCFW/sce_module/adrenaline_kernel.skprx", &st) >= 0) {
            taiLoadStartKernelModule("ux0:app/PSPEMUCFW/sce_module/adrenaline_kernel.skprx", 0, NULL, 0);
        }
    }

    sceKernelExitProcess(0);
    return 0;
}
