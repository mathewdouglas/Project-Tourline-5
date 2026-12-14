#include <assert.h>
#include "rsx_async_prep.h"
#define MAX_DRAWS 8
#define RSX_TEX_UNITS 16
typedef void ID3D12PipelineState;
typedef void ID3DBlob;
#include "production.h"

static RsxPrepQueue queue;
static rsx_state producer, reference;
static u32 seen;
static u32 s_test_written;
u32 rsx_take_written(const rsx_state* s)
{
    (void)s;
    u32 bits = s_test_written;
    s_test_written = 0;
    return bits;
}
void rsx_state_init(rsx_state* s) { memset(s, 0, sizeof *s); s_test_written = ~0u; }

static void mutate(rsx_state* st, u32 i, int track)
{
    u8 packed[RSX_PREP_SLICES_SZ];
    rsx_prep_pack_slices(packed, st);
    if (!(i % 7)) {
        memset(packed, (int)i, sizeof packed);
        if (track) s_test_written = ~0u;
    } else if (i % 3) {
        size_t off = (i * 971u) % sizeof packed;
        packed[off] ^= 0x5A;
        if (track && off >= PREP_PREFIX && off < PREP_SUFFIX) {
            size_t rel = off - PREP_PREFIX;
            const size_t tsz = 16 * sizeof(rsx_texture_state);
            const size_t vtsz = sizeof(st->vertex_textures);
            const size_t asz = 16 * sizeof(rsx_vertex_attrib);
            if (rel < tsz) s_test_written |= 1u << (rel / sizeof(rsx_texture_state));
            else if (rel < tsz + vtsz) s_test_written |= 1u << 28;
            else if (rel < tsz + vtsz + asz)
                s_test_written |= 1u << (16 + ((rel - tsz - vtsz) / (2 * sizeof(rsx_vertex_attrib))));
            else
                s_test_written |= 1u << (24 + ((rel - tsz - vtsz - asz) / 64));
        }
    }
    rsx_prep_unpack_slices(st, packed);
    st->vp_ucode_bytes = 16;
    st->vp_ucode_gen = i / 20;
    st->vp_ucode[3] = (u8)(i / 20);
    st->vc_gen = 0;
}

static void verify(void* ud, u32 prim, u32 first, u32 count)
{
    assert(first == seen++ && prim == 4 && count == 30);
    mutate(&reference, first, 0);
    u8 expected[RSX_PREP_SLICES_SZ], actual[RSX_PREP_SLICES_SZ];
    rsx_prep_pack_slices(expected, &reference);
    rsx_prep_pack_slices(actual, &queue.worker_state);
    assert(!memcmp(actual, expected, sizeof actual));
    assert(queue.worker_state.vp_ucode[3] == reference.vp_ucode[3]);
}

