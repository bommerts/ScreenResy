#include "display.h"

#include <limits.h>
#include <stdarg.h>
#include <stdlib.h>
#include <strsafe.h>

const int ScaleSteps[] = { 100, 125, 150, 175, 200, 225, 250, 300, 350, 400, 450, 500 };
const int ScaleStepCount = ARRAYSIZE(ScaleSteps);

// Not in the Windows SDK. These are the requests the Settings app itself uses to read and set
// per-display scale; there is no documented API for it. See
// https://github.com/lihas/windows-DPI-scaling-sample
#define DISPLAYCONFIG_DEVICE_INFO_GET_DPI_SCALE ((DISPLAYCONFIG_DEVICE_INFO_TYPE)-3)
#define DISPLAYCONFIG_DEVICE_INFO_SET_DPI_SCALE ((DISPLAYCONFIG_DEVICE_INFO_TYPE)-4)

typedef struct DpiScaleGet {
    DISPLAYCONFIG_DEVICE_INFO_HEADER header;
    INT32 minScaleRel;
    INT32 curScaleRel;
    INT32 maxScaleRel;
} DpiScaleGet;

typedef struct DpiScaleSet {
    DISPLAYCONFIG_DEVICE_INFO_HEADER header;
    INT32 scaleRel;
} DpiScaleSet;

// Windows rejects these requests unless the sizes are exactly what it expects.
C_ASSERT(sizeof(DpiScaleGet) == 0x20);
C_ASSERT(sizeof(DpiScaleSet) == 0x18);

static BOOL Fail(WCHAR *error, const WCHAR *format, ...)
{
    va_list args;
    va_start(args, format);
    StringCchVPrintfW(error, DISPLAY_ERROR_LENGTH, format, args);
    va_end(args);
    return FALSE;
}

static int StepIndex(int percent)
{
    for (int i = 0; i < ScaleStepCount; i++) {
        if (ScaleSteps[i] == percent)
            return i;
    }
    return -1;
}

BOOL DisplayIsScaleStep(int percent)
{
    return StepIndex(percent) >= 0;
}

void DisplayFormatScaleSteps(WCHAR *text, size_t length)
{
    if (length == 0)
        return;

    WCHAR *cursor = text;
    size_t remaining = length;
    text[0] = L'\0';

    for (int i = 0; i < ScaleStepCount; i++) {
        if (FAILED(StringCchPrintfExW(cursor, remaining, &cursor, &remaining, 0,
                i == 0 ? L"%d" : L", %d", ScaleSteps[i]))) {
            break;
        }
    }
}

int DisplayParseNumber(const WCHAR *deviceName)
{
    int number = 0;
    if (deviceName == NULL)
        return 0;

    for (const WCHAR *p = deviceName; *p != L'\0'; p++) {
        if (*p >= L'0' && *p <= L'9') {
            int digit = *p - L'0';
            if (number <= (INT_MAX - digit) / 10)
                number = number * 10 + digit;
        }
    }
    return number;
}

static void FormatModeDescription(WCHAR *buffer, size_t length, int width, int height, int frequency)
{
    if (frequency == 0)
        StringCchPrintfW(buffer, length, L"%dx%d", width, height);
    else
        StringCchPrintfW(buffer, length, L"%dx%d at %d Hz", width, height, frequency);
}

static const WCHAR *DescribeChangeResult(LONG result, WCHAR *buffer, size_t length)
{
    switch (result) {
    case DISP_CHANGE_BADMODE:     return L"the display does not support that mode";
    case DISP_CHANGE_RESTART:     return L"Windows needs a restart before it can use that mode";
    case DISP_CHANGE_NOTUPDATED:  return L"the setting could not be saved";
    case DISP_CHANGE_BADDUALVIEW: return L"the display is in a dual-view configuration that does not allow it";
    default:
        StringCchPrintfW(buffer, length, L"the display driver refused the change (code %ld)", result);
        return buffer;
    }
}

