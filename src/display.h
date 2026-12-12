// Reads and changes the resolution, refresh rate and scale of the active displays.
//
// Every function that can fail returns FALSE and writes a message fit to show the user into
// `error`, which must have room for DISPLAY_ERROR_LENGTH characters.
#pragma once

#include <windows.h>

#define DISPLAY_ERROR_LENGTH 256
#define DISPLAY_MAX          16

typedef struct DisplayMode {
    int width;
    int height;
    int frequency;
} DisplayMode;

// Scale percentages for one display. The maximum depends on its current resolution.
typedef struct ScaleInfo {
    int current;
    int recommended;
    int maximum;
} ScaleInfo;

typedef struct Display {
    int number;                      // the number in the device name: 2 for \\.\DISPLAY2
    WCHAR deviceName[CCHDEVICENAME];
    WCHAR friendlyName[64];
    BOOL isPrimary;
    LUID adapterId;
    UINT32 sourceId;
} Display;

// Every scale Windows offers. A display supports the steps up to its maximum.
extern const int ScaleSteps[];
extern const int ScaleStepCount;

// Fills `displays` (room for DISPLAY_MAX) with the active displays, ordered by number.
BOOL DisplayGetAll(Display *displays, int *count, WCHAR *error);

// Returns the unique matching display, or NULL. Zero requests the primary display.
const Display *DisplayFind(const Display *displays, int count, int number);

BOOL DisplayGetCurrentMode(const Display *display, DisplayMode *mode, WCHAR *error);

// The modes the display reports for its current orientation, largest first, without duplicates.
// The caller frees `*modes`.
BOOL DisplayGetModes(const Display *display, DisplayMode **modes, int *count, WCHAR *error);

// Called with the temporary mode active. The dialog can choose a supported scale
// and return IDOK, IDCANCEL to revert, or -1 if confirmation is unavailable.
typedef int (*DisplayConfirm)(HWND owner, const ScaleInfo *available, int *scale);

// Zero fields are omitted. A successful change returns the actual mode in *mode.
// The command line passes NULL for confirm. Cancelling a preview is also a success.
BOOL DisplayApply(const Display *display, DisplayMode *mode, int scale,
    HWND owner, DisplayConfirm confirm, WCHAR *error);

BOOL DisplayGetScale(const Display *display, ScaleInfo *scale, WCHAR *error);

// Whether `percent` is one of ScaleSteps.
BOOL DisplayIsScaleStep(int percent);

// Writes "100, 125, 150, ..." into `text`.
void DisplayFormatScaleSteps(WCHAR *text, size_t length);

// Extracts the display number from a GDI device name such as "\\.\DISPLAY2".
int DisplayParseNumber(const WCHAR *deviceName);
