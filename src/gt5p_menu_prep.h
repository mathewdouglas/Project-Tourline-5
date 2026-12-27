/* "Preparing shaders" in the Modern style: the launcher's front page (launcher/ui/app.h, backdrop and progress_page) with
 * a bar. Drawn by gt5p_menu_prep (gt5p_menu_sign.cpp) for the window of gt5p_shaderbusy.cpp. H is 720 or more. */
#pragma once
#include "gt5p_menu_modern.h"
#include "gt5p_menu_sign.h"

namespace gt5p_menu {
constexpr float kPrepFoot = 52, kPrepTop = 400;   /* what changes while it works is below kPrepTop from a height of 720 */
inline void prep(Canvas& c, const PrepPage& p, float W, float H) {
    /* backdrop */
    const float top = H - 104, k = top * 1.7f / 404, lx = W * .04f - 88 * k, ly = -.22f * top - 432 * k;
    c.fill({0, 0, W, H}, kBack);
    c.clip({0, 0, W, top});
    c.fill({0, 0, W, top}, hex(0x0a46cf));
    for (auto& s : c.s.logo) c.shape(s.p, lx, ly, k, hex(0x1d60f0));
    c.shade({0, 0, W, 150}, 0, hex(0x08090b), {{0, .74f}, {.34f, .55f}, {.68f, .24f}, {1, 0}}, 0, 0, 0, 150, .35f);
    c.shade({0, top - 330, W, 331}, 1, kBack, {{0, 1}, {.14f, .955f}, {.3f, .83f}, {.48f, .6f}, {.67f, .32f}, {.85f, .1f}, {1, 0}}, 0, top, 0, top - 330);
    c.unclip();
    const float m = 58.f / 1048;
    for (int i = 0; i < 3; ++i) c.shape(c.s.logo[i].p, 36 - 88 * m, 34 - 11.2f - 432 * m, m, i == 0 ? hex(0x0a5bff) : i == 1 ? hex(0xe60014) : kInk);
    /* bar, and what it counts */
    const float foot = H - kPrepFoot, bar = foot - 66, w = W - 72;
    c.fill({36, bar, w, 6}, white(.14f), 3);
    const float done = (float)std::clamp(p.done, 0., 1.);
    if (done > 0) c.fill({36, bar, std::max(6.f, w * done), 6}, kBlue, 3);
    c.text(std::to_wstring((int)(100 * done)) + L" %", kBig, W - 34, bar - 45, kInk, 400, Align::right);
    c.text(p.step, kMedium, 36, bar - 24, kInk, w - 240);
    c.text(p.count, kSmall, 36, bar + 28, kDim, w * .5f);
    c.text(p.left, kSmall, W - 36, bar + 28, kSoft, w * .45f, Align::right);
    /* title and why */
    const float tw = std::min(560.f, W - 300), th = c.height(p.text, kSay, tw), ty = bar - 50 - th;
    c.paragraph(p.text, kSay, 36, ty, tw, kSoft);
    c.paragraph(L"Preparing shaders", kBig, 36 - 3, ty - 12 - 65, W - 40, kInk);
    /* foot */
    c.fill({36, foot, w, 1}, white(.08f));
    float x = 36; const float cy = foot + kPrepFoot / 2;
    if (!p.key.empty()) {
        c.symbol(p.assets + L"\\glyphs\\kenney", Menu::button_name('a', p.glyphs), x - 3, cy - 14, 28);
        x += 28 + c.text(p.key, kSmallMedium, x + 28, cy, kInk) + 14;
    }
    c.text(p.foot, kSmall, x, cy, kDim, W - 36 - x);
}
}  // namespace gt5p_menu
