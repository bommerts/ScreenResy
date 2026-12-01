#include "app.h"
#include "display.h"

#include <stdarg.h>
#include <stdlib.h>
#include <strsafe.h>

enum {
    EXIT_OK = 0,
    EXIT_INVALID_ARGUMENTS = 1,
    EXIT_CHANGE_FAILED = 2,
};

static const WCHAR Usage[] =
    L"Usage:\n"
    L"  ScreenResy                                  Open the ScreenResy window\n"
    L"  ScreenResy [-x <width> -y <height>] [-r <hz>] [-d <percent>] [-m <display>]\n"
    L"  ScreenResy --list [-m <display>]\n"
    L"\n"
    L"Options:\n"
    L"  -x, --width <pixels>     Horizontal resolution. Use together with -y.\n"
    L"  -y, --height <pixels>    Vertical resolution. Use together with -x.\n"
    L"  -r, --refresh <hz>       Refresh rate. Without it, Windows picks one.\n"
    L"  -d, --scale <percent>    Display scale: 100, 125, 150, 175, 200, ...\n"
    L"  -m, --monitor <number>   Display to change or list (see --list). Default: primary.\n"
    L"  -l, --list               Show each display, its current settings and supported modes.\n"
    L"  -h, --help               Show this help.\n"
    L"  -v, --version            Show the version.\n"
    L"\n"
    L"Examples:\n"
    L"  ScreenResy -x 1920 -y 1080 -d 125\n"
    L"  ScreenResy -x 2560 -y 1440 -r 60 -m 2\n"
    L"  ScreenResy -d 150\n"
    L"\n"
    L"Exit codes:\n"
    L"  0  success    1  invalid arguments    2  Windows refused the change\n";

// What the arguments asked for. A number of 0 means the option was not given.
typedef struct Options {
    int width;
    int height;
    int refresh;
    int scale;
    int monitor;
    BOOL list;
    BOOL help;
    BOOL version;
} Options;

static void WriteAllBytes(HANDLE handle, const char *data, DWORD total)
{
    DWORD offset = 0;
    while (offset < total) {
        DWORD written = 0;
        if (!WriteFile(handle, data + offset, total - offset, &written, NULL) || written == 0)
            break;
        offset += written;
    }
}

// Writes text to stdout or stderr. A console gets it as Unicode; a file or pipe gets UTF-8 with
// Windows line endings. With no console attached (started from a shortcut) it goes nowhere.
static void Write(DWORD stream, const WCHAR *text)
{
    HANDLE handle = GetStdHandle(stream);
    DWORD mode;
    DWORD written;

    if (handle == NULL || handle == INVALID_HANDLE_VALUE)
        return;

    size_t length = wcslen(text);
    if (length == 0)
        return;

    if (GetConsoleMode(handle, &mode)) {
        WriteConsoleW(handle, text, (DWORD)length, &written, NULL);
        return;
    }

    WCHAR stackLines[512];
    WCHAR *lines = stackLines;
    size_t neededLines = length * 2 + 1;
    if (neededLines > ARRAYSIZE(stackLines)) {
        lines = malloc(neededLines * sizeof *lines);
        if (lines == NULL)
            return;
    }

    size_t used = 0;
    for (size_t i = 0; i < length; i++) {
        if (text[i] == L'\n' && (i == 0 || text[i - 1] != L'\r'))
            lines[used++] = L'\r';
        lines[used++] = text[i];
    }

    int bytes = WideCharToMultiByte(CP_UTF8, 0, lines, (int)used, NULL, 0, NULL, NULL);
    if (bytes > 0) {
        char stackUtf8[1024];
        char *utf8 = stackUtf8;
        if ((size_t)bytes > sizeof stackUtf8)
            utf8 = malloc((size_t)bytes);
        if (utf8 != NULL) {
            int converted = WideCharToMultiByte(CP_UTF8, 0, lines, (int)used, utf8, bytes, NULL, NULL);
            if (converted > 0)
                WriteAllBytes(handle, utf8, (DWORD)converted);
            if (utf8 != stackUtf8)
                free(utf8);
        }
    }

    if (lines != stackLines)
        free(lines);
}

