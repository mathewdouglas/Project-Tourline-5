/* Photo Travel and Photo Mode with mouse and keyboard (part of gt5p_mouse.cpp, inside its namespace).
 *
 * The photo screens (choosing a place on the map, the car's place, walking, the viewfinder) show no
 * arrow and have nothing in focus: their page takes the controller's buttons itself. What it takes is
 * on the screen, as small pictures of the buttons (image/gt5/photo/ph_btn_<button>.dds) next to their
 * words. The render hook goes through the page's widgets and notes which of those pictures are shown
 * and where; so a click on one is that button, and what the mouse and the keys do follows from what
 * the screen itself says it takes:
 *   - a click on a prompt presses its button; one on a pin of the map goes to that pin, on the chosen
 *     pin takes it;
 *   - with a left stick shown, W A S D is that stick (Shift: slowly); with a right stick, dragging
 *     with either button looks around; a click without dragging is Cross (aim, shoot), or Circle with
 *     the right button;
 *   - in the viewfinder the wheel zooms and Q / E turn the camera about its axis; over the line of
 *     values the wheel changes the chosen one, and a click chooses another;
 *   - on the car's map, holding the left button on it moves the car towards the arrow, the wheel turns it;
 *   - Space is Cross, F Square (auto focus), C Triangle (the camera's menu), V L1. The prompts show it
 *     (photo: in assets/glyphs/textures.txt).
 * Those keys mean this only while such a screen is up; the player's own keys work as always otherwise.
 *
 * GT5P_MOUSE_PHOTO=0: no mouse there, as before 0.8.13. GT5P_MOUSE_PHOTO_SPEED=<percent> looking
 * around, GT5P_MOUSE_PHOTO_DBG=1 logs what is on the screen. The fields are in GT5P_MOUSE_PHOTO_AT =
 * "first child,picture's name,flags,shown bits,opacity,turned by" (hex; mouse_photo in config/targets.json). */

struct PhotoHook { uint32_t first = 0, image = 0, flags = 0, shown = 0, alpha = 0, turn = 0; };
PhotoHook s_ph;

enum PhotoKind { PH_BUTTON, PH_LSTICK, PH_RSTICK, PH_ZOOM, PH_PIN, PH_PIN_CHOSEN, PH_VALUE_ARROW, PH_MAP, PH_MAP_CAR, PH_FINDER, PH_MAP_CAMERA };
struct PhotoItem { int kind; uint32_t bits; int pin; Rect r; float cos = 1, sin = 0; };
std::mutex s_ph_mu;
std::vector<PhotoItem> s_ph_items;            /* what is shown now (s_ph_mu) */
std::atomic<ULONGLONG> s_ph_seen{0};          /* a photo page was drawn */

bool photo_on()
{
    static int on = -1;
    if (on < 0) on = env_int("GT5P_MOUSE_PHOTO", 1) != 0;
    return on && s_ph.first;
}

/* A widget's class, from the type information before its vtable ("10mImageFace"). */
const char* class_name(uint32_t w)
{
    const uint32_t vt = be32(vm_base + w);
    const uint32_t ti = vt > 0x10000 && vt < 0x2000000 ? be32(vm_base + vt - 4) : 0;
    const uint32_t nm = ti > 0x10000 && ti < 0x2000000 ? be32(vm_base + ti + 4) : 0;
    return nm > 0x10000 && nm < 0x2000000 ? (const char*)(vm_base + nm) : "";
}

