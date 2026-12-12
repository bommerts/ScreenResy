#include "app.h"
#include "display.h"
#include "resource.h"

#include <commctrl.h>
#include <shellapi.h>
#include <stdlib.h>
#include <strsafe.h>

#define KEEP_TIMEOUT_SECONDS 15
#define KEEP_TIMER           1

// The displays in the Display list; each list item carries its index here.
static Display g_displays[DISPLAY_MAX];
static int g_displayCount;

// The modes of the selected display.
static DisplayMode *g_modes;
static int g_modeCount;
static DisplayMode g_current;
static ScaleInfo g_scale;
static int g_preferredScale;

// Guards against WM_DISPLAYCHANGE reloading state mid-Apply.
static BOOL g_applying;

static HICON g_iconBig;
static HICON g_iconSmall;

static void ShowError(HWND dialog, const WCHAR *message)
{
    MessageBoxW(dialog, message, APP_NAME, MB_OK | MB_ICONWARNING);
}

// Each list item carries a number (its "data") saying what it stands for.

static void ComboAdd(HWND combo, const WCHAR *text, LPARAM data)
{
    LRESULT index = SendMessageW(combo, CB_ADDSTRING, 0, (LPARAM)text);
    if (index >= 0)
        SendMessageW(combo, CB_SETITEMDATA, (WPARAM)index, data);
}

// Selects the item carrying `data`. Returns FALSE, with nothing selected, if there is none.
static BOOL ComboSelect(HWND combo, LPARAM data)
{
    LRESULT count = SendMessageW(combo, CB_GETCOUNT, 0, 0);
    for (LRESULT i = 0; i < count; i++) {
        if (SendMessageW(combo, CB_GETITEMDATA, (WPARAM)i, 0) == data) {
            SendMessageW(combo, CB_SETCURSEL, (WPARAM)i, 0);
            return TRUE;
        }
    }
    SendMessageW(combo, CB_SETCURSEL, (WPARAM)-1, 0);
    return FALSE;
}

static BOOL ComboSelected(HWND combo, LPARAM *data)
{
    LRESULT index = SendMessageW(combo, CB_GETCURSEL, 0, 0);
    if (index == CB_ERR)
        return FALSE;
    *data = SendMessageW(combo, CB_GETITEMDATA, (WPARAM)index, 0);
    return *data != CB_ERR;
}

static void UpdateApplyEnabled(HWND dialog)
{
    LPARAM unused;
    BOOL ready = ComboSelected(GetDlgItem(dialog, IDC_DISPLAY), &unused)
        && ComboSelected(GetDlgItem(dialog, IDC_RESOLUTION), &unused)
        && ComboSelected(GetDlgItem(dialog, IDC_REFRESH), &unused);
    EnableWindow(GetDlgItem(dialog, IDOK), ready);
}

// Keeps a window inside the work area of its nearest monitor (useful after shrinking resolution).
static void EnsureWindowOnScreen(HWND window)
{
    RECT rect;
    if (!GetWindowRect(window, &rect))
        return;

    HMONITOR monitor = MonitorFromWindow(window, MONITOR_DEFAULTTONEAREST);
    MONITORINFO info = { .cbSize = sizeof info };
    if (!GetMonitorInfoW(monitor, &info))
        return;

    int width = rect.right - rect.left;
    int height = rect.bottom - rect.top;
    int x = rect.left;
    int y = rect.top;

    if (x + width > info.rcWork.right)
        x = info.rcWork.right - width;
    if (y + height > info.rcWork.bottom)
        y = info.rcWork.bottom - height;
    if (x < info.rcWork.left)
        x = info.rcWork.left;
    if (y < info.rcWork.top)
        y = info.rcWork.top;

    if (x != rect.left || y != rect.top)
        SetWindowPos(window, NULL, x, y, 0, 0, SWP_NOSIZE | SWP_NOZORDER | SWP_NOACTIVATE);
}

// Centers a child dialog on its parent's monitor work area so it is always visible.
static void CenterOnParentMonitor(HWND dialog)
{
    RECT rect;
    if (!GetWindowRect(dialog, &rect))
        return;

    HWND owner = GetParent(dialog);
    HMONITOR monitor = MonitorFromWindow(owner != NULL ? owner : dialog, MONITOR_DEFAULTTONEAREST);
    MONITORINFO info = { .cbSize = sizeof info };
    if (!GetMonitorInfoW(monitor, &info))
        return;

    int width = rect.right - rect.left;
    int height = rect.bottom - rect.top;
    int x = info.rcWork.left + ((info.rcWork.right - info.rcWork.left) - width) / 2;
    int y = info.rcWork.top + ((info.rcWork.bottom - info.rcWork.top) - height) / 2;
    SetWindowPos(dialog, NULL, x, y, 0, 0, SWP_NOSIZE | SWP_NOZORDER | SWP_NOACTIVATE);
}