static void queue_test(int mode)
{
    RsxPrepCallbacks cb = {0};
    cb.draw_indexed = cb.draw_arrays = verify;
    assert(rsx_prep_start(&queue, &cb));
    assert(queue.delta_mode == mode);
    for (u32 i = 0; i < 60000; i++) {
        mutate(&producer, i, 1);
        if (!(i % 23)) {
            producer.shader_window ^= 1;
            rsx_prep_push_clear(&queue, &producer, 1, 0, 1.0f, 3);
            rsx_prep_push_draw_immediate(&queue, &producer, 4, producer.imm_pos, 1);
            producer.shader_window ^= 1;
        }
        if (i & 1) rsx_prep_push_draw_indexed(&queue, &producer, 4, i, 30);
        else rsx_prep_push_draw_arrays(&queue, &producer, 4, i, 30);
    }
    rsx_prep_drain(&queue);
    assert(queue.head == queue.tail && queue.head > RSX_PREP_RING_SZ);
    assert(seen == 60000 && !queue.delta_bad);
    if (mode) assert(queue.delta_bytes < queue.delta_draws * RSX_PREP_SLICES_SZ / 2);
    rsx_prep_stop(&queue);
    if (mode == 2) {
        /* A damaged mirror must never reach a draw in comparison mode. */
        RsxPrepHdr h = {0};
        h.d = PREP_DELTA;
        u8 expected[RSX_PREP_SLICES_SZ], actual[RSX_PREP_SLICES_SZ];
        memcpy(expected, queue.received, sizeof expected);
        queue.received[sizeof expected - 1] ^= 1;
        puts("Injecting one expected mirror mismatch");
        rsx_prep_geometry_state(&queue, &queue.worker_state, &h, expected);
        rsx_prep_pack_slices(actual, &queue.worker_state);
        assert(queue.delta_bad == 1 && !memcmp(actual, expected, sizeof expected));
        assert(!memcmp(queue.received, expected, sizeof expected));
    }
    if (mode == 4) {
        /* A missed write bit in mode 4 must be caught and repaired from the snapshot. */
        u8 payload[PREP_FIXED + RSX_PREP_SLICES_SZ];
        u8* p = payload;
        u8 expected[RSX_PREP_SLICES_SZ], actual[RSX_PREP_SLICES_SZ];
        rsx_prep_pack_slices(expected, &queue.worker_state);
        memcpy(p, &queue.worker_state, PREP_PREFIX); p += PREP_PREFIX;
        memcpy(p, (u8*)&queue.worker_state + PREP_SUFFIX, PREP_TAIL); p += PREP_TAIL;
        memcpy(p, (u8*)&queue.worker_state + RSX_PREP_SLICE_B_OFF, RSX_PREP_SLICE_B_SZ); p += RSX_PREP_SLICE_B_SZ;
        memcpy(p, (u8*)&queue.worker_state + RSX_PREP_SLICE_C_OFF, RSX_PREP_SLICE_C_SZ); p += RSX_PREP_SLICE_C_SZ;
        memcpy(p, expected, RSX_PREP_SLICES_SZ);
        queue.worker_state.textures[0].offset ^= 0x10u;
        puts("Injecting one expected written-mask mismatch");
        rsx_receive_written(&queue, &queue.worker_state, PREP_ARRAYS, payload);
        rsx_prep_pack_slices(actual, &queue.worker_state);
        assert(queue.delta_bad == 1 && !memcmp(actual, expected, sizeof expected));
    }
}

static void material_test(void)
{
    VPFPEntry key = {0};
    key.ucode_hash = 0x123456789ull;
    key.pso = (void*)1;
    s_d3d.vp_fp[0] = key;
    s_d3d.vp_fp_n = 1;
    assert(!material_pipeline(0, &key) && !material_pipeline(2, &key));
    assert(material_pipeline(1, &key));
    key.samp_key++;
    assert(!material_pipeline(1, &key));
    key.samp_key--;
    key.ucode_hash ^= 1ull << 32;
    assert(!material_pipeline(1, &key));
    key.ucode_hash ^= 1ull << 32;
    s_d3d.vp_fp[0].pso = NULL;
    assert(!material_pipeline(1, &key));
    D3D12DrawRecord a = {0};
    a.tex[2].raw = 0x12345678;
    a.tex[2].set = 1;
    MaterialSlot* slot = material_slot(&a, 4);
    MaterialViews* v = &slot->views;
    v->mask = 4; v->valid = 1; v->has_cb = 1; v->tex_rt[2] = -1;
    v->tex[2] = a.tex[2];
    descriptors[2].valid = 1;
    assert(!material_static_views(v));
    descriptors[2].res = &a;
    s_material_epoch = 2;
    assert(!material_owner_matches(slot, &a, 3, 4));
    slot->epoch = 2;
    assert(material_owner_matches(slot, &a, 3, 4));
    a.inv_epoch++;
    assert(!material_owner_matches(slot, &a, 3, 4));
    a.inv_epoch--;
    descriptors[2].valid = 0;
    assert(!material_owner_matches(slot, &a, 3, 4));
    descriptors[2].valid = 1;
    assert(material_static_views(v) && srv_share_inputs_match(v, &a, 3, 4));
    assert(!srv_share_inputs_match(v, &a, 0, 4));
    a.tex[2].fmt++;
    assert(material_slot(&a, 4) == slot && !srv_share_inputs_match(v, &a, 3, 4));
    a.tex[2].fmt--;
    s_rtm_gen++;
    assert(!srv_share_inputs_match(v, &a, 3, 4));
    s_rtm_gen--;
    v->tex_self = 1;
    assert(!material_static_views(v));
    v->tex_self = 0; v->tex_rt[2] = 7;
    assert(!material_static_views(v));
}