/* What a picture means, by its name. */
bool photo_picture(const char* name, PhotoItem* it)
{
    static const struct { const char* name; int kind; uint32_t bits; } kButtons[] = {
        {"cross", PH_BUTTON, kCross}, {"circle", PH_BUTTON, kCircle}, {"square", PH_BUTTON, 1u << 15}, {"triangle", PH_BUTTON, 1u << 12},
        {"L1", PH_BUTTON, 1u << 10}, {"R1", PH_BUTTON, 1u << 11}, {"start", PH_BUTTON, kStart}, {"select", PH_BUTTON, 1u << 0},
        {"Lstick", PH_LSTICK, 0}, {"Rstick", PH_RSTICK, 0}, {"R1_Rstick", PH_ZOOM, 0}};
    it->bits = 0; it->pin = 0;
    if (!strncmp(name, "image/gt5/photo/", 16)) {
        const char* n = name + 16;
        if (!strncmp(n, "ph_btn_", 7)) {
            for (const auto& b : kButtons) {
                const size_t l = strlen(b.name);
                if (!strncmp(n + 7, b.name, l) && n[7 + l] == '.') { it->kind = b.kind; it->bits = b.bits; return true; }
            }
            return false;
        }
        if (!strcmp(n, "framing_parameter_arrow.dds")) { it->kind = PH_VALUE_ARROW; return true; }
        if (!strcmp(n, "car_map_frame.dds")) { it->kind = PH_MAP; return true; }
        if (!strcmp(n, "pointer_car_new.dds") || !strcmp(n, "pointer_car.dds"))   /* 02.11, 01.04 */ { it->kind = PH_MAP_CAR; return true; }
        if (!strcmp(n, "pointer_camera_angle.dds")) { it->kind = PH_MAP_CAMERA; return true; }
        if (!strcmp(n, "framing_finder_middle.dds")) { it->kind = PH_FINDER; return true; }
        return false;
    }
    /* piece/photo/pin_red_l_01.img: the chosen pin is the large one; pin_blue_s_c.img */
    if (!strncmp(name, "piece/photo/pin_", 16)) {
        const char* u = strchr(name + 16, '_');
        if (!u || (u[1] != 'l' && u[1] != 's') || u[2] != '_') return false;
        it->kind = u[1] == 'l' ? PH_PIN_CHOSEN : PH_PIN;
        it->pin = u[3] >= 'a' ? u[3] - 'a' + 1 : (u[3] - '0') * 10 + (u[4] - '0');
        return it->pin > 0 && it->pin < 40;
    }
    return false;
}

struct PhotoWalk { GuestCalls& g; std::vector<PhotoItem> out; int seen = 0; bool photo = false; };

void photo_walk(PhotoWalk& k, uint32_t parent, bool shown, int depth)
{
    uint32_t c = be32(vm_base + parent + s_ph.first);
    const size_t from = k.out.size();
    Rect words = {0, 0, 0, 0};
    int kids = 0;
    for (int n = 0; c && n < 64 && k.seen < 900 && readable(c, 0x260) && be32(vm_base + c + s_lb.parent_off) == parent; n++) {
        k.seen++; kids++;
        const char* cls = class_name(c);
        const bool vis = shown && (be32(vm_base + c + s_ph.flags) & s_ph.shown) == s_ph.shown && bef(vm_base + c + s_ph.alpha) > 0.02f;
        if (!strcmp(cls, "10mImageFace")) {
            const uint32_t nm = be32(vm_base + c + s_ph.image);
            PhotoItem it;
            if (nm && readable(nm, 64) && !memchr(vm_base + nm, 0, 12) && memchr(vm_base + nm, 0, 64) && photo_picture((const char*)vm_base + nm, &it)) {
                k.photo = true;
                if (it.kind == PH_MAP_CAMERA) { it.cos = bef(vm_base + c + s_ph.turn); it.sin = bef(vm_base + c + s_ph.turn + 4); }
                if (vis) { it.r = k.g.rect(c); if (rect_valid(it.r)) k.out.push_back(it); }
            }
        } else if (vis && !strcmp(cls, "9mTextFace")) {
            const Rect r = k.g.rect(c);
            if (rect_valid(r)) words = rect_valid(words) ? Rect{fminf(words.x0, r.x0), fminf(words.y0, r.y0), fmaxf(words.x1, r.x1), fmaxf(words.y1, r.y1)} : r;
        } else if (depth < 12 && (!strcmp(cls, "10mComposite") || !strcmp(cls, "5mHBox") || !strcmp(cls, "5mVBox") || !strcmp(cls, "5mSBox")))
            photo_walk(k, c, vis, depth + 1);
        c = be32(vm_base + c + s_lb.parent_off + 8);       /* the next one */
    }
    /* A button's words count as the button. */
    if (kids <= 5 && rect_valid(words))
        for (size_t i = from; i < k.out.size(); i++)
            if (k.out[i].kind == PH_BUTTON) {
                Rect& r = k.out[i].r;
                r = {fminf(r.x0, words.x0), fminf(r.y0, words.y0), fmaxf(r.x1, words.x1), fmaxf(r.y1, words.y1)};
            }
}