// Formats the About line from APP_COPYRIGHT_W, replacing "(C)" with a real copyright sign.
static void FormatAboutText(WCHAR *buffer, size_t length)
{
    WCHAR copyright[128];
    const WCHAR *src = APP_COPYRIGHT_W;
    size_t used = 0;

    while (*src != L'\0' && used + 1 < ARRAYSIZE(copyright)) {
        if (src[0] == L'(' && (src[1] == L'C' || src[1] == L'c') && src[2] == L')') {
            copyright[used++] = 0x00A9;
            src += 3;
        } else {
            copyright[used++] = *src++;
        }
    }
    copyright[used] = L'\0';
    StringCchPrintfW(buffer, length, L"%ls %ls  \x00B7  %ls", APP_NAME, APP_VERSION_W, copyright);
}

// Lists the refresh rates of the selected resolution, keeping `preferred` if it has it.
static void LoadRefreshRates(HWND dialog, int preferred)
{
    HWND refresh = GetDlgItem(dialog, IDC_REFRESH);
    LPARAM resolution;

    SendMessageW(refresh, WM_SETREDRAW, FALSE, 0);
    SendMessageW(refresh, CB_RESETCONTENT, 0, 0);

    if (ComboSelected(GetDlgItem(dialog, IDC_RESOLUTION), &resolution)) {
        for (int i = 0; i < g_modeCount; i++) {
            if (MAKELPARAM(g_modes[i].width, g_modes[i].height) == resolution) {
                WCHAR text[32];
                StringCchPrintfW(text, ARRAYSIZE(text), L"%d Hz", g_modes[i].frequency);
                ComboAdd(refresh, text, g_modes[i].frequency);
            }
        }

        if (!ComboSelect(refresh, preferred))
            SendMessageW(refresh, CB_SETCURSEL, 0, 0); // the highest
    }

    SendMessageW(refresh, WM_SETREDRAW, TRUE, 0);
    InvalidateRect(refresh, NULL, TRUE);
    UpdateApplyEnabled(dialog);
}

static void LoadScaleChoices(HWND combo, const ScaleInfo *info, int preferred)
{
    SendMessageW(combo, WM_SETREDRAW, FALSE, 0);
    SendMessageW(combo, CB_RESETCONTENT, 0, 0);
    if (info != NULL) {
        for (int i = 0; i < ScaleStepCount && ScaleSteps[i] <= info->maximum; i++) {
            WCHAR text[64];
            StringCchPrintfW(text, ARRAYSIZE(text),
                ScaleSteps[i] == info->recommended ? L"%d%% (recommended)" : L"%d%%", ScaleSteps[i]);
            ComboAdd(combo, text, ScaleSteps[i]);
        }
        if (!ComboSelect(combo, preferred))
            ComboSelect(combo, info->current);
    }
    SendMessageW(combo, WM_SETREDRAW, TRUE, 0);
    InvalidateRect(combo, NULL, TRUE);
    EnableWindow(combo, info != NULL);
}

// Windows reports limits only for the active resolution. Offer the new list
// during the preview instead of showing limits from the old resolution.
static void UpdateScaleChoices(HWND dialog)
{
    HWND combo = GetDlgItem(dialog, IDC_SCALE);
    LPARAM resolution;
    BOOL same = ComboSelected(GetDlgItem(dialog, IDC_RESOLUTION), &resolution)
        && resolution == MAKELPARAM(g_current.width, g_current.height);
    LoadScaleChoices(combo, same && g_scale.current != 0 ? &g_scale : NULL, g_preferredScale);
    if (!same && g_scale.current != 0) {
        ComboAdd(combo, L"Choose after Apply", 0);
        ComboSelect(combo, 0);
    }
}

