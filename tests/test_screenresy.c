#include "app.h"
#include "display.h"

#include <stdio.h>
#include <string.h>

static int g_failures = 0;

static void Check(BOOL condition, const char *name)
{
    if (!condition) {
        fprintf(stderr, "FAIL: %s\n", name);
        g_failures++;
    }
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

int wmain(void)
{
    TestScaleSteps();
    TestDisplayParseNumber();
    TestCommandLineParsing();

    if (g_failures > 0) {
        fprintf(stderr, "%d test(s) failed.\n", g_failures);
        return 1;
    }
    printf("All ScreenResy tests passed.\n");
    return 0;
}
