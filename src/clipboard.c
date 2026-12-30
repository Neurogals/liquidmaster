#define WIN32_LEAN_AND_MEAN
#include <windows.h>
#include <stdbool.h>

/* Invoked only by the explicit copy button on the UI thread. */
bool lm_copy_request(const char *text)
{
    HWND owner = GetActiveWindow();
    if (!owner || !text) return false;
    int n = MultiByteToWideChar(CP_UTF8, MB_ERR_INVALID_CHARS, text, -1, NULL, 0);
    if (!n) return false;
    HGLOBAL block = GlobalAlloc(GMEM_MOVEABLE, (SIZE_T)n * sizeof(WCHAR));
    if (!block) return false;
    WCHAR *out = GlobalLock(block);
    bool ok = out && MultiByteToWideChar(CP_UTF8, MB_ERR_INVALID_CHARS, text, -1, out, n) == n;
    if (out) GlobalUnlock(block);
    if (ok && OpenClipboard(owner)) {
        ok = EmptyClipboard() && SetClipboardData(CF_UNICODETEXT, block) != NULL;
        CloseClipboard();
    } else ok = false;
    if (!ok) GlobalFree(block);
    return ok;
}
