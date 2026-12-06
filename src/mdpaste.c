#include "common.h"
#include <shellapi.h>

static const wchar_t* const kImageExts[] = {
    L".png", L".jpg", L".jpeg", L".gif", L".webp", L".bmp", L".svg",
    L".ico", L".tif", L".tiff"
};
static const BYTE kPngSig[8] = { 0x89, 'P', 'N', 'G', 0x0D, 0x0A, 0x1A, 0x0A };
enum { MAX_CLIP_FILES = 16 };

BOOL MdPaste_IsImageFile(const wchar_t* path) {
    const wchar_t* dot = wcsrchr(path, L'.');
    if (!dot || wcspbrk(dot, L"\\/")) return FALSE;
    for (int i = 0; i < (int)(sizeof(kImageExts) / sizeof(kImageExts[0])); i++)
        if (_wcsicmp(dot, kImageExts[i]) == 0) return TRUE;
    return FALSE;
}
static UINT PngFormat(void) {
    return RegisterClipboardFormatW(L"PNG");
}
static BOOL BitmapOnClipboard(void) {
    return IsClipboardFormatAvailable(CF_BITMAP) || IsClipboardFormatAvailable(CF_DIB) ||
           IsClipboardFormatAvailable(CF_DIBV5);
}
BOOL MdPaste_CanPaste(void) {
    UINT png = PngFormat();
    return IsClipboardFormatAvailable(CF_HDROP) || (png && IsClipboardFormatAvailable(png)) ||
           BitmapOnClipboard();
}
static void EncodeLinkPath(const wchar_t* src, wchar_t* dst, int cap) {
    static const wchar_t hex[] = L"0123456789ABCDEF";
    int n = 0;
    for (const wchar_t* p = src; *p && n + 12 < cap; p++) {
        wchar_t c = *p;
        BOOL plain = (c >= L'a' && c <= L'z') || (c >= L'A' && c <= L'Z') ||
                     (c >= L'0' && c <= L'9') || c == L'-' || c == L'.' ||
                     c == L'_' || c == L'~' || c == L'/' || c >= 0x80;
        if (plain) {
            dst[n++] = c;
            continue;
        }
        char u[4];
        int un = (int)WideCharToMultiByte(CP_UTF8, 0, &c, 1, u, 4, NULL, NULL);
        for (int k = 0; k < un; k++) {
            dst[n++] = L'%';
            dst[n++] = hex[(unsigned char)u[k] >> 4];
            dst[n++] = hex[u[k] & 15];
        }
    }
    dst[n] = 0;
}
static void AltFromName(const wchar_t* fileName, wchar_t* out, int cap) {
    const wchar_t* dot = wcsrchr(fileName, L'.');
    int n = 0;
    for (const wchar_t* p = fileName; p != dot && *p && n + 2 < cap; p++)
        if (*p != L'[' && *p != L']') out[n++] = *p;
    while (n > 0 && out[n - 1] == L' ') n--;
    out[n] = 0;
}
static BOOL DocAssetsPath(const Doc* d, wchar_t* dir) {
    wchar_t docDir[MAX_PATH];
    wcscpy_s(docDir, MAX_PATH, d->path);
    wchar_t* slash = wcsrchr(docDir, L'\\');
    if (!slash) return FALSE;
    if (slash == docDir) slash[1] = 0;
    else *slash = 0;
    return PathCombineW(dir, docDir, L"assets") != NULL;
}
static BOOL AssetsDir(const Doc* d, wchar_t* dir) {
    if (!DocAssetsPath(d, dir)) return FALSE;
    DWORD attr = GetFileAttributesW(dir);
    if (attr != INVALID_FILE_ATTRIBUTES) return (attr & FILE_ATTRIBUTE_DIRECTORY) != 0;
    return CreateDirectoryW(dir, NULL) || GetLastError() == ERROR_ALREADY_EXISTS;
}
static BOOL FailSave(const Doc* d) {
    wchar_t dir[MAX_PATH], msg[MAX_PATH + 96];
    if (!DocAssetsPath(d, dir)) return TRUE;
    WFmt(msg, T(STR_MD_IMGSAVEFAIL), dir);
    ShowError(msg);
    return TRUE;
}
static BOOL EnsureSaved(int doc) {
    Doc* d = &g_docs[doc];
    if (MdEdit_Active()) MdEdit_Commit(TRUE);
    if (d->isNew || !d->path[0]) Editor_SaveDoc(doc, TRUE);
    return d->path[0] != 0;
}
static BOOL InsideDir(const wchar_t* dir, const wchar_t* path) {
    size_t dl = wcslen(dir), pl = wcslen(path);
    return pl > dl + 1 && _wcsnicmp(path, dir, dl) == 0 && path[dl] == L'\\';
}
static BOOL SameContents(const wchar_t* a, const wchar_t* b) {
    WIN32_FILE_ATTRIBUTE_DATA fa, fb;
    if (!GetFileAttributesExW(a, GetFileExInfoStandard, &fa) ||
        !GetFileAttributesExW(b, GetFileExInfoStandard, &fb)) return FALSE;
    if (fa.nFileSizeHigh != fb.nFileSizeHigh || fa.nFileSizeLow != fb.nFileSizeLow ||
        fa.nFileSizeHigh != 0) return FALSE;
    HANDLE ha = CreateFileW(a, GENERIC_READ, FILE_SHARE_READ, NULL, OPEN_EXISTING, 0, NULL);
    HANDLE hb = CreateFileW(b, GENERIC_READ, FILE_SHARE_READ, NULL, OPEN_EXISTING, 0, NULL);
    BOOL same = ha != INVALID_HANDLE_VALUE && hb != INVALID_HANDLE_VALUE;
    BYTE ba[8192], bb[8192];
    while (same) {
        DWORD ra = 0, rb = 0;
        BOOL oa = ReadFile(ha, ba, sizeof(ba), &ra, NULL);
        BOOL ob = ReadFile(hb, bb, sizeof(bb), &rb, NULL);
        if (!oa || !ob || ra != rb || memcmp(ba, bb, ra) != 0) same = FALSE;
        if (ra == 0) break;
    }
    if (ha != INVALID_HANDLE_VALUE) CloseHandle(ha);
    if (hb != INVALID_HANDLE_VALUE) CloseHandle(hb);
    return same;
}
static BOOL PickCopyTarget(const wchar_t* dir, const wchar_t* src, wchar_t* out, BOOL* needCopy) {
    const wchar_t* name = wcsrchr(src, L'\\');
    name = name ? name + 1 : src;
    wchar_t stem[256], ext[64];
    const wchar_t* dot = wcsrchr(name, L'.');
    if (dot && dot != name) {
        wcsncpy_s(stem, 256, name, (size_t)(dot - name));
        wcscpy_s(ext, 64, dot);
    } else {
        wcscpy_s(stem, 256, name);
        ext[0] = 0;
    }
    for (int k = 0; k < 10000; k++) {
        wchar_t fn[320], cand[MAX_PATH];
        if (k == 0) wcscpy_s(fn, 320, name);
        else WFmt(fn, L"%s-%d%s", stem, k, ext);
        if (!PathCombineW(cand, dir, fn)) return FALSE;
        if (GetFileAttributesW(cand) == INVALID_FILE_ATTRIBUTES) {
            wcscpy_s(out, MAX_PATH, cand);
            *needCopy = TRUE;
            return TRUE;
        }
        if (SameContents(cand, src)) {
            wcscpy_s(out, MAX_PATH, cand);
            *needCopy = FALSE;
            return TRUE;
        }
    }
    return FALSE;
}
static BOOL LineBlank(HWND hed, LRESULT line) {
    char probe[256];
    struct Sci_TextRange tr;
    tr.chrg.cpMin = (Sci_PositionCR)SendMessage(hed, SCI_POSITIONFROMLINE, line, 0);
    tr.chrg.cpMax = (Sci_PositionCR)SendMessage(hed, SCI_GETLINEENDPOSITION, line, 0);
    if (tr.chrg.cpMax - tr.chrg.cpMin >= (Sci_PositionCR)sizeof(probe)) return FALSE;
    tr.lpstrText = probe;
    LRESULT got = SendMessage(hed, SCI_GETTEXTRANGE, 0, (LPARAM)&tr);
    for (LRESULT i = 0; i < got; i++)
        if (probe[i] != ' ' && probe[i] != '\t') return FALSE;
    return TRUE;
}
static void InsertParagraph(HWND hed, int doc, const wchar_t* md) {
    Doc* d = &g_docs[doc];
    const wchar_t* eol = d->eol == 0 ? L"\r\n" : (d->eol == 2 ? L"\r" : L"\n");
    LRESULT pos = SendMessage(hed, SCI_GETCURRENTPOS, 0, 0);
    LRESULT line = SendMessage(hed, SCI_LINEFROMPOSITION, pos, 0);
    LRESULT nLines = SendMessage(hed, SCI_GETLINECOUNT, 0, 0);
    LRESULT ls = SendMessage(hed, SCI_POSITIONFROMLINE, line, 0);
    LRESULT le = SendMessage(hed, SCI_GETLINEENDPOSITION, line, 0);
    BOOL blank = LineBlank(hed, line);
    BOOL emptyDoc = SendMessage(hed, SCI_GETLENGTH, 0, 0) <= 0;
    int lead, trail;
    if (blank) {
        lead = (emptyDoc || line == 0) ? 0 : 1;
        trail = lead;
    } else {
        lead = 2;
        trail = (line + 1 < nLines && LineBlank(hed, line + 1)) ? 0 : 1;
    }
    size_t eolLen = wcslen(eol), mdLen = wcslen(md);
    wchar_t* text = (wchar_t*)malloc((mdLen + eolLen * 4 + 1) * sizeof(wchar_t));
    if (!text) return;
    size_t n = 0;
    for (int k = 0; k < lead; k++) {
        memcpy(text + n, eol, eolLen * sizeof(wchar_t));
        n += eolLen;
    }
    memcpy(text + n, md, mdLen * sizeof(wchar_t));
    n += mdLen;
    for (int k = 0; k < trail; k++) {
        memcpy(text + n, eol, eolLen * sizeof(wchar_t));
        n += eolLen;
    }
    text[n] = 0;
    int u8cap = WideCharToMultiByte(CP_UTF8, 0, text, (int)n, NULL, 0, NULL, NULL);
    int mdBytes = WideCharToMultiByte(CP_UTF8, 0, md, (int)mdLen, NULL, 0, NULL, NULL);
    char* u8 = u8cap > 0 ? (char*)malloc((size_t)u8cap + 1) : NULL;
    if (u8) {
        WideCharToMultiByte(CP_UTF8, 0, text, (int)n, u8, u8cap + 1, NULL, NULL);
        LRESULT from = blank ? ls : le;
        LRESULT linkStart = from + (LRESULT)lead * (LRESULT)eolLen;
        SendMessage(hed, SCI_BEGINUNDOACTION, 0, 0);
        SendMessage(hed, SCI_SETTARGETRANGE, from, from);
        SendMessage(hed, SCI_REPLACETARGET, u8cap, (LPARAM)u8);
        SendMessage(hed, SCI_ENDUNDOACTION, 0, 0);
        SendMessage(hed, SCI_SETSEL, linkStart + mdBytes, linkStart + mdBytes);
        SendMessage(hed, SCI_SCROLLCARET, 0, 0);
        MdView_ShowSourcePos(doc, (int)linkStart);
        free(u8);
    }
    free(text);
}
static BOOL WriteNewFile(const wchar_t* path, const void* data, DWORD size) {
    HANDLE f = CreateFileW(path, GENERIC_WRITE, 0, NULL, CREATE_NEW,
                           FILE_ATTRIBUTE_NORMAL, NULL);
    if (f == INVALID_HANDLE_VALUE) return FALSE;
    DWORD written = 0;
    BOOL ok = WriteFile(f, data, size, &written, NULL) && written == size;
    CloseHandle(f);
    if (!ok) DeleteFileW(path);
    return ok;
}
static BOOL LinkAndInsert(HWND hed, int doc, const wchar_t* fileName, BOOL withAlt) {
    wchar_t alt[256], enc[256], link[640];
    AltFromName(fileName, alt, 256);
    EncodeLinkPath(fileName, enc, 256);
    if (withAlt) WFmt(link, L"![%s](assets/%s)", alt, enc);
    else WFmt(link, L"![](assets/%s)", enc);
    InsertParagraph(hed, doc, link);
    return TRUE;
}
static BOOL PasteBitmap(HWND hed, int doc) {
    UINT pngFmt = PngFormat();
    BOOL usePng = pngFmt && IsClipboardFormatAvailable(pngFmt);
    if (!usePng && !BitmapOnClipboard()) return FALSE;
    if (!EnsureSaved(doc)) return TRUE;
    wchar_t dir[MAX_PATH], full[MAX_PATH], name[64];
    if (!AssetsDir(&g_docs[doc], dir)) return FailSave(&g_docs[doc]);
    SYSTEMTIME st;
    GetLocalTime(&st);
    BOOL ok = FALSE;
    for (int k = 0; k < 200 && !ok; k++) {
        WFmt(name, k ? L"image-%04u%02u%02u-%02u%02u%02u-%d.png"
                     : L"image-%04u%02u%02u-%02u%02u%02u.png",
             st.wYear, st.wMonth, st.wDay, st.wHour, st.wMinute, st.wSecond, k);
        if (!PathCombineW(full, dir, name)) break;
        if (GetFileAttributesW(full) != INVALID_FILE_ATTRIBUTES) continue;
        if (OpenClipboard(g_hwndMain)) {
            if (usePng) {
                HANDLE h = GetClipboardData(pngFmt);
                const BYTE* p = h ? (const BYTE*)GlobalLock(h) : NULL;
                SIZE_T n = h ? GlobalSize(h) : 0;
                if (p && n >= 8 && memcmp(p, kPngSig, 8) == 0)
                    ok = WriteNewFile(full, p, (DWORD)n);
                if (p) GlobalUnlock(h);
            }
            if (!ok && BitmapOnClipboard()) {
                HBITMAP hb = (HBITMAP)GetClipboardData(CF_BITMAP);
                if (hb) ok = MdView_SaveBitmapPng(hb, full);
            }
            CloseClipboard();
        }
    }
    if (!ok) return FailSave(&g_docs[doc]);
    return LinkAndInsert(hed, doc, name, FALSE);
}
static BOOL InsertImageFile(HWND hed, int doc, const wchar_t* src) {
    if (!EnsureSaved(doc)) return TRUE;
    wchar_t dir[MAX_PATH], full[MAX_PATH];
    if (!AssetsDir(&g_docs[doc], dir)) return FailSave(&g_docs[doc]);
    BOOL copy = TRUE;
    if (InsideDir(dir, src)) {
        wcscpy_s(full, MAX_PATH, src);
        copy = FALSE;
    } else if (!PickCopyTarget(dir, src, full, &copy)) {
        return FailSave(&g_docs[doc]);
    }
    if (copy && !CopyFileW(src, full, TRUE)) return FailSave(&g_docs[doc]);
    const wchar_t* name = wcsrchr(full, L'\\');
    return LinkAndInsert(hed, doc, name ? name + 1 : full, TRUE);
}
static BOOL PasteFileList(HWND hed, int doc) {
    wchar_t paths[MAX_CLIP_FILES][MAX_PATH];
    int n = 0;
    if (!OpenClipboard(g_hwndMain)) return TRUE;
    HDROP drop = (HDROP)GetClipboardData(CF_HDROP);
    if (drop) {
        UINT count = DragQueryFileW(drop, 0xFFFFFFFF, NULL, 0);
        for (UINT i = 0; i < count && n < MAX_CLIP_FILES; i++)
            if (DragQueryFileW(drop, i, paths[n], MAX_PATH) > 0) n++;
    }
    CloseClipboard();
    if (n == 0) return FALSE;
    for (int i = 0; i < n; i++)
        if (MdPaste_IsImageFile(paths[i])) InsertImageFile(hed, doc, paths[i]);
    return TRUE;
}
BOOL MdPaste_HandlePaste(HWND hed) {
    int doc = Editor_IndexFromHwnd(hed);
    if (doc < 0 || g_docs[doc].lang != LANG_MD) return FALSE;
    if (IsClipboardFormatAvailable(CF_UNICODETEXT)) return FALSE;
    if (IsClipboardFormatAvailable(CF_HDROP)) return PasteFileList(hed, doc);
    return PasteBitmap(hed, doc);
}
BOOL MdPaste_InsertImageFile(HWND hed, const wchar_t* path) {
    int doc = Editor_IndexFromHwnd(hed);
    if (doc < 0 || g_docs[doc].lang != LANG_MD || !MdPaste_IsImageFile(path)) return FALSE;
    return InsertImageFile(hed, doc, path);
}