/* From the render hook, after a context was drawn. */
void photo_look(ppu_context* ctx, uint64_t toc, uint64_t sp, uint32_t rc)
{
    if (!photo_on() || rc_usable(rc)) return;
    const uint32_t root = be32(vm_base + rc + 0x1B4);
    if (!root || !readable(root, 0x260) || strcmp(class_name(root), "11mRootWindow")) return;
    static ULONGLONG next = 0;
    const ULONGLONG now = GetTickCount64();
    if (now < next) return;
    GuestCalls g(ctx, toc, sp);
    PhotoWalk k{g};
    photo_walk(k, root, true, 0);
    if (!k.photo) return;                       /* another context may still be one */
    next = now + 30;
    static int dbg = -1;
    if (dbg < 0) dbg = env_int("GT5P_MOUSE_PHOTO_DBG", 0);
    if (dbg) {
        static std::string was;
        std::string is;
        char b[96];
        for (const PhotoItem& i : k.out) { snprintf(b, sizeof b, " %d:%X:%d@%.0f,%.0f-%.0f,%.0f", i.kind, i.bits, i.pin, i.r.x0, i.r.y0, i.r.x1, i.r.y1); is += b; }
        static ULONGLONG said = 0;
        if (is != was && now - said > 500) { fprintf(stderr, "[mouse-photo] %llu %d widgets:%s\n", now, k.seen, is.c_str()); was = is; said = now; }
    }
    { std::lock_guard<std::mutex> l(s_ph_mu); s_ph_items.swap(k.out); }
    s_ph_seen.store(now, std::memory_order_relaxed);
}

/* The sticks, asked for by cellPad whenever the title reads port 0. The mouse asks for an amount of
 * turning, a stick gives a speed: what is owed is paid at the speed the stick has. Measured on the camera's
 * matrix: the speed is a straight line from 17.4/127 of the way to the end. Walking,
 * the end is 46.3 degrees a second, 1637 pixels of a 1920 pixel wide picture; in the viewfinder it goes with the
 * zoom, 428 pixels a second at every focal length. Up and down, the walking view only leans: 14 degrees at the
 * end, and back when the stick is let go. A photo that was taken goes with the stick in the same way, 960 pixels. */
struct PhotoSticks {
    std::mutex mu;
    ULONGLONG until = 0;                    /* the poll below lives */
    float lx = 0, ly = 0;                   /* W A S D, or the car's way on its map */
    float owe_x = 0, owe_y = 0;             /* looking around, seconds at full deflection */
    float owe_zoom = 0;                     /* with R1 */
    float roll = 0;                         /* Q / E held */
    float hold_x = 0, hold_y = 0;           /* where the stick itself is the place: the walking view's up and down, a taken photo */
    float out_x = 0, out_y = 0;             /* given last time */
    bool out_r1 = false;
    LARGE_INTEGER at{};
} s_ps;
constexpr float kStickRest = 0.137f;        /* below this the title takes the stick for centred */

float pay(float* owe, float given, float dt)
{
    const float was = *owe;
    *owe -= given * dt;
    if ((was > 0) != (*owe > 0)) *owe = 0;
    const float v = *owe / 0.033f;          /* over two pictures */
    return fabsf(v) < 0.015f ? 0.f : fminf(fmaxf(v, -1.f), 1.f);
}
unsigned char stick_byte(float v)
{
    if (fabsf(v) < 0.004f) return 128;
    const float d = kStickRest + (1.f - kStickRest) * fminf(fabsf(v), 1.f);
    return (unsigned char)(v < 0 ? 128.f - d * 128.f : 128.f + d * 127.f);
}

