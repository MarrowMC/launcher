// The launcher's window without the desktop's own title, on Wayland and X11. Blood opens an ordinary
// window, asks for the system's title, and has no way to move, resize or put away a window. This asks
// for no title instead, and does what a title does: moving, resizing by the edges, a double click, and
// the desktop's menu for windows.
//
// Blood says nothing of its window to others. What it calls in libwayland-client and libxcb it calls
// by name, and a program's own function comes before a library's of that name. So the three below are
// found first, look at what is theirs to look at, and hand everything on to the library.
//
// The page draws the three keys, and says how large it and they are.
#define _GNU_SOURCE
#include <dlfcn.h>
#include <stdatomic.h>
#include <stdbool.h>
#include <stdint.h>
#include <stdlib.h>
#include <string.h>
#include <wayland-client.h>
#include <xcb/xcb.h>

// Of the protocols xdg-shell, xdg-decoration and cursor-shape, only the numbers used here.
enum { TOP_MENU = 4, TOP_MOVE = 5, TOP_RESIZE = 6, TOP_MAX = 9, TOP_UNMAX = 10, TOP_MIN = 13 };
enum { STATE_MAX = 1, STATE_FULL = 2, STATE_TILED_LEFT = 5, STATE_TILED_BOTTOM = 8 };
enum { DECO_SET_MODE = 1, DECO_OURS = 1 };
enum { SHAPE_SET = 1, SHAPE_ARROW = 1 };

typedef void (*Fn)(void);

enum { LEFT = 1, RIGHT = 2, TOP = 4, BOTTOM = 8 };
typedef enum { ON_PAGE, ON_STRIP, ON_EDGE } Zone;

static atomic_bool armed;
static float strip_pt, key_pt, extra_pt;
static float page_w, page_h, zoom = 1.0f, dots = 1.0f;
static bool is_max, is_full, is_tiled;
static int32_t free_w, free_h; // as large as the window was when it last stood free, on Wayland

// The pointer, in what the display server counts in.
static double px, py;
static Zone zone;
static int edges;
// A press on the strip that has not moved yet, and the one before it.
static bool held;
static double held_x, held_y;
static uint32_t held_serial;
static int16_t held_at_x, held_at_y; // on the X screen
static bool page_has; // the button went down on the page, which hears of all until it is up
static bool clicked;
static double click_x, click_y;
static uint32_t click_at;

#define MOVED 4.0
#define TWICE_MS 400u

uint32_t marrow_frame_done(void);

static float per_pt(bool x11) { return x11 ? dots : zoom; }

static Zone zone_at(double x, double y, bool x11, int *on) {
    float by = per_pt(x11);
    double w = page_w * by, h = page_h * by, one = by / (zoom > 0.0f ? zoom : 1.0f);
    *on = 0;
    if (w <= 0.0 || h <= 0.0 || is_full || !marrow_frame_done()) return ON_PAGE;
    double strip = strip_pt * by, keys = w - (3.0 * key_pt + extra_pt) * by, edge = 5.0 * one, corner = 14.0 * one;
    if (!is_max && !is_tiled) {
        // Over the keys and the strip the edge is thinner, or they would be hard to hit.
        double top = 3.0 * one;
        int e = 0;
        if (x < edge) e |= LEFT; else if (x >= w - edge) e |= RIGHT;
        if (y < top) e |= TOP; else if (y >= h - edge) e |= BOTTOM;
        if (e & (LEFT | RIGHT)) { if (y < corner) e |= TOP; else if (y >= h - corner) e |= BOTTOM; }
        if (e & (TOP | BOTTOM)) { if (x < corner) e |= LEFT; else if (x >= w - corner) e |= RIGHT; }
        // The key that closes reaches into its corner.
        if (e == (TOP | RIGHT) && x < w - edge && y >= top) e = 0;
        if (e) { *on = e; return ON_EDGE; }
    }
    return y < strip && x < keys ? ON_STRIP : ON_PAGE;
}

static bool is_twice(double x, double y, uint32_t at, double one) {
    double dx = x - click_x, dy = y - click_y, near = MOVED * one;
    bool yes = clicked && at - click_at <= TWICE_MS && dx * dx + dy * dy <= near * near;
    clicked = !yes;
    click_x = x; click_y = y; click_at = at;
    return yes;
}

