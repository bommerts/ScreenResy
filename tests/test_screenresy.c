#include "app.h"
#include "display.h"
#include "resource.h"

#include <stdio.h>
#include <string.h>
#include <strsafe.h>

static int g_failures = 0;
static int g_checks = 0;

static void Check(BOOL condition, const char *name)
{
    g_checks++;
    if (!condition) {
        fprintf(stderr, "FAIL: %s\n", name);
        g_failures++;
    }
}

// DISPLAY2 is primary. Its live mode differs from the saved mode, and
// Windows lowers the maximum scale when switching to 1920 x 1080.
static const DisplayMode initial = { 2560, 1440, 75 };
static const DisplayMode saved = { 1920, 1080, 60 };
static const WCHAR secondary[] = L"\\\\.\\DISPLAY1";
static const WCHAR primary[] = L"\\\\.\\DISPLAY2";

enum DialogAction { KEEP, REVERT, TIMEOUT, LATE_KEEP, NO_TIMER, NO_DIALOG, NO_PRIMARY };
static struct {
    DisplayMode active, registry;
    int scale, modeWrites, saves, scaleWrites, target;
    BOOL noPrimary, noDpi, failTest, failScale, failSave, failRead, failRestore, wrongMode;
    BOOL restart, ignoreScale;
    int errors;
    enum DialogAction action;
    INT_PTR answer;
    ULONGLONG now;
} fake;

static void Reset(void)
{
    ZeroMemory(&fake, sizeof fake);
    fake.active = initial;
    fake.registry = saved;
    fake.scale = 150;
}

static BOOL Same(DisplayMode a, DisplayMode b)
{
    return a.width == b.width && a.height == b.height && a.frequency == b.frequency;
}

static BOOL Restored(void)
{
    return Same(fake.active, initial) && Same(fake.registry, saved) && fake.scale == 150;
}

LONG FakeBufferSizes(UINT32 flags, UINT32 *paths, UINT32 *modes)
{
    Check(flags == QDC_ONLY_ACTIVE_PATHS, "queries active displays");
    *paths = 2;
    *modes = 0;
    return ERROR_SUCCESS;
}

LONG FakeQuery(UINT32 flags, UINT32 *count, DISPLAYCONFIG_PATH_INFO *paths,
    UINT32 *modes, DISPLAYCONFIG_MODE_INFO *info, DISPLAYCONFIG_TOPOLOGY_ID *topology)
{
    (void)flags;
    (void)modes;
    (void)info;
    (void)topology;
    for (UINT32 i = 0; i < *count; i++)
        paths[i].sourceInfo.id = i + 1;
    return ERROR_SUCCESS;
}

LONG FakeGetInfo(DISPLAYCONFIG_DEVICE_INFO_HEADER *request)
{
    if (request->type == DISPLAYCONFIG_DEVICE_INFO_GET_SOURCE_NAME) {
        DISPLAYCONFIG_SOURCE_DEVICE_NAME *source = (DISPLAYCONFIG_SOURCE_DEVICE_NAME *)request;
        StringCchCopyW(source->viewGdiDeviceName, CCHDEVICENAME, request->id == 2 ? primary : secondary);
        return ERROR_SUCCESS;
    }
    if ((int)request->type != -3 || fake.noDpi)
        return ERROR_NOT_SUPPORTED;
    INT32 *steps = (INT32 *)(request + 1);
    steps[0] = -1;
    steps[1] = (fake.scale - 125) / 25;
    steps[2] = fake.active.width == 1920 ? 0 : 3;
    return ERROR_SUCCESS;
}

LONG FakeSetInfo(DISPLAYCONFIG_DEVICE_INFO_HEADER *request)
{
    Check((int)request->type == -4, "writes DPI only");
    fake.target = (int)request->id;
    fake.scaleWrites++;
    if (fake.ignoreScale)
        return ERROR_SUCCESS;
    fake.scale = 125 + 25 * *(INT32 *)(request + 1);
    // Simulate a driver failing after a partial change.
    if (fake.failScale && fake.scaleWrites == 1)
        return ERROR_GEN_FAILURE;
    return ERROR_SUCCESS;
}