// Reads the active display paths. The caller frees `*paths`.
static BOOL QueryActivePaths(DISPLAYCONFIG_PATH_INFO **paths, UINT32 *pathCount)
{
    // The display configuration can change between asking for its size and reading it.
    for (int attempt = 0; attempt < 3; attempt++) {
        UINT32 modeCount = 0;
        if (GetDisplayConfigBufferSizes(QDC_ONLY_ACTIVE_PATHS, pathCount, &modeCount) != ERROR_SUCCESS)
            break;

        DISPLAYCONFIG_PATH_INFO *pathBuffer = calloc((size_t)*pathCount + 1, sizeof *pathBuffer);
        DISPLAYCONFIG_MODE_INFO *modeBuffer = calloc((size_t)modeCount + 1, sizeof *modeBuffer);
        LONG result = ERROR_OUTOFMEMORY;
        if (pathBuffer != NULL && modeBuffer != NULL)
            result = QueryDisplayConfig(QDC_ONLY_ACTIVE_PATHS, pathCount, pathBuffer, &modeCount, modeBuffer, NULL);
        free(modeBuffer);

        if (result == ERROR_SUCCESS) {
            *paths = pathBuffer;
            return TRUE;
        }
        free(pathBuffer);
        if (result != ERROR_INSUFFICIENT_BUFFER)
            break;
    }
    return FALSE;
}

static int CompareDisplays(const void *left, const void *right)
{
    const Display *a = left;
    const Display *b = right;
    if (a->number != b->number)
        return (a->number > b->number) - (a->number < b->number);
    return wcscmp(a->deviceName, b->deviceName);
}

BOOL DisplayGetAll(Display *displays, int *count, WCHAR *error)
{
    DISPLAYCONFIG_PATH_INFO *paths = NULL;
    UINT32 pathCount = 0;

    *count = 0;
    if (!QueryActivePaths(&paths, &pathCount))
        return Fail(error, L"Could not read the display configuration from Windows.");

    for (UINT32 i = 0; i < pathCount && *count < DISPLAY_MAX; i++) {
        DISPLAYCONFIG_SOURCE_DEVICE_NAME source = { 0 };
        source.header.type = DISPLAYCONFIG_DEVICE_INFO_GET_SOURCE_NAME;
        source.header.size = sizeof source;
        source.header.adapterId = paths[i].sourceInfo.adapterId;
        source.header.id = paths[i].sourceInfo.id;
        if (DisplayConfigGetDeviceInfo(&source.header) != ERROR_SUCCESS)
            continue;

        // Duplicated ("cloned") monitors share one source, and so one resolution and scale.
        BOOL known = FALSE;
        for (int j = 0; j < *count; j++) {
            if (wcscmp(displays[j].deviceName, source.viewGdiDeviceName) == 0) {
                known = TRUE;
                break;
            }
        }
        if (known)
            continue;

        DISPLAYCONFIG_TARGET_DEVICE_NAME target = { 0 };
        target.header.type = DISPLAYCONFIG_DEVICE_INFO_GET_TARGET_NAME;
        target.header.size = sizeof target;
        target.header.adapterId = paths[i].targetInfo.adapterId;
        target.header.id = paths[i].targetInfo.id;
        const WCHAR *name = L"";
        if (DisplayConfigGetDeviceInfo(&target.header) == ERROR_SUCCESS)
            name = target.monitorFriendlyDeviceName;
        if (name[0] == L'\0')
            name = L"Display"; // built-in laptop panels often report no name

        Display *display = &displays[(*count)++];
        ZeroMemory(display, sizeof *display);
        StringCchCopyW(display->deviceName, ARRAYSIZE(display->deviceName), source.viewGdiDeviceName);
        StringCchCopyW(display->friendlyName, ARRAYSIZE(display->friendlyName), name);
        display->adapterId = paths[i].sourceInfo.adapterId;
        display->sourceId = paths[i].sourceInfo.id;
        display->number = DisplayParseNumber(display->deviceName);

        // Windows always places the primary display at the origin of the desktop.
        DEVMODEW current = { .dmSize = sizeof current };
        if (EnumDisplaySettingsExW(display->deviceName, ENUM_CURRENT_SETTINGS, &current, 0))
            display->isPrimary = (current.dmFields & DM_POSITION) != 0
                && current.dmPosition.x == 0 && current.dmPosition.y == 0;
    }
    free(paths);

    if (*count == 0)
        return Fail(error, L"No active displays were found.");

    qsort(displays, (size_t)*count, sizeof *displays, CompareDisplays);
    return TRUE;
}

const Display *DisplayFind(const Display *displays, int count, int number)
{
    const Display *match = NULL;
    for (int i = 0; i < count; i++) {
        if (number == 0 ? displays[i].isPrimary : displays[i].number == number) {
            if (match != NULL)
                return NULL;
            match = &displays[i];
        }
    }
    return match;
}

static BOOL ReadMode(const Display *display, DEVMODEW *current, DisplayMode *mode, WCHAR *error)
{
    ZeroMemory(current, sizeof *current);
    current->dmSize = sizeof *current;
    if (!EnumDisplaySettingsExW(display->deviceName, ENUM_CURRENT_SETTINGS, current, 0))
        return Fail(error, L"Could not read the current mode of %ls.", display->deviceName);

    mode->width = (int)current->dmPelsWidth;
    mode->height = (int)current->dmPelsHeight;
    mode->frequency = (int)current->dmDisplayFrequency;
    return TRUE;
}