// Shows what the selected display supports, with its current settings selected.
static void LoadSettings(HWND dialog)
{
    HWND resolution = GetDlgItem(dialog, IDC_RESOLUTION);
    HWND refresh = GetDlgItem(dialog, IDC_REFRESH);
    HWND scale = GetDlgItem(dialog, IDC_SCALE);
    LPARAM index;
    WCHAR error[DISPLAY_ERROR_LENGTH];
    WCHAR summary[128];
    WCHAR text[64];

    SendMessageW(resolution, CB_RESETCONTENT, 0, 0);
    SendMessageW(refresh, CB_RESETCONTENT, 0, 0);
    SendMessageW(scale, CB_RESETCONTENT, 0, 0);
    EnableWindow(scale, FALSE);
    g_preferredScale = 0;
    ZeroMemory(&g_scale, sizeof g_scale);
    SetDlgItemTextW(dialog, IDC_CURRENT, L"");
    EnableWindow(GetDlgItem(dialog, IDOK), FALSE);
    free(g_modes);
    g_modes = NULL;
    g_modeCount = 0;

    if (!ComboSelected(GetDlgItem(dialog, IDC_DISPLAY), &index))
        return;
    const Display *display = &g_displays[index];

    if (!DisplayGetCurrentMode(display, &g_current, error) || !DisplayGetModes(display, &g_modes, &g_modeCount, error)) {
        ShowError(dialog, error);
        return;
    }

    // Modes are sorted, so each resolution's refresh rates sit together: list its first one.
    SendMessageW(resolution, WM_SETREDRAW, FALSE, 0);
    SendMessageW(resolution, CB_INITSTORAGE, 64, 64 * 16 * sizeof(WCHAR));
    for (int i = 0; i < g_modeCount; i++) {
        if (i == 0 || g_modes[i].width != g_modes[i - 1].width || g_modes[i].height != g_modes[i - 1].height) {
            StringCchPrintfW(text, ARRAYSIZE(text), L"%d \x00D7 %d", g_modes[i].width, g_modes[i].height);
            ComboAdd(resolution, text, MAKELPARAM(g_modes[i].width, g_modes[i].height));
        }
    }
    ComboSelect(resolution, MAKELPARAM(g_current.width, g_current.height));
    SendMessageW(resolution, WM_SETREDRAW, TRUE, 0);
    InvalidateRect(resolution, NULL, TRUE);

    LoadRefreshRates(dialog, g_current.frequency);

    StringCchPrintfW(summary, ARRAYSIZE(summary), L"Current:  %d \x00D7 %d,  %d Hz",
        g_current.width, g_current.height, g_current.frequency);

    // Scale comes from an undocumented part of Windows, so the rest must work without it.
    if (DisplayGetScale(display, &g_scale, error)) {
        StringCchPrintfW(text, ARRAYSIZE(text), L",  %d%%", g_scale.current);
        StringCchCatW(summary, ARRAYSIZE(summary), text);
    }
    UpdateScaleChoices(dialog);

    SetDlgItemTextW(dialog, IDC_CURRENT, summary);
    UpdateApplyEnabled(dialog);
}

// Fills the display list, then the settings of the selected display. Selects the display named
// `deviceName`, or the primary one if that is NULL or gone.
static void LoadDisplays(HWND dialog, const WCHAR *deviceName)
{
    HWND combo = GetDlgItem(dialog, IDC_DISPLAY);
    WCHAR error[DISPLAY_ERROR_LENGTH];
    int selected = -1;

    SendMessageW(combo, WM_SETREDRAW, FALSE, 0);
    SendMessageW(combo, CB_RESETCONTENT, 0, 0);
    if (!DisplayGetAll(g_displays, &g_displayCount, error)) {
        g_displayCount = 0;
        ShowError(dialog, error);
    }

    for (int i = 0; i < g_displayCount; i++) {
        WCHAR text[128];
        StringCchPrintfW(text, ARRAYSIZE(text), L"%d: %ls%ls", g_displays[i].number, g_displays[i].friendlyName,
            g_displays[i].isPrimary ? L" (primary)" : L"");
        ComboAdd(combo, text, i);

        if (deviceName != NULL && wcscmp(g_displays[i].deviceName, deviceName) == 0)
            selected = i;
    }
    if (selected < 0) {
        const Display *primary = DisplayFind(g_displays, g_displayCount, 0);
        if (primary != NULL)
            selected = (int)(primary - g_displays);
    }
    if (selected >= 0)
        ComboSelect(combo, selected);

    SendMessageW(combo, WM_SETREDRAW, TRUE, 0);
    InvalidateRect(combo, NULL, TRUE);

    LoadSettings(dialog);
    if (selected < 0 && g_displayCount > 0)
        SetDlgItemTextW(dialog, IDC_CURRENT, L"Select a display to continue.");
}

static void UpdateCountdown(HWND dialog, int secondsLeft)
{
    WCHAR text[96];
    StringCchPrintfW(text, ARRAYSIZE(text), L"Reverting to the previous display settings in %d second%ls.",
        secondsLeft, secondsLeft == 1 ? L"" : L"s");
    SetDlgItemTextW(dialog, IDC_COUNTDOWN, text);
}

