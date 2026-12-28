// The launcher's window without Windows' own title. Blood opens an ordinary window. This gives the
// room of its title back to the page, and keeps all that Windows does with a title: moving,
// snapping, a double click, the system menu, and the choice of layouts over the middle key.
//
// The page draws the three keys, and says how large they are.
#include <windows.h>
#include <windowsx.h>
#include <shellapi.h>
#include <stdint.h>
#include <wchar.h>

static HWND held;
static WNDPROC under;
static HHOOK birth;
static float zoom = 1.0f;
static float strip_pt;
static float key_pt;
static float extra_pt;
static BOOL seen;
static BOOL on_key;

static UINT dpi_of(HWND w) {
    UINT dpi = GetDpiForWindow(w);
    return dpi < 48u ? 96u : dpi;
}

static float scale_of(HWND w) { return zoom * (float)dpi_of(w) / 96.0f; }

// Full screen takes the title's style away, and then there is nothing to do.
static BOOL has_title(HWND w) { return (GetWindowLongPtrW(w, GWL_STYLE) & WS_CAPTION) == WS_CAPTION; }

static int edge_of(HWND w) {
    UINT dpi = dpi_of(w);
    return GetSystemMetricsForDpi(SM_CXPADDEDBORDER, dpi) + GetSystemMetricsForDpi(SM_CYSIZEFRAME, dpi);
}

// How much taller Blood makes the window than its page, for a title that is not there.
static int title_of(HWND w) {
    RECT r = { 0, 0, 0, 0 };
    AdjustWindowRectExForDpi(&r, (DWORD)GetWindowLongPtrW(w, GWL_STYLE), FALSE, (DWORD)GetWindowLongPtrW(w, GWL_EXSTYLE), dpi_of(w));
    return -r.top;
}

// A taskbar that hides itself comes back when the pointer reaches its edge, so a large window leaves
// it a line there.
static BOOL bar_hides(HWND w, UINT side) {
    MONITORINFO m = { .cbSize = sizeof(m) };
    if (!GetMonitorInfoW(MonitorFromWindow(w, MONITOR_DEFAULTTONEAREST), &m)) return FALSE;
    APPBARDATA a = { .cbSize = sizeof(a), .uEdge = side, .rc = m.rcMonitor };
    return SHAppBarMessage(ABM_GETAUTOHIDEBAREX, &a) != 0;
}

static LRESULT part_at(HWND w, LPARAM at) {
    POINT p = { GET_X_LPARAM(at), GET_Y_LPARAM(at) };
    RECT c;
    if (!ScreenToClient(w, &p) || !GetClientRect(w, &c)) return HTCLIENT;
    float s = scale_of(w);
    int strip = (int)(strip_pt * s + 0.5f), key = (int)(key_pt * s + 0.5f), extra = (int)(extra_pt * s + 0.5f), edge = edge_of(w);
    if (p.y < 0 || p.y >= strip) return HTCLIENT;
    if (!IsZoomed(w) && p.y < edge / 2) return p.x < edge ? HTTOPLEFT : p.x >= c.right - edge ? HTTOPRIGHT : HTTOP;
    if (p.x >= c.right - key || (p.x >= c.right - 3 * key && p.x < c.right - 2 * key)) return HTCLIENT;
    // Windows 11 shows its layouts over what says that it is this key.
    if (p.x >= c.right - 2 * key) return HTMAXBUTTON;
    if (extra > 0 && p.x >= c.right - 3 * key - extra) return HTCLIENT;
    return HTCAPTION;
}

static LPARAM inside(HWND w, LPARAM at) {
    POINT p = { GET_X_LPARAM(at), GET_Y_LPARAM(at) };
    if (!ScreenToClient(w, &p)) return MAKELPARAM(-1, -1);
    return MAKELPARAM(p.x, p.y);
}