BOOL FakeEnum(LPCWSTR name, DWORD index, DEVMODEW *mode, DWORD flags)
{
    (void)flags;
    DisplayMode value;
    if (index == ENUM_CURRENT_SETTINGS) {
        if (fake.failRead && fake.modeWrites == 1)
            return FALSE;
        value = fake.active;
    } else if (index == ENUM_REGISTRY_SETTINGS)
        value = fake.registry;
    else if (index == 0)
        value = initial;
    else if (index == 1)
        value = saved;
    else
        return FALSE;
    mode->dmFields = DM_PELSWIDTH | DM_PELSHEIGHT | DM_DISPLAYFREQUENCY | DM_POSITION;
    mode->dmPosition.x = wcscmp(name, primary) == 0 ? 0 : -2560;
    mode->dmPosition.y = 0;
    if (fake.noPrimary)
        mode->dmFields &= ~(DWORD)DM_POSITION;
    mode->dmPelsWidth = (DWORD)value.width;
    mode->dmPelsHeight = (DWORD)value.height;
    mode->dmDisplayFrequency = (DWORD)value.frequency;
    return TRUE;
}

LONG FakeChange(LPCWSTR name, DEVMODEW *mode, HWND window, DWORD flags, LPVOID extra)
{
    (void)window;
    (void)extra;
    fake.target = wcscmp(name, primary) == 0 ? 2 : 1;
    if (flags == CDS_TEST)
        return fake.failTest ? DISP_CHANGE_BADMODE : DISP_CHANGE_SUCCESSFUL;
    if (mode == NULL) {
        fake.active = fake.registry;
        return DISP_CHANGE_SUCCESSFUL;
    }
    DisplayMode value = { (int)mode->dmPelsWidth, (int)mode->dmPelsHeight,
        (mode->dmFields & DM_DISPLAYFREQUENCY) ? (int)mode->dmDisplayFrequency : 60 };
    if (flags == (CDS_UPDATEREGISTRY | CDS_NORESET)) {
        fake.saves++;
        if (fake.failSave)
            return DISP_CHANGE_NOTUPDATED;
        fake.registry = value;
        if (fake.restart && fake.saves == 1)
            return DISP_CHANGE_RESTART;
    } else {
        Check(flags == 0, "all live mode changes are temporary");
        fake.modeWrites++;
        if (fake.failRestore && fake.modeWrites > 1)
            return DISP_CHANGE_FAILED;
        fake.active = value;
        if (fake.wrongMode && fake.modeWrites == 1)
            fake.active.frequency = 59;
        if (value.width == 1920 && fake.scale > 125)
            fake.scale = 125;
    }
    return DISP_CHANGE_SUCCESSFUL;
}

UINT_PTR FakeTimer(HWND window, UINT_PTR id, UINT ms, TIMERPROC proc)
{
    (void)window;
    (void)ms;
    (void)proc;
    return fake.action == NO_TIMER ? 0 : id;
}

ULONGLONG FakeClock(void)
{
    return fake.now;
}

BOOL FakeEndDialog(HWND window, INT_PTR answer)
{
    (void)window;
    fake.answer = answer;
    return TRUE;
}

int FakeMessage(HWND window, LPCWSTR message, LPCWSTR caption, UINT flags)
{
    (void)window;
    (void)message;
    (void)caption;
    (void)flags;
    fake.errors++;
    return IDOK;
}

static void SelectItem(HWND dialog, int id, int index)
{
    Check(SendDlgItemMessageW(dialog, id, CB_SETCURSEL, (WPARAM)index, 0) == index, "select dialog item");
    SendMessageW(dialog, WM_COMMAND, MAKEWPARAM(id, CBN_SELCHANGE), (LPARAM)GetDlgItem(dialog, id));
}