BOOL DisplayGetCurrentMode(const Display *display, DisplayMode *mode, WCHAR *error)
{
    DEVMODEW current;
    return ReadMode(display, &current, mode, error);
}

// Largest first.
static int CompareModes(const void *left, const void *right)
{
    const DisplayMode *a = left;
    const DisplayMode *b = right;
    if (a->width != b->width)
        return (b->width > a->width) - (b->width < a->width);
    if (a->height != b->height)
        return (b->height > a->height) - (b->height < a->height);
    return (b->frequency > a->frequency) - (b->frequency < a->frequency);
}

// Checks directly against the driver's mode list with no heap allocations or sorting.
static BOOL DisplayModeIsListed(const Display *display, int width, int height, int frequency)
{
    DEVMODEW mode;
    for (DWORD i = 0;; i++) {
        mode.dmSize = sizeof mode;
        mode.dmDriverExtra = 0;
        if (!EnumDisplaySettingsExW(display->deviceName, i, &mode, 0))
            break;
        if ((int)mode.dmPelsWidth == width && (int)mode.dmPelsHeight == height
            && (int)mode.dmDisplayFrequency == frequency) {
            return TRUE;
        }
    }
    return FALSE;
}

BOOL DisplayGetModes(const Display *display, DisplayMode **modes, int *count, WCHAR *error)
{
    DisplayMode *list = NULL;
    int used = 0;
    int capacity = 0;
    DEVMODEW mode;

    *modes = NULL;
    *count = 0;
    for (DWORD i = 0;; i++) {
        mode.dmSize = sizeof mode;
        mode.dmDriverExtra = 0;
        if (!EnumDisplaySettingsExW(display->deviceName, i, &mode, 0))
            break;
        if (mode.dmPelsWidth == 0 || mode.dmPelsHeight == 0)
            continue;

        if (used == capacity) {
            if (capacity > INT_MAX / 2) {
                free(list);
                return Fail(error, L"Not enough memory to list the display modes.");
            }
            int nextCapacity = capacity == 0 ? 256 : capacity * 2;
            DisplayMode *grown = realloc(list, (size_t)nextCapacity * sizeof *list);
            if (grown == NULL) {
                free(list);
                return Fail(error, L"Not enough memory to list the display modes.");
            }
            list = grown;
            capacity = nextCapacity;
        }
        list[used].width = (int)mode.dmPelsWidth;
        list[used].height = (int)mode.dmPelsHeight;
        list[used].frequency = (int)mode.dmDisplayFrequency;
        used++;
    }
    if (used == 0)
        return TRUE;

    // The driver lists each mode several times (once per colour depth and scaling option).
    qsort(list, (size_t)used, sizeof *list, CompareModes);
    int unique = 1;
    for (int i = 1; i < used; i++) {
        if (CompareModes(&list[i], &list[unique - 1]) != 0)
            list[unique++] = list[i];
    }

    *modes = list;
    *count = unique;
    return TRUE;
}

static void FillModeRequest(DEVMODEW *mode, int width, int height, int frequency)
{
    ZeroMemory(mode, sizeof *mode);
    mode->dmSize = sizeof *mode;
    mode->dmPelsWidth = (DWORD)width;
    mode->dmPelsHeight = (DWORD)height;
    mode->dmFields = DM_PELSWIDTH | DM_PELSHEIGHT;
    if (frequency != 0) {
        mode->dmDisplayFrequency = (DWORD)frequency;
        mode->dmFields |= DM_DISPLAYFREQUENCY;
    }
}

static BOOL PreviewMode(const Display *display, int width, int height, int frequency, WCHAR *error)
{
    WCHAR description[64];
    WCHAR reason[96];

    FormatModeDescription(description, ARRAYSIZE(description), width, height, frequency);

    // Some drivers accept a refresh rate they never offered and then run at something else,
    // so a requested rate has to be one the display lists.
    if (frequency != 0 && !DisplayModeIsListed(display, width, height, frequency))
        return Fail(error, L"Could not set %ls: the display does not list that mode.", description);

    DEVMODEW mode;
    FillModeRequest(&mode, width, height, frequency);

    // Ask the driver whether it can do this before touching the screen.
    LONG result = ChangeDisplaySettingsExW(display->deviceName, &mode, NULL, CDS_TEST, NULL);
    if (result == DISP_CHANGE_SUCCESSFUL)
        result = ChangeDisplaySettingsExW(display->deviceName, &mode, NULL, 0, NULL);

    if (result != DISP_CHANGE_SUCCESSFUL) {
        return Fail(error, L"Could not set %ls: %ls.", description,
            DescribeChangeResult(result, reason, ARRAYSIZE(reason)));
    }
    return TRUE;
}