static void Print(const WCHAR *format, ...)
{
    WCHAR text[1024];
    va_list args;
    va_start(args, format);
    StringCchVPrintfW(text, ARRAYSIZE(text), format, args);
    va_end(args);
    Write(STD_OUTPUT_HANDLE, text);
}

// Writes "ScreenResy: <message>" and a line break to stderr in a single write.
static void PrintError(const WCHAR *format, ...)
{
    WCHAR body[1024];
    WCHAR line[1100];
    va_list args;
    va_start(args, format);
    StringCchVPrintfW(body, ARRAYSIZE(body), format, args);
    va_end(args);
    StringCchPrintfW(line, ARRAYSIZE(line), L"%ls: %ls\n", APP_NAME, body);
    Write(STD_ERROR_HANDLE, line);
}

static BOOL NameEquals(const WCHAR *name, size_t length, const WCHAR *candidate)
{
    return candidate != NULL && wcslen(candidate) == length && _wcsnicmp(name, candidate, length) == 0;
}

static BOOL IsOption(const WCHAR *name, size_t length, const WCHAR *first, const WCHAR *second, const WCHAR *third)
{
    return NameEquals(name, length, first)
        || NameEquals(name, length, second)
        || NameEquals(name, length, third);
}

// Parses a strictly positive whole number (digits only, 1..1000000), allowing an optional unit suffix
// such as "%" for scale or "Hz" for refresh rate.
static BOOL ParsePositiveInt(const WCHAR *text, const WCHAR *optionalSuffix, int *value)
{
    if (text == NULL || text[0] < L'0' || text[0] > L'9')
        return FALSE;

    int number = 0;
    const WCHAR *p = text;
    while (*p >= L'0' && *p <= L'9') {
        int digit = *p - L'0';
        if (number > (1000000 - digit) / 10)
            return FALSE;
        number = number * 10 + digit;
        p++;
    }

    if (number <= 0)
        return FALSE;

    if (*p != L'\0') {
        if (optionalSuffix == NULL || _wcsicmp(p, optionalSuffix) != 0)
            return FALSE;
    }

    *value = number;
    return TRUE;
}

// Reads the whole-number value for an option, either from inline `--opt=value` or the next argument.
static BOOL ReadValue(
    int argc, wchar_t **argv, int *index,
    const WCHAR *name, size_t nameLength, const WCHAR *inlineValue,
    const WCHAR *optionalSuffix, int *value)
{
    const WCHAR *text = inlineValue;
    if (text == NULL) {
        if (*index + 1 >= argc) {
            PrintError(L"%.*ls needs a value.", (int)nameLength, name);
            return FALSE;
        }
        text = argv[++*index];
    }

    if (!ParsePositiveInt(text, optionalSuffix, value)) {
        PrintError(L"'%ls' is not a valid value for %.*ls; it must be a whole number above zero.",
            text, (int)nameLength, name);
        return FALSE;
    }
    return TRUE;
}

