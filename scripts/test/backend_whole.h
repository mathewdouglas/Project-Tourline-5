/* The whole renderer in a test, not a piece of it with stand-ins that every new
 * name breaks. Compile with /I<runtime>/libs/video etc. and link with
 * /FORCE:UNRESOLVED: what the renderer calls in other files is left unresolved
 * and must not be reached. The few pieces that are reached stand here. */
#define _CRT_SECURE_NO_WARNINGS
#define CINTERFACE
#define COBJMACROS
#define PS3EMU_GETENV_LIVE                       /* the tests change switches while they run */
#ifndef BACKEND_SOURCE
#define BACKEND_SOURCE "rsx_d3d12_backend.c"
#endif
#include BACKEND_SOURCE
#define CHECK(c) do {if(!(c)){fprintf(stderr,"FAIL line %d: %s\n",__LINE__,#c);exit(1);}}while(0)
volatile int g_tl_on;                             /* PS3_TIMELINE off */
uint64_t ps3_tl_us(void){return 0;}
void ps3_tl_rec(char kind,uint32_t a,uint32_t b){(void)kind;(void)a;(void)b;}
DWORD_PTR ppu_sched_mask(void){return 0;}         /* helpers keep the default placement */
volatile long g_spurs_race_scope;