static LRESULT CALLBACK framed(HWND w, UINT msg, WPARAM wp, LPARAM lp) {
    switch (msg) {
        case WM_NCCALCSIZE: {
            if (!wp || !has_title(w)) break;
            RECT *r = &((NCCALCSIZE_PARAMS *)lp)->rgrc[0];
            LONG top = r->top;
            LRESULT said = CallWindowProcW(under, w, msg, wp, lp);
            if (said != 0) return said;
            r->top = top;
            if (IsZoomed(w)) {
                r->top += edge_of(w);
                if (bar_hides(w, ABE_TOP)) r->top += 2;
                if (bar_hides(w, ABE_BOTTOM)) r->bottom -= 2;
                if (bar_hides(w, ABE_LEFT)) r->left += 2;
                if (bar_hides(w, ABE_RIGHT)) r->right -= 2;
            }
            return 0;
        }
        case WM_NCHITTEST: {
            LRESULT said = CallWindowProcW(under, w, msg, wp, lp);
            return said == HTCLIENT && has_title(w) ? part_at(w, lp) : said;
        }
        // The page draws the middle key too, so it hears of the pointer there as anywhere else.
        case WM_NCMOUSEMOVE:
            if (wp == HTMAXBUTTON) {
                TRACKMOUSEEVENT t = { .cbSize = sizeof(t), .dwFlags = TME_LEAVE | TME_NONCLIENT, .hwndTrack = w };
                on_key = TRUE;
                CallWindowProcW(under, w, WM_MOUSEMOVE, 0, inside(w, lp));
                TrackMouseEvent(&t);
                return 0;
            }
            if (on_key) {
                on_key = FALSE;
                // Moving onto the top resize edge still sits inside the key's rect, so clear hover.
                CallWindowProcW(under, w, WM_MOUSEMOVE, 0, MAKELPARAM(-1, -1));
            }
            break;
        // Blood says nothing to the page when the pointer leaves it, and a key would stay lit. So the
        // pointer is said to be off the page: first, since Blood asks to hear of leaving once more at
        // any move after it. While it is on the middle key, that is no part of the page to Windows,
        // which says at once that it has left.
        case WM_MOUSELEAVE:
            if (!on_key && GetCapture() != w) CallWindowProcW(under, w, WM_MOUSEMOVE, 0, MAKELPARAM(-1, -1));
            break;
        case WM_NCMOUSELEAVE:
            if (on_key) {
                on_key = FALSE;
                CallWindowProcW(under, w, WM_MOUSEMOVE, 0, MAKELPARAM(-1, -1));
            }
            break;
        case WM_MOUSEMOVE:
            on_key = FALSE;
            break;
        case WM_NCLBUTTONDOWN:
        case WM_NCLBUTTONDBLCLK:
            if (wp != HTMAXBUTTON) break;
            on_key = FALSE;
            CallWindowProcW(under, w, WM_LBUTTONDOWN, MK_LBUTTON, inside(w, lp));
            return 0;
        case WM_NCLBUTTONUP:
            if (wp != HTMAXBUTTON) break;
            CallWindowProcW(under, w, WM_LBUTTONUP, 0, inside(w, lp));
            return 0;
        case WM_GETMINMAXINFO: {
            LRESULT said = CallWindowProcW(under, w, msg, wp, lp);
            // Blood asks for the smallest page at the scale things are drawn at now. In a small window
            // that is always the usual one, and a large one has to get back to its size from before.
            MINMAXINFO *m = (MINMAXINFO *)lp;
            RECT r = { 0, 0, 0, 0 };
            if (!has_title(w)) return said;
            AdjustWindowRectExForDpi(&r, (DWORD)GetWindowLongPtrW(w, GWL_STYLE), FALSE, (DWORD)GetWindowLongPtrW(w, GWL_EXSTYLE), dpi_of(w));
            LONG wide = r.right - r.left, tall = r.bottom - r.top;
            if (m->ptMinTrackSize.x > wide) m->ptMinTrackSize.x = wide + (LONG)((float)(m->ptMinTrackSize.x - wide) / zoom + 0.5f);
            if (m->ptMinTrackSize.y > tall) m->ptMinTrackSize.y = r.bottom + (LONG)((float)(m->ptMinTrackSize.y - tall) / zoom + 0.5f);
            return said;
        }
        case WM_SHOWWINDOW:
            // Before anybody sees it, the window gets the height that was asked for.
            if (wp && !seen && has_title(w)) {
                RECT r;
                seen = TRUE;
                if (GetWindowRect(w, &r)) SetWindowPos(w, NULL, 0, 0, r.right - r.left, r.bottom - r.top - title_of(w), SWP_NOMOVE | SWP_NOZORDER | SWP_NOACTIVATE | SWP_FRAMECHANGED);
            }
            break;
        case WM_NCDESTROY: {
            WNDPROC old = under;
            held = NULL;
            under = NULL;
            seen = FALSE;
            on_key = FALSE;
            if (!old) return DefWindowProcW(w, msg, wp, lp);
            SetWindowLongPtrW(w, GWLP_WNDPROC, (LONG_PTR)old);
            return CallWindowProcW(old, w, msg, wp, lp);
        }
    }
    return CallWindowProcW(under, w, msg, wp, lp);
}

