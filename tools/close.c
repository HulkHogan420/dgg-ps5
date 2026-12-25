// Sent to the ELF loader: closes a stuck test copy of DGG, and only the one with the given number.
#include <stdio.h>
int sceSystemServiceGetAppIdOfRunningBigApp(void);
int sceSystemServiceKillApp(int, int, int, int);
int main(void) {
    int open = sceSystemServiceGetAppIdOfRunningBigApp();
    printf("open app: %x\n", open);
    if (open != APP) { printf("not the test copy, left alone\n"); return 1; }
    printf("closed: %x\n", sceSystemServiceKillApp(open, -1, 0, 0));
    return 0;
}