/* Returns 1 with st = lx, ly, rx, ry and the buttons to hold; 0: nothing of ours. */
int photo_sticks(unsigned char st[4], unsigned* buttons)
{
    std::lock_guard<std::mutex> l(s_ps.mu);
    LARGE_INTEGER t, f;
    QueryPerformanceCounter(&t); QueryPerformanceFrequency(&f);
    const float dt = s_ps.at.QuadPart ? fminf((float)(t.QuadPart - s_ps.at.QuadPart) / (float)f.QuadPart, 0.1f) : 0.f;
    s_ps.at = t;
    if (GetTickCount64() > s_ps.until) { s_ps.out_x = s_ps.out_y = 0; s_ps.owe_x = s_ps.owe_y = s_ps.owe_zoom = 0; s_ps.out_r1 = false; return 0; }
    const bool r1 = fabsf(s_ps.owe_zoom) > 0.002f || s_ps.roll != 0;    /* less than that no stick gives */
    if (!r1) s_ps.owe_zoom = 0;
    const bool same = r1 == s_ps.out_r1;
    float x, y;
    if (r1) {
        x = s_ps.roll;
        y = pay(&s_ps.owe_zoom, same ? s_ps.out_y : 0.f, dt);
    } else {
        x = pay(&s_ps.owe_x, same ? s_ps.out_x : 0.f, dt);
        y = pay(&s_ps.owe_y, same ? s_ps.out_y : 0.f, dt);
        if (s_ps.hold_x != 0) x = s_ps.hold_x;
        if (s_ps.hold_y != 0) y = s_ps.hold_y;
    }
    s_ps.out_x = x; s_ps.out_y = y; s_ps.out_r1 = r1;
    st[0] = stick_byte(s_ps.lx); st[1] = stick_byte(s_ps.ly);
    st[2] = stick_byte(x); st[3] = stick_byte(y);
    if (s_live.raw_x || s_live.raw_y) { st[2] = (unsigned char)(128 + s_live.raw_x); st[3] = (unsigned char)(128 + s_live.raw_y); }
    if (live_on()) {
        static int calls; static ULONGLONG since;
        calls++;
        if (const ULONGLONG n = GetTickCount64(); n - since > 5000) { fprintf(stderr, "[mouse-photo] pad read %d times in %llu ms\n", calls, n - since); calls = 0; since = n; }
    }
    *buttons = r1 || s_live.raw_r1 ? 1u << 11 : 0u;
    return 1;
}

struct PhotoMouse {
    bool on = false;                        /* a photo screen was up at the last look */
    bool lb = false, rb = false;            /* held */
    int press = -1;                         /* 0 left, 1 right: held since */
    bool drag = false, map = false;
    float from_x = 0, from_y = 0, last_x = 0, last_y = 0;
    float hold_x = 0, hold_y = 0;           /* as in PhotoSticks */
    POINT home{};                           /* where the cursor waits while it looks around */
    uint32_t bits = 0;                      /* button held now */
    ULONGLONG tap_until = 0, tap_next = 0;
    int pin = 0, pin_tries = 0, pin_was = 0;   /* on the way to a pin */
    ULONGLONG pin_at = 0, bare_at = 0;
    float value_x = 0; int value_tries = 0; float value_was = 0;   /* on the way to a value */
    int wheel = 0;
    ULONGLONG shown_at = 0;                 /* a button, a stick or a pin was on the screen */
    float bare_x = 0, bare_y = 0;           /* the cursor when a photo's buttons went */
    uint32_t after = 0; ULONGLONG after_at = 0;   /* the button to press once they are back */
} s_pm;

void photo_tap(uint32_t bits, ULONGLONG now, unsigned gap = 120)
{
    set_inject(bits);
    if (bits & (kCross | kCircle)) s_pm.hold_x = s_pm.hold_y = 0;       /* the next screen has the stick already */
    s_pm.bits = bits; s_pm.tap_until = now + 90; s_pm.tap_next = now + 90 + gap;
}