// Exercise the actual dialog procedures with hidden controls and no message loop.
INT_PTR FakeDialog(HINSTANCE instance, LPCWSTR resource, HWND owner, DLGPROC proc, LPARAM param)
{
    BOOL mainDialog = resource == MAKEINTRESOURCEW(IDD_MAIN);
    if (!mainDialog && fake.action == NO_DIALOG)
        return -1;
    HWND dialog = CreateDialogParamW(instance, resource, owner, proc, param);
    Check(dialog != NULL, "create hidden dialog from app resources");
    if (dialog == NULL)
        return -1;
    HWND scale = GetDlgItem(dialog, IDC_SCALE);
    if (mainDialog) {
        if (fake.action == NO_PRIMARY) {
            Check(SendDlgItemMessageW(dialog, IDC_DISPLAY, CB_GETCURSEL, 0, 0) == CB_ERR,
                "no automatic selection without a primary");
            Check(!IsWindowEnabled(GetDlgItem(dialog, IDOK)), "Apply disabled until explicit display selection");
        } else {
            Check(SendMessageW(scale, CB_GETCOUNT, 0, 0) == 5, "initial maximum scale is 200%");
            SelectItem(dialog, IDC_SCALE, 4);
            SelectItem(dialog, IDC_RESOLUTION, 1);
            Check(!IsWindowEnabled(scale) && SendMessageW(scale, CB_GETCOUNT, 0, 0) == 1,
                "old scale choices hidden for a pending resolution");
            SelectItem(dialog, IDC_RESOLUTION, 0);
            Check(IsWindowEnabled(scale) && SendMessageW(scale, CB_GETCURSEL, 0, 0) == 4,
                "returning to the active resolution preserves the selection");
            SelectItem(dialog, IDC_RESOLUTION, 1);
            SendMessageW(dialog, WM_COMMAND, IDOK, 0);
        }
    } else if (fake.action == NO_TIMER) {
        Check(fake.answer == -1, "timer failure ends confirmation immediately");
    } else {
        Check(SendMessageW(scale, CB_GETCOUNT, 0, 0) == 2, "preview lists only 100% and 125%");
        Check(SendMessageW(scale, CB_GETCURSEL, 0, 0) == 1, "old unsupported choice replaced by current scale");
        Check(fake.saves == 0, "no save before Keep");
        SelectItem(dialog, IDC_SCALE, 0);
        if (fake.action == TIMEOUT || fake.action == LATE_KEEP) {
            fake.now = 14999;
            SendMessageW(dialog, WM_TIMER, 1, 0);
            Check(fake.answer == 0, "still waiting before 15 seconds");
            fake.now = 15000;
            SendMessageW(dialog, WM_TIMER, 2, 0);
            Check(fake.answer == 0, "ignore unrelated timer");
            if (fake.action == TIMEOUT)
                SendMessageW(dialog, WM_TIMER, 1, 0);
            else
                SendMessageW(dialog, WM_COMMAND, IDOK, 0);
            Check(fake.answer == IDCANCEL, "elapsed time prevents late confirmation");
        } else
            SendMessageW(dialog, WM_COMMAND, fake.action == KEEP ? IDOK : IDCANCEL, 0);
    }
    DestroyWindow(dialog);
    return mainDialog ? 0 : fake.answer;
}

static int RunCli(wchar_t **argv, int argc)
{
    return CommandLineRun(argc, argv);
}

static void TestScaleSteps(void)
{
    Check(DisplayIsScaleStep(100), "scale 100 is valid");
    Check(DisplayIsScaleStep(125), "scale 125 is valid");
    Check(DisplayIsScaleStep(250), "scale 250 is valid");
    Check(DisplayIsScaleStep(500), "scale 500 is valid");
    Check(!DisplayIsScaleStep(0), "scale 0 is invalid");
    Check(!DisplayIsScaleStep(-100), "scale -100 is invalid");
    Check(!DisplayIsScaleStep(110), "scale 110 is invalid");
    Check(!DisplayIsScaleStep(275), "scale 275 is invalid");
    Check(!DisplayIsScaleStep(525), "scale 525 is invalid");

    WCHAR buffer[128];
    DisplayFormatScaleSteps(buffer, ARRAYSIZE(buffer));
    Check(wcscmp(buffer, L"100, 125, 150, 175, 200, 225, 250, 300, 350, 400, 450, 500") == 0,
        "format scale steps full");

    WCHAR smallBuffer[8];
    DisplayFormatScaleSteps(smallBuffer, ARRAYSIZE(smallBuffer));
    Check(smallBuffer[ARRAYSIZE(smallBuffer) - 1] == L'\0' || wcslen(smallBuffer) < ARRAYSIZE(smallBuffer),
        "format scale steps small buffer null terminated");

    DisplayFormatScaleSteps(smallBuffer, 0); // must not crash
}

static void TestDisplayParseNumber(void)
{
    Check(DisplayParseNumber(L"\\\\.\\DISPLAY1") == 1, "parse DISPLAY1");
    Check(DisplayParseNumber(L"\\\\.\\DISPLAY11") == 11, "parse DISPLAY11");
    Check(DisplayParseNumber(L"\\\\.\\DISPLAY") == 0, "parse DISPLAY without digits");
    Check(DisplayParseNumber(NULL) == 0, "parse NULL device name");
    Check(DisplayParseNumber(L"\\\\.\\DISPLAY999999999999999999") > 0, "parse huge digits without overflow");
}