static bool has_moved(double x, double y, double one) {
    double dx = x - held_x, dy = y - held_y, far = MOVED * one;
    return dx * dx + dy * dy > far * far;
}

// ---- Wayland

static struct wl_proxy *seat, *mouse, *top, *shapes, *shape;
static uint32_t enter_serial;
static bool deco_asked, deco_theirs, deco_told;
static int deco_waits; // how often the desktop has set up the window since we asked, and not answered

static struct wl_registry_listener reg_ours;
static const struct wl_registry_listener *reg_under;
static struct wl_pointer_listener ptr_ours;
static const struct wl_pointer_listener *ptr_under;
static Fn top_ours[8], deco_ours[2];
static const Fn *top_under, *deco_under;
static void *top_data;

static const struct wl_interface shape_iface;
static const struct wl_interface *shape_new[] = { &shape_iface, &wl_pointer_interface };
static const struct wl_interface *shape_none[] = { NULL, NULL };
static const struct wl_message shapes_asks[] = { { "destroy", "", NULL }, { "get_pointer", "no", shape_new }, { "get_tablet_tool_v2", "no", shape_none } };
static const struct wl_message shape_asks[] = { { "destroy", "", NULL }, { "set_shape", "uu", shape_none } };
static const struct wl_interface shapes_iface = { "wp_cursor_shape_manager_v1", 1, 3, shapes_asks, 0, NULL };
static const struct wl_interface shape_iface = { "wp_cursor_shape_device_v1", 1, 2, shape_asks, 0, NULL };

#define ASK(p, op, ...) wl_proxy_marshal_flags((p), (op), NULL, wl_proxy_get_version(p), 0, ##__VA_ARGS__)

static void wl_point(uint32_t kind) {
    if (!shapes || !mouse) return;
    if (!shape) shape = wl_proxy_marshal_flags(shapes, 1, &shape_iface, wl_proxy_get_version(shapes), 0, NULL, mouse);
    if (shape) ASK(shape, SHAPE_SET, enter_serial, kind);
}

static uint32_t wl_edge_shape(int e) {
    switch (e) {
        case LEFT: case RIGHT: return 26;                         // ew_resize
        case TOP: case BOTTOM: return 27;                         // ns_resize
        case TOP | RIGHT: case BOTTOM | LEFT: return 28;          // nesw_resize
        default: return 29;                                       // nwse_resize
    }
}

static uint32_t wl_edge(int e) {
    return (e & TOP ? 1u : 0u) | (e & BOTTOM ? 2u : 0u) | (e & LEFT ? 4u : 0u) | (e & RIGHT ? 8u : 0u);
}

static void ptr_enter(void *d, struct wl_pointer *p, uint32_t serial, struct wl_surface *s, wl_fixed_t x, wl_fixed_t y) {
    enter_serial = serial;
    held = page_has = false;
    px = wl_fixed_to_double(x); py = wl_fixed_to_double(y);
    zone = zone_at(px, py, false, &edges);
    if (zone != ON_PAGE) x = y = wl_fixed_from_int(-1);
    ptr_under->enter(d, p, serial, s, x, y);
    if (zone == ON_EDGE) wl_point(wl_edge_shape(edges));
}

static void ptr_leave(void *d, struct wl_pointer *p, uint32_t serial, struct wl_surface *s) {
    held = page_has = false;
    zone = ON_PAGE;
    ptr_under->leave(d, p, serial, s);
}

static void ptr_motion(void *d, struct wl_pointer *p, uint32_t t, wl_fixed_t x, wl_fixed_t y) {
    px = wl_fixed_to_double(x); py = wl_fixed_to_double(y);
    if (page_has) { ptr_under->motion(d, p, t, x, y); return; }
    if (held) {
        if (!has_moved(px, py, 1.0)) return;
        held = clicked = false;
        if (top && seat) ASK(top, TOP_MOVE, seat, held_serial);
        return;
    }
    Zone was = zone;
    zone = zone_at(px, py, false, &edges);
    if (zone == ON_EDGE) wl_point(wl_edge_shape(edges)); else if (was == ON_EDGE) wl_point(SHAPE_ARROW);
    // To the page, a pointer on the strip or on an edge has left.
    if (zone == ON_PAGE) ptr_under->motion(d, p, t, x, y);
    else if (was == ON_PAGE) ptr_under->motion(d, p, t, wl_fixed_from_int(-1), wl_fixed_from_int(-1));
}