static void scene_test(void)
{
    frame.draw_count = MAX_DRAWS; frame.ix_gen = 1;
    for (int i = 0; i < MAX_DRAWS; ++i) {
        D3D12DrawRecord* dr = &frame.draws[i];
        dr->is_vp = 1; dr->vertex_count = 75;
        memset(dr->tex_rt, 0xff, sizeof dr->tex_rt);
    }
    frame.draws[0].is_clear = 1;
    frame.draws[1].srv_src1 = 1;
    frame.ix_slot_start[1] = 12; frame.ix_slot_count[1] = 96;
    frame.draws[3].readback = 1;
    frame.draws[4].zonly = 1;
    frame.draws[5].tex_self = 1;
    frame.draws[6].vp_w = 200;
    frame.mv.n = 1; frame.mv.disp = 7;
    scene_build();
    for (int i = 0; i < MAX_DRAWS; ++i)
        assert(!!s_scene[i].count == (i == 1 || i == 2));
    assert(scene_matches(&s_scene[1], &frame.draws[1], 1));
    assert(s_scene[1].first == 12 && s_scene[1].table == 0 && s_scene[2].fetch);
    SceneView l = scene_view(&s_scene[1], 2), r = scene_view(&s_scene[1], 5);
    assert(l.shared == r.shared && l.vertex_constants != r.vertex_constants);
    frame.ix_slot_count[1]++;
    assert(!scene_matches(&s_scene[1], &frame.draws[1], 1));
    frame.draws[1].tex_disp = 1;
    scene_build();
    assert(!s_scene[1].count);
    /* Direct draw-preparation sidecar (modes 3/4). */
    frame.draws[1].tex_disp = 0;
    frame.draws[1].cb_slot = 1;
    frame.draws[1].tex_gamma = 3;
    frame.draws[1].srgb_wr = 1;
    frame.ix_slot_count[1] = 96;
    material_bind(&s_d3d.bound_masks, 2, 0, 1, 0x85, 64, 64);
    material_bind(&s_d3d.bound_masks, 5, 4, 0, 0x85, 64, 64);
    material_bind(&s_d3d.bound_masks, 6, 0, 0, 0xC5, 64, 64);
    prepare_record(&frame.draws[1], 1);
    if (scene_mode() >= 3) {
        scene_finish(&frame.draws[1], 1);
        PreparedDraw* p = prepared_at(&frame.draws[1], 1);
        assert(p && p->geometry.count == 96 && p->geometry.table == 0);
        assert(scene_matches(&p->geometry, &frame.draws[1], 1));
        assert((p->masks.cube & (1u << 2)) && (p->masks.cube & (3u << 8)) && (p->masks.cube & (1u << 12)));
        assert((p->masks.volume & (1u << 5)) && (p->masks.high & (1u << 6)));
        frame.draws[1].cb_slot = 99;
        assert(!prepared_at(&frame.draws[1], 1));
    }
}

int main(int argc, char** argv)
{
    int mode = atoi(argv[1]);
    assert(material_mode() == mode && scene_mode() == mode);
    material_test();
    scene_test();
    queue_test(mode);
    printf("scene pipeline mode %d passed\n", mode);
    return 0;
}
