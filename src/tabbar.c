#include "common.h"
static const int ARROW_W_96 = 16;
static const int MENU_W_96 = 34;
static const int NEW_W_96 = 28;
static const int GRIP_W_96 = 48;
#define MTBH_SCROLL_STEP UI_Scale(80)
#define TB_ZONE_MENU 0
#define TB_ZONE_NEW  1
static int  s_scroll = 0;
static int  s_lastCurDoc = -2;
static int  s_hoverTab = -1;
static BOOL s_hoverClose = FALSE;
static int  s_hoverArrow = -1;
static int  s_hoverZone = -1;
static BOOL s_tracking = FALSE;
static HWND s_tip = NULL;
static int MenuW(void) { return UI_Scale(MENU_W_96); }
static int NewW(void) { return UI_Scale(NEW_W_96); }
void TabBar_ApplyTheme(void) {
    if (!s_tip) return;
    typedef BOOL (WINAPI *SetThemeFn)(HWND, LPCWSTR, LPCWSTR);
    HMODULE ux = LoadLibraryW(L"uxtheme.dll");
    if (!ux) return;
    SetThemeFn st = (SetThemeFn)(void*)GetProcAddress(ux, "SetWindowTheme");
    if (st) st(s_tip, g_dark ? L"DarkMode_Explorer" : L"", NULL);
    FreeLibrary(ux);
}
static wchar_t s_tipText[1024];
static int  s_tipTab = -1;
static struct {
    wchar_t title[256];
    int w;
    UINT dpi;
    int fontGen;
} s_wcache[MAX_DOCS];
static int TabWidth(HWND hwnd, int i) {
    if (i >= 0 && i < MAX_DOCS &&
        s_wcache[i].fontGen == g_fontGen && s_wcache[i].dpi == g_dpi &&
        wcscmp(s_wcache[i].title, g_docs[i].title) == 0)
        return s_wcache[i].w;
    HDC hdc = GetDC(hwnd);
    HFONT old = (HFONT)SelectObject(hdc, g_hFont);
    SIZE sz; GetTextExtentPoint32W(hdc, g_docs[i].title, (int)wcslen(g_docs[i].title), &sz);
    SelectObject(hdc, old); ReleaseDC(hwnd, hdc);
    int w = sz.cx + UI_Scale(40);
    if (w < UI_Scale(90)) w = UI_Scale(90);
    if (w > UI_Scale(240)) w = UI_Scale(240);
    if (i >= 0 && i < MAX_DOCS) {
        wcscpy_s(s_wcache[i].title, 256, g_docs[i].title);
        s_wcache[i].w = w;
        s_wcache[i].dpi = g_dpi;
        s_wcache[i].fontGen = g_fontGen;
    }
    return w;
}
static void TabBar_Rects(HWND hwnd, RECT* out, int* n) {
    RECT rc; GetClientRect(hwnd, &rc);
    int count = g_docCount;
    int x = MenuW();
    for (int i = 0; i < count && i < MAX_DOCS; i++) {
        int w = TabWidth(hwnd, i);
        out[i].left = x; out[i].top = 0;
        out[i].right = x + w; out[i].bottom = rc.bottom;
        x += w;
    }
    *n = count;
}
static int ArrowW(void) { return UI_Scale(ARROW_W_96); }
static int GripW(void) { return UI_Scale(GRIP_W_96); }
static RECT PlusRect(HWND hwnd) {
    RECT rc; GetClientRect(hwnd, &rc);
    int right = rc.right - GripW();
    RECT r = { right - NewW(), 0, right, rc.bottom };
    RECT rects[MAX_DOCS]; int n = 0;
    TabBar_Rects(hwnd, rects, &n);
    int totalW = n ? rects[n - 1].right : 0;
    if (!TabBar_Overflow(hwnd, totalW)) {
        r.left = totalW - s_scroll;
        r.right = r.left + NewW();
    }
    return r;
}
static int TabsVisibleW(HWND hwnd, BOOL ovf) {
    RECT rc; GetClientRect(hwnd, &rc);
    int usable = rc.right - GripW();
    return ovf ? (usable - NewW() - 2 * ArrowW()) : (usable - NewW());
}
static BOOL TabBar_Overflow(HWND hwnd, int totalW) {
    return totalW > TabsVisibleW(hwnd, FALSE);
}
static void TabBar_ClampScroll(int totalW, int visible) {
    int maxScroll = totalW - visible;
    if (maxScroll < 0) maxScroll = 0;
    if (s_scroll > maxScroll) s_scroll = maxScroll;
    if (s_scroll < 0) s_scroll = 0;
}
static int TabBar_HitTest(HWND hwnd, int mx, int my, BOOL* closeHit, int* arrow, int* zone) {
    *closeHit = FALSE;
    if (arrow) *arrow = -1;
    if (zone) *zone = -1;
    RECT rc; GetClientRect(hwnd, &rc);
    if (mx < 0 || mx >= rc.right || my < 0 || my >= rc.bottom) return -1;
    if (mx < MenuW()) { if (zone) *zone = TB_ZONE_MENU; return -1; }
    RECT pl = PlusRect(hwnd);
    if (mx >= pl.left && mx < pl.right) { if (zone) *zone = TB_ZONE_NEW; return -1; }
    RECT rects[MAX_DOCS]; int n = 0;
    TabBar_Rects(hwnd, rects, &n);
    int totalW = n ? rects[n - 1].right : 0;
    BOOL ovf = TabBar_Overflow(hwnd, totalW);
    int vis = TabsVisibleW(hwnd, TRUE);
    if (ovf && mx >= vis && mx < vis + 2 * ArrowW()) {
        if (arrow) *arrow = (mx >= vis + ArrowW()) ? 1 : 0;
        return -1;
    }
    if (ovf && mx >= vis) return -1;
    int sx = mx + s_scroll;
    for (int i = 0; i < n; i++) {
        if (sx >= rects[i].left && sx < rects[i].right) {
            int cbL = rects[i].right - UI_Scale(16);
            int cbT = (rects[i].bottom - rects[i].top) / 2 - UI_Scale(7);
            int cbB = (rects[i].bottom - rects[i].top) / 2 + UI_Scale(7);
            if (sx >= cbL && my >= cbT && my <= cbB) *closeHit = TRUE;
            return i;
        }
    }
    return -1;
}
static void TabBar_SetTipText(HWND hwnd, int tab) {
    if (!s_tip) return;
    if (tab == s_tipTab) return;
    s_tipTab = tab;
    if (tab >= 0 && tab < g_docCount) {
        Doc* d = &g_docs[tab];
        const wchar_t* t = (!d->isNew && d->path[0]) ? d->path : d->baseTitle;
        _snwprintf(s_tipText, 1024, L"%s", t);
        s_tipText[1023] = L'\0';
    } else {
        s_tipText[0] = L'\0';
    }
    TOOLINFO ti; memset(&ti, 0, sizeof(ti));
    ti.cbSize = sizeof(ti);
    ti.hwnd = hwnd;
    ti.uId = 0;
    ti.lpszText = s_tipText;
    SendMessage(s_tip, TTM_UPDATETIPTEXT, 0, (LPARAM)&ti);
}
static LRESULT CALLBACK TabBarProc(HWND hwnd, UINT msg, WPARAM wp, LPARAM lp) {
    if (msg == WM_CREATE) {
        s_tip = CreateWindowExW(WS_EX_TOPMOST, TOOLTIPS_CLASSW, NULL,
                                WS_POPUP | TTS_NOPREFIX, 0, 0, 0, 0,
                                hwnd, NULL, g_hInst, NULL);
        if (s_tip) {
            TOOLINFO ti; memset(&ti, 0, sizeof(ti));
            ti.cbSize = sizeof(ti);
            ti.uFlags = TTF_SUBCLASS;
            ti.hwnd = hwnd;
            ti.uId = 0;
            GetClientRect(hwnd, &ti.rect);
            ti.lpszText = s_tipText;
            s_tipText[0] = L'\0';
            SendMessage(s_tip, TTM_ADDTOOL, 0, (LPARAM)&ti);
            TabBar_ApplyTheme();
        }
        return 0;
    }
    if (msg == WM_SIZE) {
        if (s_tip) {
            TOOLINFO ti; memset(&ti, 0, sizeof(ti));
            ti.cbSize = sizeof(ti);
            ti.hwnd = hwnd;
            ti.uId = 0;
            GetClientRect(hwnd, &ti.rect);
            SendMessage(s_tip, TTM_NEWTOOLRECT, 0, (LPARAM)&ti);
        }
        return 0;
    }
    if (msg == WM_PAINT) {
        PAINTSTRUCT ps; HDC hdc = BeginPaint(hwnd, &ps);
        RECT rc; GetClientRect(hwnd, &rc);
        HBRUSH bg = CreateSolidBrush(g_dark ? RGB(37,37,38) : RGB(225,225,228));
        FillRect(hdc, &rc, bg); DeleteObject(bg);
        RECT rects[MAX_DOCS]; int n = 0;
        TabBar_Rects(hwnd, rects, &n);
        int totalW = n ? rects[n - 1].right : 0;
        BOOL ovf = TabBar_Overflow(hwnd, totalW);
        int aw = ArrowW();
        int visible = TabsVisibleW(hwnd, ovf);
        TabBar_ClampScroll(totalW, visible);
        if (g_curDoc != s_lastCurDoc) {
            if (g_curDoc >= 0 && g_curDoc < n && n > 0) {
                if (rects[g_curDoc].left < s_scroll)
                    s_scroll = rects[g_curDoc].left;
                if (rects[g_curDoc].right - s_scroll > visible)
                    s_scroll = rects[g_curDoc].right - visible;
                TabBar_ClampScroll(totalW, visible);
            }
            s_lastCurDoc = g_curDoc;
        }
        if (n > 0) {
            HRGN clip = CreateRectRgn(MenuW(), 0, visible, rc.bottom);
            SelectClipRgn(hdc, clip);
            for (int i = 0; i < n; i++) {
                RECT r = rects[i];
                r.left -= s_scroll; r.right -= s_scroll;
                if (r.right < 0 || r.left > visible) continue;
                BOOL active = (i == g_curDoc);
                BOOL hovered = (i == s_hoverTab);
                HBRUSH tb = CreateSolidBrush(
                    active ? (g_dark ? RGB(60,60,62)    : RGB(255,255,255))
                           : hovered ? (g_dark ? RGB(52,52,55) : RGB(243,243,245))
                                     : (g_dark ? RGB(45,45,46) : RGB(235,235,238)));
                FillRect(hdc, &r, tb); DeleteObject(tb);
                if (active) {
                    RECT top = {r.left, r.top, r.right, r.top + 2};
                    HBRUSH hl = CreateSolidBrush(RGB(0,120,215));
                    FillRect(hdc, &top, hl); DeleteObject(hl);
                }
                SetBkMode(hdc, TRANSPARENT);
                SetTextColor(hdc, g_dark ? RGB(220,220,220) : RGB(0,0,0));
                HFONT old = (HFONT)SelectObject(hdc, g_hFont);
                RECT tr = {r.left + UI_Scale(8), r.top, r.right - UI_Scale(18), r.bottom};
                DrawTextW(hdc, g_docs[i].title, -1, &tr, DT_LEFT | DT_VCENTER | DT_SINGLELINE | DT_END_ELLIPSIS | DT_NOPREFIX);
                SelectObject(hdc, old);
                RECT cb = {r.right - UI_Scale(16), r.top + (r.bottom - r.top)/2 - UI_Scale(7),
                           r.right - UI_Scale(4),  r.top + (r.bottom - r.top)/2 + UI_Scale(7)};
                if (hovered && s_hoverClose) {
                    HBRUSH hb = CreateSolidBrush(g_dark ? RGB(80,80,84) : RGB(210,210,214));
                    FillRect(hdc, &cb, hb); DeleteObject(hb);
                }
                if (active || hovered) {
                    SetTextColor(hdc, active ? (g_dark ? RGB(220,220,220) : RGB(0,0,0))
                                             : (g_dark ? RGB(180,180,180) : RGB(90,90,90)));
                    wchar_t xc[2] = {L'x', 0};
                    DrawTextW(hdc, xc, 1, &cb, DT_CENTER | DT_VCENTER | DT_SINGLELINE);
                }
            }
            SelectClipRgn(hdc, NULL);
            DeleteObject(clip);
        }
        if (ovf) {
            HFONT mar = CreateFontW(-UI_Scale(10), 0, 0, 0, FW_NORMAL, FALSE, FALSE, FALSE,
                                    DEFAULT_CHARSET, OUT_DEFAULT_PRECIS, CLIP_DEFAULT_PRECIS,
                                    DEFAULT_QUALITY, FIXED_PITCH | FF_MODERN, L"Marlett");
            HFONT old = (HFONT)SelectObject(hdc, mar);
            int ur = rc.right - GripW();
            for (int a = 0; a < 2; a++) {
                RECT ab = {ur - NewW() - 2*aw + a*aw, 0,
                           ur - NewW() - aw + a*aw, rc.bottom};
                BOOL on = (a == 0) ? (s_scroll > 0) : (s_scroll < totalW - visible);
                HBRUSH abg = CreateSolidBrush(
                    a == s_hoverArrow ? (g_dark ? RGB(70,70,74) : RGB(200,200,205))
                                      : (g_dark ? RGB(45,45,48) : RGB(215,215,218)));
                FillRect(hdc, &ab, abg); DeleteObject(abg);
                SetTextColor(hdc, on ? (g_dark ? RGB(220,220,220) : RGB(60,60,60))
                                     : (g_dark ? RGB(100,100,100) : RGB(160,160,160)));
                wchar_t ch[2] = { a == 0 ? L'3' : L'4', 0 };
                DrawTextW(hdc, ch, 1, &ab, DT_CENTER | DT_VCENTER | DT_SINGLELINE);
            }
            SelectObject(hdc, old);
            DeleteObject(mar);
        }
        {
            RECT mb = {0, 0, MenuW(), rc.bottom};
            HBRUSH mbg = CreateSolidBrush(
                s_hoverZone == TB_ZONE_MENU ? (g_dark ? RGB(70,70,74) : RGB(200,200,205))
                                            : (g_dark ? RGB(45,45,48) : RGB(215,215,218)));
            FillRect(hdc, &mb, mbg); DeleteObject(mbg);
            static HICON s_appIcon;
            if (!s_appIcon) s_appIcon = LoadIconW(g_hInst, MAKEINTRESOURCEW(IDI_APP));
            int iw = UI_Scale(18);
            DrawIconEx(hdc, (MenuW() - iw) / 2, (rc.bottom - iw) / 2,
                       s_appIcon, iw, iw, 0, NULL, DI_NORMAL);
        }
        {
            RECT nb = PlusRect(hwnd);
            if (s_hoverZone == TB_ZONE_NEW) {
                HBRUSH nbg = CreateSolidBrush(g_dark ? RGB(70,70,74) : RGB(200,200,205));
                FillRect(hdc, &nb, nbg); DeleteObject(nbg);
            }
            HBRUSH pc = CreateSolidBrush(g_dark ? RGB(180,180,180) : RGB(90,90,90));
            int cxm = (nb.left + nb.right) / 2;
            int cym = rc.bottom / 2;
            int th = UI_Scale(1) < 1 ? 1 : UI_Scale(1);
            int arm = UI_Scale(5);
            RECT hbar = {cxm - arm, cym - th / 2, cxm + arm + 1, cym - th / 2 + th};
            RECT vbar = {cxm - th / 2, cym - arm, cxm - th / 2 + th, cym + arm + 1};
            FillRect(hdc, &hbar, pc);
            FillRect(hdc, &vbar, pc);
            DeleteObject(pc);
        }
        EndPaint(hwnd, &ps);
        return 0;
    }
    if (msg == WM_ERASEBKGND) return 1;
    if (msg == WM_LBUTTONDOWN) {
        int mx = GET_X_LPARAM(lp), my = GET_Y_LPARAM(lp);
        BOOL closeHit; int arrow; int zone;
        TabBar_HitTest(hwnd, mx, my, &closeHit, &arrow, &zone);
        if (zone == TB_ZONE_MENU) {
            RECT wr; GetWindowRect(hwnd, &wr);
            PostMessage(g_hwndMain, WM_APP_STRIP_MENU,
                        (WPARAM)(wr.left + MenuW() / 2), (LPARAM)(wr.bottom + 1));
            return 0;
        }
        if (zone == TB_ZONE_NEW) {
            PostMessage(g_hwndMain, WM_COMMAND, MAKEWPARAM(IDM_NEW, 0), 0);
            return 0;
        }
        if (arrow == 0) { s_scroll -= MTBH_SCROLL_STEP; s_lastCurDoc = g_curDoc; InvalidateRect(hwnd, NULL, TRUE); return 0; }
        if (arrow == 1) { s_scroll += MTBH_SCROLL_STEP; s_lastCurDoc = g_curDoc; InvalidateRect(hwnd, NULL, TRUE); return 0; }
        int i = TabBar_HitTest(hwnd, mx, my, &closeHit, NULL, NULL);
        if (i >= 0) {
            if (closeHit) PostMessage(g_hwndMain, WM_APP_TABCLOSE, (WPARAM)i, 0);
            else PostMessage(g_hwndMain, WM_APP_TABSEL, (WPARAM)i, 0);
        } else {
            PostMessage(g_hwndMain, WM_SYSCOMMAND, SC_MOVE | 0x0002, 0);
        }
        return 0;
    }
    if (msg == WM_LBUTTONDBLCLK) {
        int mx = GET_X_LPARAM(lp), my = GET_Y_LPARAM(lp);
        BOOL closeHit; int arrow; int zone;
        int i = TabBar_HitTest(hwnd, mx, my, &closeHit, &arrow, &zone);
        if (i < 0 && arrow < 0 && zone < 0)
            PostMessage(g_hwndMain, WM_SYSCOMMAND,
                        IsZoomed(g_hwndMain) ? SC_RESTORE : SC_MAXIMIZE, 0);
        return 0;
    }
    if (msg == WM_MBUTTONDOWN) {
        int mx = GET_X_LPARAM(lp), my = GET_Y_LPARAM(lp);
        BOOL closeHit; int arrow;
        int i = TabBar_HitTest(hwnd, mx, my, &closeHit, &arrow, NULL);
        if (i >= 0) PostMessage(g_hwndMain, WM_APP_TABCLOSE, (WPARAM)i, 0);
        return 0;
    }
    if (msg == WM_MOUSEWHEEL) {
        RECT rects[MAX_DOCS]; int n = 0;
        TabBar_Rects(hwnd, rects, &n);
        int totalW = n ? rects[n - 1].right : 0;
        BOOL ovf = TabBar_Overflow(hwnd, totalW);
        if (ovf) {
            int delta = GET_WHEEL_DELTA_WPARAM(wp);
            s_scroll -= (delta / WHEEL_DELTA) * UI_Scale(60);
            s_lastCurDoc = g_curDoc;
            TabBar_ClampScroll(totalW, TabsVisibleW(hwnd, TRUE));
            InvalidateRect(hwnd, NULL, TRUE);
        }
        return 0;
    }
    if (msg == WM_MOUSEMOVE) {
        int mx = GET_X_LPARAM(lp), my = GET_Y_LPARAM(lp);
        CaptionButton_ClearHover();
        if (s_tip) { MSG m; m.hwnd = hwnd; m.message = WM_MOUSEMOVE; m.wParam = 0; m.lParam = lp;
                     m.pt.x = mx; m.pt.y = my; SendMessage(s_tip, TTM_RELAYEVENT, 0, (LPARAM)&m); }
        BOOL closeHit; int arrow; int zone;
        int i = TabBar_HitTest(hwnd, mx, my, &closeHit, &arrow, &zone);
        if (i != s_hoverTab || closeHit != s_hoverClose || arrow != s_hoverArrow ||
            zone != s_hoverZone) {
            s_hoverTab = i; s_hoverClose = closeHit; s_hoverArrow = arrow;
            s_hoverZone = zone;
            InvalidateRect(hwnd, NULL, FALSE);
        }
        TabBar_SetTipText(hwnd, (zone >= 0) ? -1 : i);
        if (!s_tracking) {
            TRACKMOUSEEVENT tme; memset(&tme, 0, sizeof(tme));
            tme.cbSize = sizeof(tme); tme.dwFlags = TME_LEAVE; tme.hwndTrack = hwnd;
            TrackMouseEvent(&tme);
            s_tracking = TRUE;
        }
        return 0;
    }
    if (msg == WM_MOUSELEAVE) {
        s_tracking = FALSE;
        if (s_hoverTab != -1 || s_hoverClose || s_hoverArrow != -1 || s_hoverZone != -1) {
            s_hoverTab = -1; s_hoverClose = FALSE; s_hoverArrow = -1; s_hoverZone = -1;
            InvalidateRect(hwnd, NULL, FALSE);
        }
        return 0;
    }
    return DefWindowProcW(hwnd, msg, wp, lp);
}
void TabBar_Register(void) {
    WNDCLASSEXW tc; memset(&tc, 0, sizeof(tc));
    tc.cbSize = sizeof(tc);
    tc.style = CS_DBLCLKS;
    tc.lpfnWndProc = TabBarProc;
    tc.hInstance = g_hInst;
    tc.hCursor = LoadCursorW(NULL, IDC_ARROW);
    tc.lpszClassName = L"NPPTabBar";
    tc.hbrBackground = (HBRUSH)(COLOR_WINDOW + 1);
    RegisterClassExW(&tc);
}
int TabBar_HitTestPublic(HWND hwnd, int mx, int my, BOOL* closeHit, int* arrow) {
    return TabBar_HitTest(hwnd, mx, my, closeHit, arrow, NULL);
}