static void ptr_button(void *d, struct wl_pointer *p, uint32_t serial, uint32_t t, uint32_t button, uint32_t state) {
    bool down = state == WL_POINTER_BUTTON_STATE_PRESSED, left = button == 0x110u, right = button == 0x111u;
    if (left && !down) {
        bool to_page = page_has;
        held = page_has = false;
        if (to_page) ptr_under->button(d, p, serial, t, button, state);
        return;
    }
    if (down && !page_has && top && seat) {
        zone = zone_at(px, py, false, &edges);
        if (left && zone == ON_EDGE) { ASK(top, TOP_RESIZE, seat, serial, wl_edge(edges)); return; }
        if (left && zone == ON_STRIP) {
            if (is_twice(px, py, t, 1.0)) { ASK(top, is_max ? TOP_UNMAX : TOP_MAX); return; }
            held = true;
            held_x = px; held_y = py; held_serial = serial;
            return;
        }
        if (right && zone == ON_STRIP) { ASK(top, TOP_MENU, seat, serial, (int32_t)px, (int32_t)py); return; }
    }
    if (left) page_has = true;
    ptr_under->button(d, p, serial, t, button, state);
}

static void top_configure(void *d, struct wl_proxy *t, int32_t w, int32_t h, struct wl_array *states) {
    bool max = false, full = false, tiled = false;
    const uint32_t *s = states->data;
    for (size_t i = 0; i < states->size / sizeof(*s); i++) {
        if (s[i] == STATE_MAX) max = true;
        if (s[i] == STATE_FULL) full = true;
        if (s[i] >= STATE_TILED_LEFT && s[i] <= STATE_TILED_BOTTOM) tiled = true;
    }
    bool was_free = !is_max && !is_full && !is_tiled, now_free = !max && !full && !tiled;
    if (was_free && !now_free) { free_w = (int32_t)(page_w * zoom + 0.5f); free_h = (int32_t)(page_h * zoom + 0.5f); }
    // Without a size, the desktop leaves it to the window to be as it was. Blood would stay as large.
    if (!was_free && now_free && w <= 0 && h <= 0) { w = free_w; h = free_h; }
    is_max = max; is_full = full; is_tiled = tiled;
    if (deco_asked && !deco_told && ++deco_waits > 1) deco_theirs = true;
    ((void (*)(void *, struct wl_proxy *, int32_t, int32_t, struct wl_array *))top_under[0])(d, t, w, h, states);
}

static void top_configure_bounds(void *d, struct wl_proxy *t, int32_t w, int32_t h) {
    (void)d; (void)t; (void)w; (void)h;
}

static void top_wm_capabilities(void *d, struct wl_proxy *t, struct wl_array *caps) {
    (void)d; (void)t; (void)caps;
}

// Blood asks for the system's title. The answer to that is the moment to ask for none, before the
// window is seen. A desktop that keeps its own says that, or nothing, and the page draws no keys.
static void deco_configure(void *d, struct wl_proxy *deco, uint32_t mode) {
    ((void (*)(void *, struct wl_proxy *, uint32_t))deco_under[0])(d, deco, mode);
    if (mode == DECO_OURS || deco_asked) { deco_told = true; deco_theirs = mode != DECO_OURS; return; }
    deco_asked = true;
    ASK(deco, DECO_SET_MODE, (uint32_t)DECO_OURS);
}

static void reg_global(void *d, struct wl_registry *r, uint32_t name, const char *iface, uint32_t version) {
    if (!shapes && strcmp(iface, shapes_iface.name) == 0)
        shapes = wl_proxy_marshal_flags((struct wl_proxy *)r, WL_REGISTRY_BIND, &shapes_iface, 1, 0, name, shapes_iface.name, 1u, NULL);
    reg_under->global(d, r, name, iface, version);
}

