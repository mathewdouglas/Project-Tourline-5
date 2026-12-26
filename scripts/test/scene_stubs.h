/* Only the globals touched by production identity and draw-list helpers. */
static struct { VPFPEntry vp_fp[2]; int vp_fp_n; BoundMasks bound_masks; void* vp_fpcb_mapped; } s_d3d;
static struct {
    u32 draw_count, ix_gen, ix_slot_start[MAX_DRAWS], ix_slot_count[MAX_DRAWS];
    u32 gfil_slot_gen[MAX_DRAWS];
    struct { u32 n, disp; } mv;
    D3D12DrawRecord draws[MAX_DRAWS];
    PreparedDraw* prepared;
} frame;
#define FR (&frame)
static int pso_code_share(void) { return 0; }
static int ix_slot(u32 d) { return d == 1; }
static int gf_slot(u32 d) { return d == 2; }
static u32 s_rtm_gen, s_gw = 1280, s_draw_cap = MAX_DRAWS;
static int s_subvp_n, s_subvp_seen;
static void *s_screen_copy, *s_depth_copy;
static float* fpcb_writable_ts(const D3D12DrawRecord* dr) { (void)dr; static float z[16]; return z; }
typedef struct { int valid; void* res; } SrvSlot;
static SrvSlot descriptors[MAX_DRAWS * RSX_TEX_UNITS], *s_srvc = descriptors;
static int srvc_on(void) { return 1; }