typedef struct KeepState {
    const ScaleInfo *available;
    int scale;
    ULONGLONG deadline;
} KeepState;

static INT_PTR CALLBACK KeepProc(HWND dialog, UINT message, WPARAM wParam, LPARAM lParam)
{
    KeepState *state = (KeepState *)GetWindowLongPtrW(dialog, DWLP_USER);

    switch (message) {
    case WM_INITDIALOG:
        state = (KeepState *)lParam;
        SetWindowLongPtrW(dialog, DWLP_USER, lParam);
        state->deadline = GetTickCount64() + KEEP_TIMEOUT_SECONDS * 1000;
        if (SetTimer(dialog, KEEP_TIMER, 1000, NULL) == 0) {
            EndDialog(dialog, -1);
            return TRUE;
        }
        UpdateCountdown(dialog, KEEP_TIMEOUT_SECONDS);
        LoadScaleChoices(GetDlgItem(dialog, IDC_SCALE), state->available, state->scale);
        CenterOnParentMonitor(dialog);
        return TRUE;

    case WM_TIMER: {
        if (wParam != KEEP_TIMER || state == NULL)
            break;
        ULONGLONG now = GetTickCount64();
        if (now >= state->deadline)
            EndDialog(dialog, IDCANCEL);
        else
            UpdateCountdown(dialog, (int)((state->deadline - now + 999) / 1000));
        return TRUE;
    }

    case WM_COMMAND:
        if (LOWORD(wParam) == IDCANCEL) {
            EndDialog(dialog, IDCANCEL);
            return TRUE;
        }
        if (LOWORD(wParam) == IDOK && state != NULL) {
            LPARAM scale = 0;
            ComboSelected(GetDlgItem(dialog, IDC_SCALE), &scale);
            state->scale = (int)scale;
            EndDialog(dialog, GetTickCount64() < state->deadline ? IDOK : IDCANCEL);
            return TRUE;
        }
        break;

    case WM_DESTROY:
        KillTimer(dialog, KEEP_TIMER);
        break;
    }
    return FALSE;
}

static int ConfirmMode(HWND owner, const ScaleInfo *available, int *scale)
{
    KeepState state = { available, *scale, 0 };
    INT_PTR answer = DialogBoxParamW(GetModuleHandleW(NULL), MAKEINTRESOURCEW(IDD_KEEP),
        owner, KeepProc, (LPARAM)&state);
    if (answer == IDOK)
        *scale = state.scale;
    return (int)answer;
}

static void Apply(HWND dialog)
{
    LPARAM index;
    LPARAM resolution;
    LPARAM refresh;
    WCHAR error[DISPLAY_ERROR_LENGTH] = L"";
    WCHAR deviceName[CCHDEVICENAME];

    if (!ComboSelected(GetDlgItem(dialog, IDC_DISPLAY), &index)
        || !ComboSelected(GetDlgItem(dialog, IDC_RESOLUTION), &resolution)
        || !ComboSelected(GetDlgItem(dialog, IDC_REFRESH), &refresh))
        return;

    const Display *display = &g_displays[index];
    StringCchCopyW(deviceName, ARRAYSIZE(deviceName), display->deviceName);
    DisplayMode mode = { LOWORD(resolution), HIWORD(resolution), (int)refresh };

    g_applying = TRUE;
    BOOL ok = DisplayApply(display, &mode, g_preferredScale, dialog, ConfirmMode, error);
    g_applying = FALSE;

    if (!ok)
        ShowError(dialog, error);

    LoadDisplays(dialog, deviceName);
    EnsureWindowOnScreen(dialog);
}