int wl_proxy_add_listener(struct wl_proxy *p, void (**with)(void), void *data) {
    static _Atomic(void *) found;
    void *real = atomic_load(&found);
    if (!real) atomic_store(&found, real = dlsym(RTLD_NEXT, "wl_proxy_add_listener"));
    if (!real) return -1;
    if (atomic_load(&armed) && with) {
        const char *of = wl_proxy_get_class(p);
        if (strcmp(of, "wl_registry") == 0 && !reg_under) {
            reg_under = (const void *)with;
            reg_ours = *reg_under;
            reg_ours.global = reg_global;
            with = (void *)&reg_ours;
        } else if (strcmp(of, "wl_seat") == 0) {
            seat = p;
        } else if (strcmp(of, "wl_pointer") == 0) {
            // One that is plugged in again is a new one.
            if (shape) { wl_proxy_marshal_flags(shape, 0, NULL, 1, WL_MARSHAL_FLAG_DESTROY); shape = NULL; }
            mouse = p;
            ptr_under = (const void *)with;
            ptr_ours = *ptr_under;
            ptr_ours.enter = ptr_enter;
            ptr_ours.leave = ptr_leave;
            ptr_ours.motion = ptr_motion;
            ptr_ours.button = ptr_button;
            with = (void *)&ptr_ours;
        } else if (strcmp(of, "xdg_toplevel") == 0) {
            uint32_t ver = wl_proxy_get_version(p);
            top = p;
            top_data = data;
            top_under = (const Fn *)with;
            // Forward configure_bounds (v4) and wm_capabilities (v5) when bound, or install no-ops
            // so libwayland-client never dispatches a NULL slot.
            top_ours[0] = (Fn)top_configure;
            top_ours[1] = top_under[1];
            top_ours[2] = ver >= 4u && top_under[2] ? top_under[2] : (Fn)top_configure_bounds;
            top_ours[3] = ver >= 5u && top_under[3] ? top_under[3] : (Fn)top_wm_capabilities;
            deco_asked = deco_theirs = deco_told = false;
            deco_waits = 0;
            with = top_ours;
        } else if (strcmp(of, "zxdg_toplevel_decoration_v1") == 0) {
            deco_under = (const Fn *)with;
            deco_ours[0] = (Fn)deco_configure;
            with = deco_ours;
        }
    }
    return ((int (*)(struct wl_proxy *, void (**)(void), void *))real)(p, with, data);
}

// ---- X11

static xcb_connection_t *x;
static xcb_window_t win, root;
static xcb_atom_t a_state, a_maxv, a_maxh, a_full, a_move, a_change, a_menu, a_protocols, a_delete;
static bool x_ours, x_menu;
static xcb_cursor_t x_cursors[16];

static xcb_atom_t atom_on(xcb_connection_t *c, const char *name) {
    xcb_intern_atom_reply_t *r = xcb_intern_atom_reply(c, xcb_intern_atom(c, 0, (uint16_t)strlen(name), name), NULL);
    xcb_atom_t a = r ? r->atom : XCB_ATOM_NONE;
    free(r);
    return a;
}

static xcb_atom_t atom(const char *name) { return atom_on(x, name); }

static xcb_get_property_reply_t *atoms_of_on(xcb_connection_t *c, xcb_window_t w, xcb_atom_t what, uint32_t *n) {
    xcb_get_property_reply_t *r = xcb_get_property_reply(c, xcb_get_property(c, 0, w, what, XCB_ATOM_ATOM, 0, 1024), NULL);
    *n = r && r->format == 32 ? (uint32_t)xcb_get_property_value_length(r) / 4u : 0u;
    return r;
}

static xcb_get_property_reply_t *atoms_of(xcb_window_t w, xcb_atom_t what, uint32_t *n) {
    return atoms_of_on(x, w, what, n);
}

static void x_states(void) {
    uint32_t n;
    bool v = false, h = false, full = false;
    xcb_get_property_reply_t *r = atoms_of(win, a_state, &n);
    const xcb_atom_t *a = r ? xcb_get_property_value(r) : NULL;
    for (uint32_t i = 0; i < n; i++) {
        if (a[i] == a_maxv) v = true;
        if (a[i] == a_maxh) h = true;
        if (a[i] == a_full) full = true;
    }
    free(r);
    is_max = v && h;
    is_full = full;
    is_tiled = v != h;
}