static BOOL PersistMode(const Display *display, int width, int height, int frequency, WCHAR *error)
{
    WCHAR description[64];
    WCHAR reason[96];
    DEVMODEW mode;

    FormatModeDescription(description, ARRAYSIZE(description), width, height, frequency);
    FillModeRequest(&mode, width, height, frequency);

    // DISP_CHANGE_RESTART can write the registry even though the live change failed.
    DEVMODEW saved = { .dmSize = sizeof saved };
    BOOL haveSaved = EnumDisplaySettingsExW(display->deviceName, ENUM_REGISTRY_SETTINGS, &saved, 0);
    LONG result = ChangeDisplaySettingsExW(
        display->deviceName, &mode, NULL, CDS_UPDATEREGISTRY | CDS_NORESET, NULL);
    if (result == DISP_CHANGE_RESTART) {
        if (!haveSaved || ChangeDisplaySettingsExW(display->deviceName, &saved, NULL,
                CDS_UPDATEREGISTRY | CDS_NORESET, NULL) != DISP_CHANGE_SUCCESSFUL)
            return Fail(error, L"Windows requested a restart. Check the saved display settings before restarting.");
        return Fail(error, L"Windows requested a restart. The previous saved mode was restored.");
    }
    if (result != DISP_CHANGE_SUCCESSFUL) {
        return Fail(error, L"Could not save %ls: %ls.", description,
            DescribeChangeResult(result, reason, ARRAYSIZE(reason)));
    }
    return TRUE;
}

BOOL DisplayGetScale(const Display *display, ScaleInfo *scale, WCHAR *error)
{
    DpiScaleGet request = { 0 };
    request.header.type = DISPLAYCONFIG_DEVICE_INFO_GET_DPI_SCALE;
    request.header.size = sizeof request;
    request.header.adapterId = display->adapterId;
    request.header.id = display->sourceId;

    LONG result = DisplayConfigGetDeviceInfo(&request.header);
    if (result != ERROR_SUCCESS)
        return Fail(error, L"Could not read the scale of display %d (error %ld).", display->number, result);

    // Windows reports scale as steps relative to the recommended one. The lowest step is always
    // 100%, so minScaleRel says how many steps the recommended scale sits above 100%.
    int recommended = -request.minScaleRel;
    int maximum = recommended + request.maxScaleRel;
    if (recommended < 0 || recommended >= ScaleStepCount || maximum < recommended) {
        return Fail(error, L"Windows reported a scale range for display %d that ScreenResy does not understand.",
            display->number);
    }
    if (maximum >= ScaleStepCount)
        maximum = ScaleStepCount - 1;

    int currentIndex = recommended + request.curScaleRel;
    if (currentIndex < 0)
        currentIndex = 0;
    if (currentIndex > maximum)
        currentIndex = maximum;

    scale->current = ScaleSteps[currentIndex];
    scale->recommended = ScaleSteps[recommended];
    scale->maximum = ScaleSteps[maximum];
    return TRUE;
}

static BOOL ValidateScale(int percent, WCHAR *error)
{
    if (!DisplayIsScaleStep(percent)) {
        WCHAR steps[128];
        DisplayFormatScaleSteps(steps, ARRAYSIZE(steps));
        return Fail(error, L"%d%% is not a scale Windows offers. Use one of: %ls.", percent, steps);
    }

    return TRUE;
}

static BOOL SetScale(const Display *display, int percent, WCHAR *error)
{
    if (!ValidateScale(percent, error))
        return FALSE;
    ScaleInfo info;
    if (!DisplayGetScale(display, &info, error))
        return FALSE;
    if (percent > info.maximum) {
        return Fail(error, L"%d%% is above the maximum scale of display %d at its current resolution (%d%%).",
            percent, display->number, info.maximum);
    }

    if (percent == info.current)
        return TRUE;

    DpiScaleSet request = { 0 };
    request.header.type = DISPLAYCONFIG_DEVICE_INFO_SET_DPI_SCALE;
    request.header.size = sizeof request;
    request.header.adapterId = display->adapterId;
    request.header.id = display->sourceId;
    request.scaleRel = StepIndex(percent) - StepIndex(info.recommended);

    LONG result = DisplayConfigSetDeviceInfo(&request.header);
    if (result != ERROR_SUCCESS) {
        return Fail(error, L"Could not set the scale of display %d to %d%% (error %ld).",
            display->number, percent, result);
    }
    if (!DisplayGetScale(display, &info, error))
        return FALSE;
    if (info.current != percent)
        return Fail(error, L"Windows did not apply %d%% scaling to display %d.", percent, display->number);
    return TRUE;
}

