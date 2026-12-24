/* Which texture slot the renderer reuses or fills (vp_upload_tex_slot up to the
 * upload itself). texture_slot_policy_native.py puts a return in front of the
 * upload and runs this once per setting, because the switches are read once.
 * argv[1]: lru | first (RSX_TEX_LRU=0) | soft (RSX_TEX_SLOTS_SOFT=3). */
#define BACKEND_SOURCE "backend.inc.c"
#include "backend_whole.h"

uint8_t* vm_base;
#define KEY(n) ((u32)(n) * 0x1000u)
static VPTexSlot* T;
static int find(u32 n){return vp_upload_tex_slot(KEY(n),1,1,0x85,0,1,0);}
static void reset(int held){
    memset(T,0,4*sizeof *T);memset(s_tex_hint,0,sizeof s_tex_hint);
    s_d3d.frame_count=100;s_vram_pressure=0;s_tex_repl_gen=0;
    for(int i=0;i<held;i++){
        VPTexSlot* c=&T[i];c->res=(ID3D12Resource*)1;c->key=c->off=KEY(i+1);c->w=c->h=1;c->fmt=0x85;
        c->levels=c->req_mips=1;c->chain_bytes=4;c->csum=tex_csum(vm_base+c->off,4);c->dsum_frame=100;
        c->last_used_frame=(u64[]){90,80,10,70}[i];
    }
}

int main(int argc,char** argv){
    CHECK(argc==2);
    const int lru=strcmp(argv[1],"first")!=0,soft=!strcmp(argv[1],"soft");
    vm_base=(uint8_t*)VirtualAlloc(NULL,1u<<20,MEM_RESERVE|MEM_COMMIT,PAGE_READWRITE);CHECK(vm_base);
    for(u32 i=0;i<16;i++)memset(vm_base+KEY(i),(int)i+1,64);
    s_d3d.srv_heap=(ID3D12DescriptorHeap*)1;T=s_d3d.vp_tex;
    CHECK(vp_tex_cap()==4 && tex_lru_on()==lru && vp_tex_soft_cap()==(soft?3:2048));
    if(soft){
        /* Three textures held, the fourth slot empty: an unused one is replaced, */
        reset(3);CHECK(find(9)==2);
        /* the empty one is taken only when the frame needs all three, */
        reset(3);for(int i=0;i<3;i++)T[i].used=1;CHECK(find(9)==3);
        /* and below the limit it comes first, except when video memory is short. */
        reset(2);CHECK(find(9)==2);
        reset(2);s_vram_pressure=1;CHECK(find(9)==1);
        puts("texture slot policy, soft limit: 4 cases passed");return 0;
    }
    reset(4);CHECK(find(9)==(lru?2:0));
    /* What this frame uses is never replaced, however old it is. */
    reset(4);T[2].used=1;CHECK(find(9)==(lru?3:0));
    reset(4);for(int i=0;i<4;i++)T[i].used=1;CHECK(find(9)==-1);
    /* An empty slot comes before the oldest texture. */
    reset(4);T[1].res=NULL;CHECK(find(9)==1);
    /* A hit makes the texture young and in use; twice: by the scan and by the hint. */
    reset(4);CHECK(find(3)==2 && T[2].used && T[2].last_used_frame==100);CHECK(find(9)==(lru?3:0));
    T[2].used=0;s_d3d.frame_count=101;CHECK(find(3)==2 && T[2].used && T[2].last_used_frame==101);
    /* Changed bytes and newer replacement textures: the same slot, to be filled again. */
    reset(4);vm_base[KEY(2)]^=1;CHECK(find(2)==1 && !T[1].used);
    CHECK(find(2)==1 && !T[1].used);vm_base[KEY(2)]^=1;
    reset(4);T[1].repl_cand=1;s_tex_repl_gen=1;CHECK(find(2)==1 && !T[1].used);
    /* Another size, format or number of levels is another texture. */
    reset(4);T[1].w=2;CHECK(find(2)==(lru?2:0));
    reset(4);T[1].fmt=0x86;CHECK(find(2)==(lru?2:0));
    reset(4);T[1].levels=T[1].req_mips=2;CHECK(find(2)==(lru?2:0));
    /* The same age: the first. */
    reset(4);for(int i=0;i<4;i++)T[i].last_used_frame=4;CHECK(find(9)==0);
    printf("texture slot policy, %s: 13 cases passed\n",argv[1]);
    return 0;
}