static void x_tell(xcb_window_t to, uint32_t mask, xcb_atom_t what, uint32_t a, uint32_t b, uint32_t c, uint32_t d, uint32_t e) {
    xcb_client_message_event_t m = { .response_type = XCB_CLIENT_MESSAGE, .format = 32, .window = win, .type = what };
    m.data.data32[0] = a; m.data.data32[1] = b; m.data.data32[2] = c; m.data.data32[3] = d; m.data.data32[4] = e;
    xcb_send_event(x, 0, to, mask, (const char *)&m);
    xcb_flush(x);
}

#define TO_DESKTOP (XCB_EVENT_MASK_SUBSTRUCTURE_REDIRECT | XCB_EVENT_MASK_SUBSTRUCTURE_NOTIFY)

static void x_max(void) { x_tell(root, TO_DESKTOP, a_state, 2, a_maxv, a_maxh, 1, 0); }

// The button is still down, and the window manager can only follow a pointer that nobody else holds.
static void x_drag(int16_t at_x, int16_t at_y, uint32_t how, xcb_timestamp_t t) {
    xcb_ungrab_pointer(x, t);
    x_tell(root, TO_DESKTOP, a_move, (uint32_t)(int32_t)at_x, (uint32_t)(int32_t)at_y, how, 1, 1);
}

static uint32_t x_edge(int e) {
    switch (e) {
        case TOP | LEFT: return 0;
        case TOP: return 1;
        case TOP | RIGHT: return 2;
        case RIGHT: return 3;
        case BOTTOM | RIGHT: return 4;
        case BOTTOM: return 5;
        case BOTTOM | LEFT: return 6;
        default: return 7;
    }
}

// From the X server's own font of cursors, as Blood's. 0 is the arrow the desktop has.
static void x_point(int e) {
    static const uint16_t glyphs[16] = {
        [LEFT] = 70, [RIGHT] = 96, [TOP] = 138, [BOTTOM] = 16,
        [TOP | LEFT] = 134, [TOP | RIGHT] = 136, [BOTTOM | LEFT] = 12, [BOTTOM | RIGHT] = 14,
    };
    uint32_t c = XCB_CURSOR_NONE;
    if (e) {
        if (!x_cursors[e]) {
            xcb_font_t font = xcb_generate_id(x);
            xcb_open_font(x, font, 6, "cursor");
            x_cursors[e] = xcb_generate_id(x);
            xcb_create_glyph_cursor(x, x_cursors[e], font, font, glyphs[e], glyphs[e] + 1u, 0, 0, 0, 0xFFFF, 0xFFFF, 0xFFFF);
            xcb_close_font(x, font);
        }
        c = x_cursors[e];
    }
    xcb_change_window_attributes(x, win, XCB_CW_CURSOR, &c);
    xcb_flush(x);
}

// Whether an event is the frame's alone, and the page never hears of it.
static bool x_takes(xcb_generic_event_t *ev) {
    double one = dots / (zoom > 0.0f ? zoom : 1.0f);
    switch (ev->response_type & 0x7F) {
        case XCB_PROPERTY_NOTIFY: {
            const xcb_property_notify_event_t *n = (const void *)ev;
            if (n->window == win && n->atom == a_state) x_states();
            return false;
        }
        case XCB_LEAVE_NOTIFY:
            if (!page_has && !held) zone = ON_PAGE;
            return false;
        case XCB_MOTION_NOTIFY: {
            xcb_motion_notify_event_t *m = (void *)ev;
            px = m->event_x; py = m->event_y;
            if (page_has) return false;
            if (held) {
                if (!has_moved(px, py, one)) return true;
                held = clicked = false;
                x_drag(held_at_x, held_at_y, 8, m->time);
                return true;
            }
            Zone was = zone;
            int had = edges;
            zone = zone_at(px, py, true, &edges);
            if (zone == ON_EDGE) { if (was != ON_EDGE || had != edges) x_point(edges); } else if (was == ON_EDGE) x_point(0);
            if (zone == ON_PAGE) return false;
            // To the page, a pointer on the strip or on an edge has left.
            m->event_x = m->event_y = (int16_t)(-dots - 1.0f);
            return was != ON_PAGE;
        }
        case XCB_BUTTON_PRESS: {
            const xcb_button_press_event_t *b = (const void *)ev;
            px = b->event_x; py = b->event_y;
            if (page_has || (b->detail != 1 && b->detail != 3)) return false;
            zone = zone_at(px, py, true, &edges);
            if (b->detail == 3) {
                if (zone != ON_STRIP || !x_menu) return false;
                xcb_ungrab_pointer(x, b->time);
                x_tell(root, TO_DESKTOP, a_menu, 0, (uint32_t)(int32_t)b->root_x, (uint32_t)(int32_t)b->root_y, 0, 0);
                return true;
            }
            if (zone == ON_EDGE) { x_drag(b->root_x, b->root_y, x_edge(edges), b->time); return true; }
            if (zone == ON_STRIP) {
                if (is_twice(px, py, b->time, one)) { x_max(); return true; }
                held = true;
                held_x = px; held_y = py;
                held_at_x = b->root_x; held_at_y = b->root_y;
                return true;
            }
            page_has = true;
            return false;
        }
        case XCB_BUTTON_RELEASE: {
            const xcb_button_release_event_t *b = (const void *)ev;
            if (b->detail != 1) return false;
            bool to_page = page_has;
            held = page_has = false;
            return !to_page;
        }
    }
    return false;
}