static void TestCommandLineParsing(void)
{
    {
        wchar_t *args[] = { L"--version" };
        Check(RunCli(args, ARRAYSIZE(args)) == 0, "--version exits 0");
    }
    {
        wchar_t *args[] = { L"--help" };
        Check(RunCli(args, ARRAYSIZE(args)) == 0, "--help exits 0");
    }
    {
        wchar_t *args[] = { L"-x", L"1920" };
        Check(RunCli(args, ARRAYSIZE(args)) == 1, "-x without -y exits 1");
    }
    {
        wchar_t *args[] = { L"--unknown" };
        Check(RunCli(args, ARRAYSIZE(args)) == 1, "unknown option exits 1");
    }
    {
        wchar_t *args[] = { L"-x", L"0", L"-y", L"1080" };
        Check(RunCli(args, ARRAYSIZE(args)) == 1, "zero width exits 1");
    }
    {
        wchar_t *args[] = { L"-x", L"+1920", L"-y", L"1080" };
        Check(RunCli(args, ARRAYSIZE(args)) == 1, "signed width exits 1");
    }
    {
        wchar_t *args[] = { L"-x", L" 1920", L"-y", L"1080" };
        Check(RunCli(args, ARRAYSIZE(args)) == 1, "leading-space width exits 1");
    }
    {
        wchar_t *args[] = { L"--width=" };
        Check(RunCli(args, ARRAYSIZE(args)) == 1, "empty inline value exits 1");
    }
    {
        wchar_t *args[] = { L"--list=1" };
        Check(RunCli(args, ARRAYSIZE(args)) == 1, "flag with inline value exits 1");
    }
    {
        wchar_t *args[] = { L"-m", L"9999", L"--list" };
        Check(RunCli(args, ARRAYSIZE(args)) == 1, "--list with missing monitor exits 1");
    }
    {
        wchar_t *args[] = { L"--width=1920", L"--height=1080", L"--refresh=60Hz", L"--scale=125%", L"--monitor=9999" };
        Check(RunCli(args, ARRAYSIZE(args)) == 1, "inline = syntax with units parses cleanly and reaches monitor check");
    }
    {
        wchar_t *args[] = { L"-d", L"110%" };
        Check(RunCli(args, ARRAYSIZE(args)) == 2, "unsupported scale step with % exits 2 before applying");
    }
    {
        wchar_t *args[] = { L"-d", L"125%%" };
        Check(RunCli(args, ARRAYSIZE(args)) == 1, "double percent sign exits 1");
    }
    {
        wchar_t *args[] = { L"-r", L"60fps" };
        Check(RunCli(args, ARRAYSIZE(args)) == 1, "invalid refresh suffix exits 1");
    }
}

