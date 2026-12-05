/* Second copy of the weak sync-wait symbols. Linked with syncwait.cpp. */
#include "syncwait.h"

int syncwait_link_tu(void)
{
    return g_ps3_syncwait_need == 0xFFFFFFFFu || g_ps3_syncwait_need == 0 ? 1 : 1;
}