xcb_generic_event_t *xcb_poll_for_event(xcb_connection_t *c) {
    static _Atomic(void *) found;
    void *real = atomic_load(&found);
    if (!real) atomic_store(&found, real = dlsym(RTLD_NEXT, "xcb_poll_for_event"));
    if (!real) return NULL;
    for (;;) {
        xcb_generic_event_t *ev = ((xcb_generic_event_t *(*)(xcb_connection_t *))real)(c);
        if (!ev || !x_ours || c != x || !x_takes(ev)) return ev;
        free(ev);
    }
}

// Only latch onto a managed top-level application window, and only where the desktop moves a window
// when it is asked to. Without that, its own title stays.
static void x_dress(xcb_connection_t *c, xcb_window_t w) {
    xcb_get_window_attributes_cookie_t ac = xcb_get_window_attributes(c, w);
    xcb_query_tree_cookie_t tc = xcb_query_tree(c, w);
    xcb_get_window_attributes_reply_t *attr = xcb_get_window_attributes_reply(c, ac, NULL);
    xcb_query_tree_reply_t *tree = xcb_query_tree_reply(c, tc, NULL);
    bool top_level = attr && !attr->override_redirect && attr->_class == XCB_WINDOW_CLASS_INPUT_OUTPUT
        && tree && tree->root != XCB_WINDOW_NONE && tree->parent == tree->root;
    uint32_t ev_mask = attr ? attr->your_event_mask : 0u;
    xcb_window_t rwin = tree ? tree->root : XCB_WINDOW_NONE;
    free(attr);
    free(tree);
    if (!top_level) return;

    // Skip bare helper windows (such as GPU/WSI or input-method probes) that do not advertise
    // WM_DELETE_WINDOW, which the launcher's main window sets before mapping and our close key uses.
    xcb_atom_t protocols = atom_on(c, "WM_PROTOCOLS");
    xcb_atom_t del = atom_on(c, "WM_DELETE_WINDOW");
    if (protocols == XCB_ATOM_NONE || del == XCB_ATOM_NONE) return;
    uint32_t n;
    bool can_close = false;
    xcb_get_property_reply_t *pr = atoms_of_on(c, w, protocols, &n);
    const xcb_atom_t *pa = pr ? xcb_get_property_value(pr) : NULL;
    for (uint32_t i = 0; i < n; i++) {
        if (pa[i] == del) { can_close = true; break; }
    }
    free(pr);
    if (!can_close) return;

    // Check _NET_SUPPORTED on the local connection and root before latching any globals, so a
    // window mapped before the window manager advertises _NET_WM_MOVERESIZE does not block retries.
    xcb_atom_t supported = atom_on(c, "_NET_SUPPORTED");
    xcb_atom_t move = atom_on(c, "_NET_WM_MOVERESIZE");
    if (supported == XCB_ATOM_NONE || move == XCB_ATOM_NONE) return;
    xcb_atom_t menu = atom_on(c, "_GTK_SHOW_WINDOW_MENU");
    bool has_move = false, has_menu = false;
    xcb_get_property_reply_t *r = atoms_of_on(c, rwin, supported, &n);
    const xcb_atom_t *a = r ? xcb_get_property_value(r) : NULL;
    for (uint32_t i = 0; i < n; i++) {
        if (a[i] == move) has_move = true;
        if (menu != XCB_ATOM_NONE && a[i] == menu) has_menu = true;
    }
    free(r);
    if (!has_move) return;

    x = c;
    win = w;
    root = rwin;
    a_protocols = protocols;
    a_delete = del;
    a_move = move;
    a_menu = menu;
    a_state = atom("_NET_WM_STATE");
    a_maxv = atom("_NET_WM_STATE_MAXIMIZED_VERT");
    a_maxh = atom("_NET_WM_STATE_MAXIMIZED_HORZ");
    a_full = atom("_NET_WM_STATE_FULLSCREEN");
    a_change = atom("WM_CHANGE_STATE");
    x_menu = has_menu;
    x_ours = true;
    // Ensure _NET_WM_STATE updates arrive even if the caller did not select PropertyChangeMask.
    if (!(ev_mask & XCB_EVENT_MASK_PROPERTY_CHANGE)) {
        uint32_t want = ev_mask | XCB_EVENT_MASK_PROPERTY_CHANGE;
        xcb_change_window_attributes(x, w, XCB_CW_EVENT_MASK, &want);
    }
    // Motif's hints, which every desktop reads: of the five, the second bit says that the third counts.
    const uint32_t none[5] = { 2, 0, 0, 0, 0 };
    xcb_atom_t hints = atom("_MOTIF_WM_HINTS");
    xcb_change_property(x, XCB_PROP_MODE_REPLACE, w, hints, hints, 32, 5, none);
    if (a_state != XCB_ATOM_NONE) x_states();
}