static INT_PTR CALLBACK MainProc(HWND dialog, UINT message, WPARAM wParam, LPARAM lParam)
{
    switch (message) {
    case WM_INITDIALOG: {
        HINSTANCE instance = GetModuleHandleW(NULL);
        g_iconBig = (HICON)LoadImageW(instance, MAKEINTRESOURCEW(IDI_APP), IMAGE_ICON,
            GetSystemMetrics(SM_CXICON), GetSystemMetrics(SM_CYICON), LR_DEFAULTCOLOR);
        g_iconSmall = (HICON)LoadImageW(instance, MAKEINTRESOURCEW(IDI_APP), IMAGE_ICON,
            GetSystemMetrics(SM_CXSMICON), GetSystemMetrics(SM_CYSMICON), LR_DEFAULTCOLOR);
        if (g_iconBig != NULL)
            SendMessageW(dialog, WM_SETICON, ICON_BIG, (LPARAM)g_iconBig);
        if (g_iconSmall != NULL)
            SendMessageW(dialog, WM_SETICON, ICON_SMALL, (LPARAM)g_iconSmall);

        WCHAR about[160];
        FormatAboutText(about, ARRAYSIZE(about));
        SetWindowTextW(dialog, APP_NAME L" " APP_VERSION_W);
        SetDlgItemTextW(dialog, IDC_ABOUT, about);
        SetDlgItemTextW(dialog, IDC_AUTHOR, L"<a>" APP_AUTHOR_URL L"</a>");
        SendDlgItemMessageW(dialog, IDC_RESOLUTION, CB_SETMINVISIBLE, 16, 0);
        SendDlgItemMessageW(dialog, IDC_REFRESH, CB_SETMINVISIBLE, 16, 0);
        LoadDisplays(dialog, NULL);
        return TRUE;
    }

    case WM_DISPLAYCHANGE:
        if (!g_applying) {
            WCHAR deviceName[CCHDEVICENAME] = L"";
            LPARAM index;
            if (ComboSelected(GetDlgItem(dialog, IDC_DISPLAY), &index) && index >= 0 && index < g_displayCount)
                StringCchCopyW(deviceName, ARRAYSIZE(deviceName), g_displays[index].deviceName);
            LoadDisplays(dialog, deviceName[0] != L'\0' ? deviceName : NULL);
            EnsureWindowOnScreen(dialog);
        }
        return TRUE;

    case WM_COMMAND:
        switch (LOWORD(wParam)) {
        case IDC_DISPLAY:
            if (HIWORD(wParam) == CBN_SELCHANGE)
                LoadSettings(dialog);
            return TRUE;

        case IDC_RESOLUTION:
            if (HIWORD(wParam) == CBN_SELCHANGE) {
                LPARAM refresh = 0;
                ComboSelected(GetDlgItem(dialog, IDC_REFRESH), &refresh);
                LoadRefreshRates(dialog, (int)refresh);
                UpdateScaleChoices(dialog);
            }
            return TRUE;

        case IDC_SCALE:
            if (HIWORD(wParam) == CBN_SELCHANGE) {
                LPARAM selected;
                if (ComboSelected(GetDlgItem(dialog, IDC_SCALE), &selected))
                    g_preferredScale = (int)selected;
            }
            return TRUE;

        case IDC_REFRESH:
            if (HIWORD(wParam) == CBN_SELCHANGE)
                UpdateApplyEnabled(dialog);
            return TRUE;

        case IDOK:
            Apply(dialog);
            return TRUE;

        case IDCANCEL:
            EndDialog(dialog, 0);
            return TRUE;
        }
        break;

    case WM_NOTIFY: {
        const NMHDR *header = (const NMHDR *)lParam;
        if (header->idFrom == IDC_AUTHOR && (header->code == NM_CLICK || header->code == NM_RETURN)) {
            ShellExecuteW(dialog, L"open", APP_AUTHOR_URL, NULL, NULL, SW_SHOWNORMAL);
            return TRUE;
        }
        break;
    }

    case WM_CTLCOLORSTATIC: {
        // The two informational lines are drawn in grey.
        int id = GetDlgCtrlID((HWND)lParam);
        if (id == IDC_CURRENT || id == IDC_ABOUT) {
            SetTextColor((HDC)wParam, GetSysColor(COLOR_GRAYTEXT));
            SetBkColor((HDC)wParam, GetSysColor(COLOR_BTNFACE));
            return (INT_PTR)GetSysColorBrush(COLOR_BTNFACE);
        }
        break;
    }

    case WM_DESTROY:
        if (g_iconBig != NULL) {
            DestroyIcon(g_iconBig);
            g_iconBig = NULL;
        }
        if (g_iconSmall != NULL) {
            DestroyIcon(g_iconSmall);
            g_iconSmall = NULL;
        }
        break;
    }
    return FALSE;
}

int WindowRun(void)
{
    INITCOMMONCONTROLSEX controls = { sizeof controls, ICC_STANDARD_CLASSES | ICC_LINK_CLASS };
    InitCommonControlsEx(&controls);

    INT_PTR result = DialogBoxParamW(GetModuleHandleW(NULL), MAKEINTRESOURCEW(IDD_MAIN), NULL, MainProc, 0);
    free(g_modes);
    g_modes = NULL;
    g_modeCount = 0;

    if (result == -1) {
        MessageBoxW(NULL, L"The ScreenResy window could not be opened.", APP_NAME, MB_OK | MB_ICONERROR);
        return 1;
    }
    return 0;
}