static LRESULT CALLBACK born(int code, WPARAM wp, LPARAM lp) {
    if (code == HCBT_CREATEWND && !held) {
        wchar_t name[32];
        HWND w = (HWND)wp;
        if (GetClassNameW(w, name, 32) > 0 && wcscmp(name, L"BloodUiWindowClass") == 0 && has_title(w)) {
            WNDPROC prev = (WNDPROC)SetWindowLongPtrW(w, GWLP_WNDPROC, (LONG_PTR)framed);
            if (prev) { held = w; under = prev; }
        }
    }
    return CallNextHookEx(birth, code, wp, lp);
}

// Before the window opens, on the thread that opens it. The strip's height and a key's width are in
// points.
void marrow_frame_begin(float strip, float key) {
    strip_pt = strip;
    key_pt = key;
    if (!birth) birth = SetWindowsHookExW(WH_CBT, born, NULL, GetCurrentThreadId());
}

// Once it is open. Says whether the window has our own frame.
uint32_t marrow_frame_done(void) {
    if (birth) UnhookWindowsHookEx(birth);
    birth = NULL;
    return held != NULL && under != NULL;
}

void marrow_frame_zoom(float by) { if (by > 0.0f) zoom = by; }

// Extra width in points, left of the three keys, that belongs to the page rather than the drag strip.
void marrow_frame_reserve(float extra) { extra_pt = extra > 0.0f ? extra : 0.0f; }

uint32_t marrow_frame_is_full(void) { return held && IsZoomed(held); }

// 0 puts it away, 1 makes it as large as the screen or as it was, 2 closes it.
void marrow_frame_do(uint32_t what) {
    if (!held) return;
    WPARAM how = what == 0 ? SC_MINIMIZE : what == 2 ? SC_CLOSE : IsZoomed(held) ? SC_RESTORE : SC_MAXIMIZE;
    PostMessageW(held, WM_SYSCOMMAND, how, 0);
}

// Lights up the key in the taskbar until the player comes, and takes nothing from whoever is in front.
void marrow_frame_call(void) {
    if (!held || GetForegroundWindow() == held) return;
    FLASHWINFO f = { .cbSize = sizeof(f), .hwnd = held, .dwFlags = FLASHW_TRAY, .uCount = 3 };
    FlashWindowEx(&f);
}

// The window's place, to put it back to after its scale changed and Blood sized it for a title.
void marrow_frame_keep(int32_t *at) {
    RECT r = { 0, 0, 0, 0 };
    if (held && !IsIconic(held)) GetWindowRect(held, &r);
    at[0] = r.left; at[1] = r.top; at[2] = r.right; at[3] = r.bottom;
}

// Puts it back, and says how large the page is then, in points.
void marrow_frame_put(const int32_t *at, float *page) {
    RECT c = { 0, 0, 0, 0 };
    if (!held || IsIconic(held) || at[2] <= at[0] || at[3] <= at[1]) return;
    SetWindowPos(held, NULL, at[0], at[1], at[2] - at[0], at[3] - at[1], SWP_NOZORDER | SWP_NOACTIVATE);
    GetClientRect(held, &c);
    page[0] = (float)c.right / scale_of(held);
    page[1] = (float)c.bottom / scale_of(held);
}