// On failure the reason has already been written to stderr.
static BOOL Parse(int argc, wchar_t **argv, Options *options)
{
    ZeroMemory(options, sizeof *options);

    for (int i = 0; i < argc; i++) {
        const WCHAR *arg = argv[i];
        const WCHAR *equals = wcschr(arg, L'=');
        size_t nameLength = equals != NULL ? (size_t)(equals - arg) : wcslen(arg);
        const WCHAR *inlineValue = equals != NULL ? equals + 1 : NULL;
        BOOL ok = TRUE;

        if (IsOption(arg, nameLength, L"-x", L"--width", NULL))
            ok = ReadValue(argc, argv, &i, arg, nameLength, inlineValue, NULL, &options->width);
        else if (IsOption(arg, nameLength, L"-y", L"--height", NULL))
            ok = ReadValue(argc, argv, &i, arg, nameLength, inlineValue, NULL, &options->height);
        else if (IsOption(arg, nameLength, L"-r", L"--refresh", NULL))
            ok = ReadValue(argc, argv, &i, arg, nameLength, inlineValue, L"Hz", &options->refresh);
        else if (IsOption(arg, nameLength, L"-d", L"--scale", L"--dpi"))
            ok = ReadValue(argc, argv, &i, arg, nameLength, inlineValue, L"%", &options->scale);
        else if (IsOption(arg, nameLength, L"-m", L"--monitor", L"--display"))
            ok = ReadValue(argc, argv, &i, arg, nameLength, inlineValue, NULL, &options->monitor);
        else if (inlineValue == NULL && IsOption(arg, nameLength, L"-l", L"--list", NULL))
            options->list = TRUE;
        else if (inlineValue == NULL && (IsOption(arg, nameLength, L"-h", L"--help", L"-?") || IsOption(arg, nameLength, L"/?", NULL, NULL)))
            options->help = TRUE;
        else if (inlineValue == NULL && IsOption(arg, nameLength, L"-v", L"--version", NULL))
            options->version = TRUE;
        else {
            PrintError(L"unknown option '%ls'.", arg);
            ok = FALSE;
        }

        if (!ok)
            return FALSE;
    }

    if (options->help || options->version || options->list)
        return TRUE;

    if ((options->width == 0) != (options->height == 0)) {
        PrintError(L"-x and -y must be used together.");
        return FALSE;
    }
    if (options->width == 0 && options->refresh == 0 && options->scale == 0) {
        PrintError(L"nothing to change. Give a resolution (-x and -y), a refresh rate (-r) or a scale (-d).");
        return FALSE;
    }
    return TRUE;
}

static BOOL Apply(const Display *display, const Options *options, WCHAR *error)
{
    // Catch a mistyped scale before the resolution is changed, not after.
    if (options->scale != 0 && !DisplayIsScaleStep(options->scale)) {
        WCHAR steps[128];
        DisplayFormatScaleSteps(steps, ARRAYSIZE(steps));
        StringCchPrintfW(error, DISPLAY_ERROR_LENGTH, L"%d%% is not a scale Windows offers. Use one of: %ls.",
            options->scale, steps);
        return FALSE;
    }

    if (options->width != 0 || options->refresh != 0) {
        DisplayMode current;
        if (!DisplayGetCurrentMode(display, &current, error))
            return FALSE;

        int targetWidth = options->width != 0 ? options->width : current.width;
        int targetHeight = options->width != 0 ? options->height : current.height;
        BOOL alreadyMatches = current.width == targetWidth && current.height == targetHeight
            && (options->refresh == 0 || current.frequency == options->refresh);

        if (alreadyMatches) {
            if (!DisplayPersistMode(display, current.width, current.height, current.frequency, error))
                return FALSE;
            Print(L"Display %d: resolution set to %dx%d at %d Hz\n",
                display->number, current.width, current.height, current.frequency);
        } else {
            if (!DisplaySetMode(display, targetWidth, targetHeight, options->refresh, TRUE, error))
                return FALSE;
            if (!DisplayGetCurrentMode(display, &current, error))
                return FALSE;
            Print(L"Display %d: resolution set to %dx%d at %d Hz\n",
                display->number, current.width, current.height, current.frequency);
        }
    }

    // After the resolution, because the highest scale a display allows depends on it.
    if (options->scale != 0) {
        if (!DisplaySetScale(display, options->scale, error))
            return FALSE;
        Print(L"Display %d: scale set to %d%%\n", display->number, options->scale);
    }
    return TRUE;
}

