// Sent to the ELF loader: opens the DGG tile, as if it had been picked on the home screen.
#include <stdint.h>
#include <stdio.h>
#include <string.h>
typedef struct { uint32_t structsize, user_id, app_opt; uint64_t crash_report; uint32_t check_flag; } launch_t;
int sceUserServiceInitialize(void*); int sceUserServiceGetForegroundUser(uint32_t*);
int sceSystemServiceLaunchApp(const char*, char**, launch_t*);
int sceSystemServiceGetAppIdOfRunningBigApp(void);
int main(void) {
    // Never closes something that is already open.
    int open = sceSystemServiceGetAppIdOfRunningBigApp();
    printf("open app: %x\n", open);
    if (open > 0) return 1;
    launch_t how; char* none[] = {0};
    memset(&how, 0, sizeof how); how.structsize = sizeof how;
    sceUserServiceInitialize(0);
    printf("user %x\n", sceUserServiceGetForegroundUser(&how.user_id));
    printf("launch %x\n", sceSystemServiceLaunchApp("PPSA93947", none, &how));
    return 0;
}