void photo_leave()
{
    if (!s_pm.on) return;
    if (s_pm.bits) set_inject(0);
    s_pm = PhotoMouse{};
    { std::lock_guard<std::mutex> l(s_ps.mu); s_ps.until = 0; s_ps.lx = s_ps.ly = s_ps.roll = s_ps.hold_x = s_ps.hold_y = 0; }
    for (int i = 0; i < 8; i++) g_pad_keyboard_hide[i] = 0;
}

void hide_key(int vk) { g_pad_keyboard_hide[(vk >> 5) & 7] |= 1u << (vk & 31); }

/* About every 16 ms; true: a photo screen is up and has the mouse. */
bool photo_poll(ULONGLONG now, HWND game, bool fg, bool testing, bool blocked, int dbg, CursorKind* cursor)
{
    const ULONGLONG seen = s_ph_seen.load(std::memory_order_relaxed);
    if (!photo_on() || !seen || now - seen > 300 || !fg || blocked) { photo_leave(); return false; }
    std::vector<PhotoItem> items;
    { std::lock_guard<std::mutex> l(s_ph_mu); items = s_ph_items; }
    if (!s_pm.on) {
        s_pm.on = true;
        if (s_p.mouse || s_p.wake_tap_until) give_back(false);
        s_p.rc = 0;
        if (dbg) fprintf(stderr, "[mouse-photo] %llu a photo screen has the mouse\n", now);
    }
    if (s_pm.bits && now >= s_pm.tap_until) { set_inject(0); s_pm.bits = 0; }

    uint32_t takes = 0;
    bool lstick = false, rstick = false, zoom = false;
    const PhotoItem *map = nullptr, *car = nullptr, *camera = nullptr, *chosen = nullptr, *finder = nullptr;
    float arrow_x = 0, arrow_y = 0; int arrows = 0, chosen_n = 0;
    for (const PhotoItem& i : items) {
        if (i.kind == PH_BUTTON) takes |= i.bits;
        if (i.kind == PH_LSTICK) lstick = true;
        if (i.kind == PH_RSTICK) rstick = true;
        if (i.kind == PH_ZOOM) zoom = true;
        if (i.kind == PH_MAP) map = &i;
        if (i.kind == PH_MAP_CAR) car = &i;
        if (i.kind == PH_MAP_CAMERA) camera = &i;
        if (i.kind == PH_FINDER) finder = &i;
        if (i.kind == PH_PIN_CHOSEN) { chosen = &i; chosen_n++; }
        if (i.kind == PH_VALUE_ARROW) { arrow_x += (i.r.x0 + i.r.x1) * 0.5f; arrow_y += (i.r.y0 + i.r.y1) * 0.5f; arrows++; }
    }
    if (takes || lstick || rstick || chosen || !s_pm.shown_at) s_pm.shown_at = now;
    /* The car's map lies over the viewfinder, whose buttons still count as shown. */
    if (map) { zoom = false; takes &= ~(kCross | 1u << 15 | 1u << 10); }
    /* A photo that was taken. The viewfinder's Select still counts as shown there. */
    const bool review = finder && !lstick && !zoom;
    if (review) takes &= ~1u;
    const bool bare = review && !(takes & (kCross | kCircle));     /* its line of buttons is gone; the next button only brings it back */
    if (!review) { s_pm.after = 0; if (s_pm.press < 0) s_pm.hold_x = s_pm.hold_y = 0; }
    if (chosen)                                                 /* "OK" stands left of its button, in another box */
        for (PhotoItem& i : items) if (i.kind == PH_BUTTON && i.bits == kCross) i.r.x0 -= 50.f;
    if (arrows) { arrow_x /= (float)arrows; arrow_y /= (float)arrows; }

    /* Keys. */
    static const struct { int vk; uint32_t bit; } kKeys[] = {{VK_SPACE, kCross}, {'F', 1u << 15}, {'C', 1u << 12}, {'V', 1u << 10}};
    static bool key_was[4];
    auto down = [&](int vk) { return live_on() ? s_live.keys[vk & 255] : (GetAsyncKeyState(vk) & 0x8000) != 0; };
    float lx = 0, ly = 0, roll = 0;
    const bool keys = pad_keyboard_enabled() != 0;
    for (int i = 0; i < 8; i++) if (!keys) g_pad_keyboard_hide[i] = 0;
    const bool film = now - s_pm.shown_at > 1000;               /* a place's film has no buttons on the screen */
    if (keys) for (int vk : {(int)'W', (int)'A', (int)'S', (int)'D', (int)'Q', (int)'E', (int)'F', (int)'C', (int)'V', VK_SPACE}) hide_key(vk);
    if (keys && lstick) {
        lx = (float)(down('D') - down('A')); ly = (float)(down('S') - down('W'));
        if (lx != 0 && ly != 0) { lx *= 0.7071f; ly *= 0.7071f; }
        if (down(VK_SHIFT)) { lx *= 0.25f; ly *= 0.25f; }
        if (zoom) roll = (float)(down('E') - down('Q'));
    }
    if (keys) {
        for (int i = 0; i < 4; i++) {
            const bool d = down(kKeys[i].vk);
            if (d && !key_was[i] && now >= s_pm.tap_next && ((takes & kKeys[i].bit) || (film && !i) || bare || chosen)) photo_tap(bare ? kUp : kKeys[i].bit, now);
            key_was[i] = d;
        }
    }

    /* The mouse. */
    POINT cp{};
    bool inside = true, lb = false, rb = false;
    float ux = 0, uy = 0, scale = 1.f;
    bool known = true;
    if (testing) {
        if (live_on()) {
            live_poll(now);
            known = s_live.known; ux = s_live.x; uy = s_live.y;
            lb = s_live.held || now < s_live.l_until; rb = now < s_live.r_until;
        } else known = false;
    } else {
        POINT sp;
        known = GetCursorPos(&sp) && ui_cursor(game, sp, &ux, &uy, &scale, &cp, &inside);
        if (known && inside && !s_pm.drag) {
            HWND under = WindowFromPoint(sp);
            if (under && under != game && !IsChild(game, under)) inside = false;
        }
        const bool swap = GetSystemMetrics(SM_SWAPBUTTON) != 0;
        lb = (GetAsyncKeyState(swap ? VK_RBUTTON : VK_LBUTTON) & 0x8000) != 0;
        rb = (GetAsyncKeyState(swap ? VK_LBUTTON : VK_RBUTTON) & 0x8000) != 0;
    }
    int wheel = rsx_d3d12_take_mouse_wheel() + s_live.wheel;
    (void)rsx_d3d12_take_mouse_hwheel();
    s_live.wheel = 0;
    float owe_x = 0, owe_y = 0, owe_zoom = 0;
    *cursor = CUR_ARROW;
    if (known) {
        const PhotoItem* over = nullptr;
        float near_by = 0;
        if (inside)
            for (const PhotoItem& i : items) {
                if (i.kind == PH_BUTTON && (i.bits & takes) && in_rect(i.r, ux, uy, 10.f)) { over = &i; near_by = 0; }
                if ((i.kind != PH_PIN && i.kind != PH_PIN_CHOSEN) || !in_rect(i.r, ux, uy, 2.f)) continue;
                /* Pins stand close together: the one whose head is nearest. */
                const float dx = ux - (i.r.x0 + i.r.x1) * 0.5f, dy = uy - (i.r.y0 * 0.6f + i.r.y1 * 0.4f), d = (dx * dx + dy * dy) / ((i.r.x1 - i.r.x0) * (i.r.x1 - i.r.x0));
                if (!over || d < near_by) { over = &i; near_by = d; }
            }
        const bool on_map = map && in_rect(map->r, ux, uy);
        const bool on_values = arrows && fabsf(uy - arrow_y) < 48.f && (!finder || (ux > finder->r.x0 && ux < finder->r.x1));
        if (over || (on_map && lstick) || on_values) *cursor = CUR_GLOW;
        const bool l_down = lb && !s_pm.lb, r_down = rb && !s_pm.rb;
        if (s_pm.press < 0 && inside && (l_down || r_down)) {
            s_pm.press = l_down ? 0 : 1;
            s_pm.drag = false;
            s_pm.map = l_down && on_map && lstick;
            s_pm.from_x = s_pm.last_x = ux; s_pm.from_y = s_pm.last_y = uy;
            s_pm.home = cp;
        }
        if (s_pm.press >= 0) {
            const bool held = s_pm.press ? rb : lb;
            if (held && !s_pm.map && (rstick || review) && !s_pm.drag && !(over && s_pm.press == 0) && fabsf(ux - s_pm.from_x) + fabsf(uy - s_pm.from_y) > 6.f) s_pm.drag = true;
            if (s_pm.drag) {
                /* Seconds at full deflection for a pixel of a 1080 line picture: the picture moves as far as the mouse. */
                static float speed = 0;
                if (speed == 0) speed = fmaxf((float)env_int("GT5P_MOUSE_PHOTO_SPEED", 100), 1.f) / 100.f;
                const float dx = (ux - s_pm.last_x) * speed, dy = (uy - s_pm.last_y) * speed;
                auto hold = [](float* h, float v) { *h = fminf(fmaxf(*h + v, -1.f), 1.f); };
                if (review) { hold(&s_pm.hold_x, -dx / 960.f); hold(&s_pm.hold_y, -dy / 600.f); }   /* pulled along, and stays there */
                else if (map) owe_x = dx / 428.f;
                else if (zoom) { owe_x = dx / 428.f; owe_y = dy / 428.f; }
                else { owe_x = dx / 1637.f; hold(&s_pm.hold_y, dy / 500.f); }
                *cursor = CUR_BLANK;
                if (!testing) {             /* the cursor stays, so there is no edge to run into */
                    POINT h = s_pm.home;
                    if ((cp.x != h.x || cp.y != h.y) && ClientToScreen(game, &h)) SetCursorPos(h.x, h.y);
                    ux = s_pm.from_x; uy = s_pm.from_y;
                }
            } else if (s_pm.map && held && car) {
                const float dx = ux - (car->r.x0 + car->r.x1) * 0.5f, dy = uy - (car->r.y0 + car->r.y1) * 0.5f, d = sqrtf(dx * dx + dy * dy);
                if (d > 4.f) {
                    /* The stick moves it as the camera sees it; the camera's cone on the map says how that lies. */
                    const float v = fminf(d / 30.f, 1.f) / d, c = camera ? camera->cos : 1.f, s = camera ? camera->sin : 0.f;
                    lx = (dx * c + dy * s) * v; ly = (dy * c - dx * s) * v;
                }
            }
            s_pm.last_x = ux; s_pm.last_y = uy;
            if (!held) {
                const int b = s_pm.press;
                const bool click = !s_pm.drag && !s_pm.map && fabsf(ux - s_pm.from_x) + fabsf(uy - s_pm.from_y) < 24.f;
                s_pm.press = -1; s_pm.drag = s_pm.map = false;
                if (click && now >= s_pm.tap_next) {
                    s_pm.pin = 0; s_pm.value_tries = 0;
                    if (b && bare) { s_pm.after = kCircle; s_pm.after_at = now; }
                    else if (b) photo_tap(kCircle, now);
                    else if (over && over->kind == PH_BUTTON) photo_tap(over->bits, now);
                    else if (over && over->kind == PH_PIN_CHOSEN) photo_tap(kCross, now);
                    else if (over) { s_pm.pin = over->pin; s_pm.pin_tries = 20; s_pm.pin_was = 0; }
                    else if (on_values) { s_pm.value_x = ux; s_pm.value_tries = 8; s_pm.value_was = 0; }
                    else if (rstick && lstick && (takes & kCross)) photo_tap(kCross, now);
                    else if (film) photo_tap(kCross, now);                  /* on to the map */
                    if (dbg) fprintf(stderr, "[mouse-photo] %llu %s click at %.0f,%.0f: buttons %X pin %d value %d\n", now, b ? "right" : "left", ux, uy, s_pm.bits, s_pm.pin, s_pm.value_tries);
                }
            }
        }
        if (bare) {
            if (!s_pm.bare_at) s_pm.bare_at = now;
            if (inside && now - s_pm.bare_at > (s_pm.after ? 100u : 900u) && now >= s_pm.tap_next && (s_pm.after || fabsf(ux - s_pm.bare_x) + fabsf(uy - s_pm.bare_y) > 12.f)) { photo_tap(kUp, now); s_pm.bare_at = now; }
        } else { s_pm.bare_at = 0; s_pm.bare_x = ux; s_pm.bare_y = uy; }
        s_pm.wheel += wheel;
        const int notches = s_pm.wheel / 120;
        if (notches && inside) {
            if (on_values) {
                if (now >= s_pm.tap_next) { photo_tap(notches > 0 ? kUp : kDown, now, 30); s_pm.wheel -= notches > 0 ? 120 : -120; }
            } else {
                s_pm.wheel = 0;
                if (zoom) owe_zoom = -(float)notches * 0.18f;
                else if (map) owe_x += (float)notches * 0.10f;
                else if (review) { s_pm.after = 1u << 12; s_pm.after_at = now; }
            }
        }
        if (abs(s_pm.wheel) > 1200) s_pm.wheel = 0;
    }
    s_pm.lb = lb; s_pm.rb = rb;

    if (s_pm.after && now - s_pm.after_at > 2500) s_pm.after = 0;
    if ((s_pm.after & takes) && now >= s_pm.tap_next) { photo_tap(s_pm.after, now); s_pm.after = 0; }

    /* On the way to a pin, or to a value: one step at a time, looking where it went. */
    if (s_pm.pin && now >= s_pm.tap_next && chosen && chosen_n == 1) {
        /* Right and Left take the next and the last number. The new pin grows before the old one is gone: only one
         * large pin, and another than before, is an answer. */
        if (chosen->pin == s_pm.pin || s_pm.pin_tries <= 0) s_pm.pin = 0;
        else if (chosen->pin != s_pm.pin_was || now - s_pm.pin_at > 1000) {
            s_pm.pin_was = chosen->pin; s_pm.pin_at = now; s_pm.pin_tries--;
            photo_tap(s_pm.pin > chosen->pin ? kRight : kLeft, now);
        }
    }
    if (s_pm.value_tries && now >= s_pm.tap_next) {
        const float off = s_pm.value_x - arrow_x;
        if (!arrows || fabsf(off) < 40.f || --s_pm.value_tries <= 0 || (s_pm.value_was != 0 && fabsf(off) >= fabsf(s_pm.value_was))) s_pm.value_tries = 0;
        else { s_pm.value_was = off; photo_tap(off > 0 ? kRight : kLeft, now, 60); }
    }

    {
        std::lock_guard<std::mutex> l(s_ps.mu);
        s_ps.until = now + 200;
        s_ps.lx = lx; s_ps.ly = ly; s_ps.roll = roll; s_ps.hold_x = s_pm.hold_x; s_ps.hold_y = s_pm.hold_y;
        auto add = [](float* owe, float v, float most) { *owe = fminf(fmaxf(*owe + v, -most), most); };
        add(&s_ps.owe_x, owe_x, 0.8f); add(&s_ps.owe_y, owe_y, 0.8f); add(&s_ps.owe_zoom, owe_zoom, 0.6f);
    }
    return true;
}

void photo_install()
{
    const char* e = getenv("GT5P_MOUSE_PHOTO_AT");
    unsigned v[6];
    if (!e || sscanf(e, "%x,%x,%x,%x,%x,%x", &v[0], &v[1], &v[2], &v[3], &v[4], &v[5]) != 6) return;
    s_ph = {v[0], v[1], v[2], v[3], v[4], v[5]};
    if (photo_on()) g_pad_stick_hook = photo_sticks;
}