static BOOL MatchesMode(DisplayMode actual, DisplayMode requested)
{
    return actual.width == requested.width && actual.height == requested.height
        && (requested.frequency == 0 || actual.frequency == requested.frequency);
}

// Restore the live mode, even if it was temporary or no longer appears in the mode list.
// Only fall back to the saved mode if the driver cannot restore the picture.
static BOOL Restore(const Display *display, DEVMODEW *previous, int scale, WCHAR *error)
{
    WCHAR detail[DISPLAY_ERROR_LENGTH];
    BOOL fallback = FALSE;
    if (previous != NULL) {
        LONG result = ChangeDisplaySettingsExW(display->deviceName, previous, NULL, 0, NULL);
        if (result != DISP_CHANGE_SUCCESSFUL) {
            if (ChangeDisplaySettingsExW(display->deviceName, NULL, NULL, 0, NULL) != DISP_CHANGE_SUCCESSFUL)
                return Fail(error, L"Windows could not restore either the previous or the saved display mode.");
            fallback = TRUE;
        }
    }
    BOOL scaleOk = scale == 0 || SetScale(display, scale, detail);
    if (fallback)
        return Fail(error, scaleOk ? L"Could not restore the previous mode. Windows loaded its saved mode instead."
            : L"Windows loaded its saved mode instead. Could not restore the previous scale.");
    if (!scaleOk)
        return Fail(error, L"Could not restore the previous scale. %ls", detail);
    return TRUE;
}

BOOL DisplayApply(const Display *display, DisplayMode *mode, int scale,
    HWND owner, DisplayConfirm confirm, WCHAR *error)
{
    BOOL requestMode = mode->width != 0 || mode->frequency != 0;
    DisplayMode target = *mode;
    DisplayMode active;
    DEVMODEW previous;
    ScaleInfo before = { 0 };
    WCHAR detail[DISPLAY_ERROR_LENGTH];
    BOOL cancelled = FALSE;

    if (scale != 0 && !ValidateScale(scale, error))
        return FALSE;
    if (!ReadMode(display, &previous, &active, error))
        return FALSE;
    if (target.width == 0) {
        target.width = active.width;
        target.height = active.height;
    }
    BOOL preview = !MatchesMode(active, target);
    // A resolution change can also change the scale without an explicit DPI request.
    // Mode-only operations must still work when Windows has no scaling support.
    if (scale != 0) {
        if (!DisplayGetScale(display, &before, error))
            return FALSE;
    } else if (preview) {
        DisplayGetScale(display, &before, detail);
    }

    if (preview) {
        if (!PreviewMode(display, target.width, target.height, target.frequency, error))
            return FALSE;
        if (!DisplayGetCurrentMode(display, &active, error))
            goto revert;
        if (!MatchesMode(active, target)) {
            Fail(error, L"Windows did not apply the requested display mode.");
            goto revert;
        }

        if (confirm != NULL) {
            ScaleInfo available;
            BOOL canScale = before.current != 0 && DisplayGetScale(display, &available, detail);
            if (!canScale && scale != 0) {
                StringCchCopyW(error, DISPLAY_ERROR_LENGTH, detail);
                goto revert;
            }
            int answer = confirm(owner, canScale ? &available : NULL, &scale);
            if (answer != IDOK) {
                cancelled = answer == IDCANCEL;
                if (!cancelled)
                    Fail(error, L"Could not start the display confirmation countdown.");
                goto revert;
            }
        }
    }

    if (scale != 0 && !SetScale(display, scale, error))
        goto revert;

    // Save only after all requested settings have succeeded. Keep the rate Windows
    // actually picked when no rate was specified, without a second screen flash.
    if (requestMode && (preview || confirm == NULL)
        && !PersistMode(display, active.width, active.height, active.frequency, error))
        goto revert;
    *mode = active;
    return TRUE;

revert:
    if (!Restore(display, preview ? &previous : NULL, before.current, detail)) {
        if (cancelled)
            StringCchCopyW(error, DISPLAY_ERROR_LENGTH, detail);
        else {
            StringCchCatW(error, DISPLAY_ERROR_LENGTH, L" ");
            StringCchCatW(error, DISPLAY_ERROR_LENGTH, detail);
        }
        return FALSE;
    }
    return cancelled;
}
