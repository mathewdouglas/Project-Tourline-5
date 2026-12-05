#pragma once
#include <stdint.h>

#ifdef __cplusplus
extern "C" {
#endif

struct spu_context;

void gt5p_w6_fixture_init(void);
void gt5p_w6_fixture_on_body_start(struct spu_context* ctx, int cur_wid,
                                   uint32_t wws_slot, uint32_t hd_q,
                                   uint32_t job_idx, uint32_t desc_ea,
                                   uint32_t desc_size, int32_t body_img,
                                   uint32_t body_src_ea, uint32_t tok);
void gt5p_w6_fixture_on_body_end(struct spu_context* ctx, int cur_wid,
                                 uint32_t wws_slot, uint32_t tok);

#ifdef __cplusplus
}
#endif