static BOOL ListDisplay(const Display *display, WCHAR *error)
{
    DisplayMode current;
    ScaleInfo scale;
    DisplayMode *modes;
    int modeCount;
    WCHAR ignored[DISPLAY_ERROR_LENGTH];

    if (!DisplayGetCurrentMode(display, &current, error) || !DisplayGetModes(display, &modes, &modeCount, error))
        return FALSE;

    Print(L"Display %d: %ls%ls\n", display->number, display->friendlyName, display->isPrimary ? L" (primary)" : L"");
    Print(L"  Current:      %dx%d at %d Hz\n", current.width, current.height, current.frequency);
    if (DisplayGetScale(display, &scale, ignored))
        Print(L"  Scale:        %d%% (recommended %d%%, maximum %d%%)\n", scale.current, scale.recommended, scale.maximum);
    else
        Print(L"  Scale:        not available\n");

    // Modes are sorted, so the refresh rates of one resolution sit next to each other.
    Print(L"  Resolutions:\n");
    for (int m = 0; m < modeCount;) {
        int width = modes[m].width;
        int height = modes[m].height;
        WCHAR size[32];
        WCHAR line[512];
        WCHAR *cursor = line;
        size_t remaining = ARRAYSIZE(line);

        StringCchPrintfW(size, ARRAYSIZE(size), L"%dx%d", width, height);
        StringCchPrintfExW(cursor, remaining, &cursor, &remaining, 0, L"    %-12ls", size);

        BOOL first = TRUE;
        while (m < modeCount && modes[m].width == width && modes[m].height == height) {
            StringCchPrintfExW(cursor, remaining, &cursor, &remaining, 0,
                first ? L" %d" : L", %d", modes[m].frequency);
            first = FALSE;
            m++;
        }
        StringCchCatW(line, ARRAYSIZE(line), L" Hz\n");
        Write(STD_OUTPUT_HANDLE, line);
    }
    Write(STD_OUTPUT_HANDLE, L"\n");
    free(modes);
    return TRUE;
}

static const Display *FindDisplay(const Display *displays, int count, int monitorNumber)
{
    for (int i = 0; i < count; i++) {
        if (monitorNumber != 0 ? displays[i].number == monitorNumber : displays[i].isPrimary)
            return &displays[i];
    }
    if (monitorNumber == 0 && count > 0)
        return &displays[0];
    return NULL;
}

static void ReportMissingDisplay(const Display *displays, int count, int monitorNumber)
{
    WCHAR available[128] = L"";
    WCHAR *cursor = available;
    size_t remaining = ARRAYSIZE(available);

    for (int i = 0; i < count; i++) {
        if (FAILED(StringCchPrintfExW(cursor, remaining, &cursor, &remaining, 0,
                i == 0 ? L"%d" : L", %d", displays[i].number))) {
            break;
        }
    }
    PrintError(L"there is no display %d. Available: %ls.", monitorNumber, available);
}

int CommandLineRun(int argc, wchar_t **argv)
{
    Options options;
    Display displays[DISPLAY_MAX];
    int count;
    WCHAR error[DISPLAY_ERROR_LENGTH] = L"";

    if (!Parse(argc, argv, &options)) {
        Write(STD_ERROR_HANDLE, L"\n");
        Write(STD_ERROR_HANDLE, Usage);
        return EXIT_INVALID_ARGUMENTS;
    }

    if (options.help) {
        Print(L"%ls %ls - change screen resolution, refresh rate and scale.\n", APP_NAME, APP_VERSION_W);
        Print(L"%ls - %ls\n", APP_COPYRIGHT_W, APP_AUTHOR_URL);
        Print(L"%ls\n\n", APP_PROJECT_URL);
        Write(STD_OUTPUT_HANDLE, Usage);
        return EXIT_OK;
    }
    if (options.version) {
        Print(L"%ls %ls\n", APP_NAME, APP_VERSION_W);
        return EXIT_OK;
    }

    if (!DisplayGetAll(displays, &count, error)) {
        PrintError(L"%ls", error);
        return EXIT_CHANGE_FAILED;
    }

    if (options.list) {
        if (options.monitor != 0) {
            const Display *selected = FindDisplay(displays, count, options.monitor);
            if (selected == NULL) {
                ReportMissingDisplay(displays, count, options.monitor);
                return EXIT_INVALID_ARGUMENTS;
            }
            if (!ListDisplay(selected, error)) {
                PrintError(L"%ls", error);
                return EXIT_CHANGE_FAILED;
            }
            return EXIT_OK;
        }
        for (int i = 0; i < count; i++) {
            if (!ListDisplay(&displays[i], error)) {
                PrintError(L"%ls", error);
                return EXIT_CHANGE_FAILED;
            }
        }
        return EXIT_OK;
    }

    const Display *display = FindDisplay(displays, count, options.monitor);
    if (display == NULL) {
        ReportMissingDisplay(displays, count, options.monitor);
        return EXIT_INVALID_ARGUMENTS;
    }

    if (!Apply(display, &options, error)) {
        PrintError(L"%ls", error);
        return EXIT_CHANGE_FAILED;
    }
    return EXIT_OK;
}