xcb_void_cookie_t xcb_map_window(xcb_connection_t *c, xcb_window_t w) {
    static _Atomic(void *) found;
    void *real = atomic_load(&found);
    if (!real) atomic_store(&found, real = dlsym(RTLD_NEXT, "xcb_map_window"));
    if (!real) return (xcb_void_cookie_t){ 0 };
    if (atomic_load(&armed) && !win) x_dress(c, w);
    return ((xcb_void_cookie_t (*)(xcb_connection_t *, xcb_window_t))real)(c, w);
}

// ---- What the launcher calls

// Before the window opens. The strip's height and a key's width are in points.
void marrow_frame_begin(float strip, float key) {
    strip_pt = strip;
    key_pt = key;
    atomic_store(&armed, true);
}

// Whether the window has our own frame. A desktop may change its mind about that.
uint32_t marrow_frame_done(void) { return x_ours || (top && !deco_theirs); }

// How large the page is in points, how much larger than usual it is drawn, and how many of the
// screen's dots make a point.
void marrow_frame_page(float w, float h, float by, float per) {
    page_w = w;
    page_h = h;
    if (by > 0.0f) zoom = by;
    if (per > 0.0f) dots = per;
}

// Extra width in points, left of the three keys, that belongs to the page rather than the drag strip.
void marrow_frame_reserve(float extra) { extra_pt = extra > 0.0f ? extra : 0.0f; }

// 1 for as large as the screen, 2 for a window that shares its edges with others or fills the screen.
uint32_t marrow_frame_is_full(void) { return (is_max ? 1u : 0u) | (is_max || is_full || is_tiled ? 2u : 0u); }

// 0 puts it away, 1 makes it as large as the screen or as it was, 2 closes it.
void marrow_frame_do(uint32_t what) {
    if (x_ours) {
        if (what == 0) x_tell(root, TO_DESKTOP, a_change, 3, 0, 0, 0, 0);
        else if (what == 1) x_max();
        else x_tell(win, XCB_EVENT_MASK_NO_EVENT, a_protocols, a_delete, XCB_CURRENT_TIME, 0, 0, 0);
    } else if (top) {
        if (what == 0) ASK(top, TOP_MIN);
        else if (what == 1) ASK(top, is_max ? TOP_UNMAX : TOP_MAX);
        else ((void (*)(void *, struct wl_proxy *))top_under[1])(top_data, top);
    }
}