static void TestDisplayChanges(void)
{
    wchar_t *combined[] = { L"--width=1920", L"--height=1080", L"--refresh=60Hz", L"--scale=100%" };
    wchar_t *resolution[] = { L"-x", L"1920", L"-y", L"1080" };
    wchar_t *same[] = { L"-x", L"2560", L"-y", L"1440" };
    wchar_t *scale[] = { L"-d", L"125" };
    wchar_t *explicitMonitor[] = { L"-m", L"1", L"-d", L"125%" };
    wchar_t *tooLarge[] = { L"-x", L"1920", L"-y", L"1080", L"-d", L"200" };
    wchar_t *invalid[] = { L"-x", L"1920", L"-y", L"1080", L"-d", L"110" };

    Reset();
    Check(RunCli(combined, ARRAYSIZE(combined)) == 0 && fake.target == 2 && fake.scale == 100
        && fake.modeWrites == 1 && fake.saves == 1 && Same(fake.active, saved),
        "combined changes succeed on primary display");
    Reset();
    Check(RunCli(same, ARRAYSIZE(same)) == 0 && fake.modeWrites == 0 && Same(fake.registry, initial),
        "save matching mode without resetting refresh or flashing");
    Reset();
    fake.noPrimary = TRUE;
    Check(RunCli(scale, ARRAYSIZE(scale)) == 2 && fake.scaleWrites == 0,
        "missing primary does not change the first display");
    Check(RunCli(explicitMonitor, ARRAYSIZE(explicitMonitor)) == 0 && fake.target == 1
        && fake.scale == 125 && fake.modeWrites == 0 && fake.saves == 0,
        "explicit secondary display still works");
    Display displays[] = { { .isPrimary = TRUE }, { .isPrimary = TRUE } };
    Check(DisplayFind(displays, 2, 0) == NULL, "ambiguous primary is rejected");

    Reset();
    Check(RunCli(invalid, ARRAYSIZE(invalid)) == 2 && fake.modeWrites == 0, "invalid step rejected upfront");
    Check(RunCli(tooLarge, ARRAYSIZE(tooLarge)) == 2 && Restored() && fake.saves == 0,
        "post-change maximum enforced with full rollback");
    Reset();
    fake.failTest = TRUE;
    Check(RunCli(combined, ARRAYSIZE(combined)) == 2 && fake.modeWrites == 0 && Restored(),
        "mode test failure changes nothing");
    Reset();
    fake.noDpi = TRUE;
    Check(RunCli(combined, ARRAYSIZE(combined)) == 2 && fake.modeWrites == 0,
        "no combined change if old scale cannot be captured");
    Check(RunCli(resolution, ARRAYSIZE(resolution)) == 0 && fake.saves == 1 && Same(fake.registry, saved),
        "mode-only works without DPI and saves the chosen refresh rate");
    Reset();
    fake.failRead = TRUE;
    Check(RunCli(combined, ARRAYSIZE(combined)) == 2 && Restored() && fake.saves == 0,
        "failed readback restores live mode and scale");
    Reset();
    fake.wrongMode = TRUE;
    Check(RunCli(combined, ARRAYSIZE(combined)) == 2 && Restored() && fake.saves == 0,
        "wrong refresh rate rejected before save");
    Reset();
    fake.failScale = TRUE;
    Check(RunCli(combined, ARRAYSIZE(combined)) == 2 && Restored() && fake.saves == 0,
        "failed scale restores live mode and scale without saving");
    Reset();
    fake.failSave = TRUE;
    Check(RunCli(combined, ARRAYSIZE(combined)) == 2 && Restored() && fake.saves == 1,
        "failed persistence undoes both changes");
    Reset();
    fake.restart = TRUE;
    fake.registry = (DisplayMode){ 3840, 2160, 120 };
    Check(RunCli(combined, ARRAYSIZE(combined)) == 2 && Same(fake.active, initial)
        && fake.registry.width == 3840 && fake.registry.frequency == 120 && fake.scale == 150,
        "restart request restores both registry and live modes");
    Reset();
    fake.ignoreScale = TRUE;
    Check(RunCli(combined, ARRAYSIZE(combined)) == 2 && fake.saves == 0 && Same(fake.active, initial),
        "driver ignoring scale must not save the mode");
    Reset();
    fake.failScale = TRUE;
    fake.failRestore = TRUE;
    WCHAR error[DISPLAY_ERROR_LENGTH] = L"";
    Display display = { .number = 2, .sourceId = 2 };
    DisplayMode requested = saved;
    Check(!DisplayApply(&display, &requested, 100, NULL, NULL, error)
        && wcsstr(error, L"set the scale") && wcsstr(error, L"saved mode"),
        "rollback failure reports original error and fallback");
}

static void TestWindow(void)
{
    for (int action = KEEP; action <= NO_PRIMARY; action++) {
        Reset();
        fake.action = (enum DialogAction)action;
        fake.noPrimary = action == NO_PRIMARY;
        Check(WindowRun() == 0, "hidden window ran");
        Check(fake.errors == (action == NO_TIMER || action == NO_DIALOG), "confirmation errors reported");
        if (action == KEEP)
            Check(fake.saves == 1 && fake.scale == 100 && Same(fake.active, saved), "Keep saves chosen settings");
        else if (action == NO_PRIMARY)
            Check(fake.modeWrites == 0 && Restored(), "window waits for a display");
        else
            Check(fake.modeWrites == 2 && fake.saves == 0 && Restored(), "window restores live settings");
    }
}

int wmain(void)
{
    Reset();
    TestScaleSteps();
    TestDisplayParseNumber();
    TestCommandLineParsing();
    TestDisplayChanges();
    TestWindow();

    if (g_failures > 0) {
        fprintf(stderr, "%d test(s) failed.\n", g_failures);
        return 1;
    }
    printf("All %d ScreenResy checks passed.\n", g_checks);
    return 0;
}
