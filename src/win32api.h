/* The subset of the Win32 API used by the CPC recompiler and its games,
   declared here so the build needs no Windows SDK. x64 only. */
#ifndef WIN32API_H
#define WIN32API_H
#include <stdint.h>
#include <stddef.h>

typedef void *HANDLE, *HWND, *HINSTANCE, *HDC, *HICON, *HCURSOR, *HBRUSH, *HMENU, *HMONITOR, *HWAVEOUT, *HFONT, *HGDIOBJ, *HDROP, *HMODULE;
typedef uint32_t UINT, DWORD;
typedef int32_t LONG, BOOL;
typedef uint16_t WORD;
typedef uint8_t BYTE;
typedef uintptr_t WPARAM, UINT_PTR;
typedef intptr_t LPARAM, LRESULT, LONG_PTR;
typedef LRESULT (*WNDPROC)(HWND, UINT, WPARAM, LPARAM);
typedef DWORD (*THREADPROC)(void *);
typedef struct { LONG x, y; } POINT;
typedef struct { LONG left, top, right, bottom; } RECT;
typedef struct { HWND hwnd; UINT message; WPARAM wParam; LPARAM lParam; DWORD time; POINT pt; DWORD priv; } MSG;
typedef struct {
    UINT cbSize, style; WNDPROC lpfnWndProc; int cbClsExtra, cbWndExtra; HINSTANCE hInstance;
    HICON hIcon; HCURSOR hCursor; HBRUSH hbrBackground; const char *lpszMenuName, *lpszClassName; HICON hIconSm;
} WNDCLASSEXA;
typedef struct {
    DWORD biSize; LONG biWidth, biHeight; WORD biPlanes, biBitCount; DWORD biCompression, biSizeImage;
    LONG biXPelsPerMeter, biYPelsPerMeter; DWORD biClrUsed, biClrImportant;
} BITMAPINFOHEADER;
typedef struct { BITMAPINFOHEADER h; DWORD colors[3]; } BITMAPINFO;
#pragma pack(push, 1)
typedef struct { WORD wFormatTag, nChannels; DWORD nSamplesPerSec, nAvgBytesPerSec; WORD nBlockAlign, wBitsPerSample, cbSize; } WAVEFORMATEX;
#pragma pack(pop)
typedef struct WAVEHDR { char *lpData; DWORD dwBufferLength, dwBytesRecorded; uintptr_t dwUser; DWORD dwFlags, dwLoops; struct WAVEHDR *lpNext; uintptr_t reserved; } WAVEHDR;
typedef struct { DWORD cbSize; RECT rcMonitor, rcWork; DWORD dwFlags; } MONITORINFO;
typedef struct {
    DWORD lStructSize; HWND hwndOwner; HINSTANCE hInstance; const char *lpstrFilter; char *lpstrCustomFilter;
    DWORD nMaxCustFilter, nFilterIndex; char *lpstrFile; DWORD nMaxFile; char *lpstrFileTitle; DWORD nMaxFileTitle;
    const char *lpstrInitialDir, *lpstrTitle; DWORD Flags; WORD nFileOffset, nFileExtension; const char *lpstrDefExt;
    LPARAM lCustData; void *lpfnHook; const char *lpTemplateName; void *pvReserved; DWORD dwReserved, FlagsEx;
} OPENFILENAMEA;
typedef struct {
    DWORD cb; char *lpReserved, *lpDesktop, *lpTitle; DWORD dwX, dwY, dwXSize, dwYSize, dwXCountChars, dwYCountChars, dwFillAttribute, dwFlags;
    WORD wShowWindow, cbReserved2; BYTE *lpReserved2; HANDLE hStdInput, hStdOutput, hStdError;
} STARTUPINFOA;
typedef struct { HANDLE hProcess, hThread; DWORD dwProcessId, dwThreadId; } PROCESS_INFORMATION;
typedef struct { DWORD nLength; void *lpSecurityDescriptor; BOOL bInheritHandle; } SECURITY_ATTRIBUTES;
typedef struct { WORD wProcessorArchitecture, wReserved; DWORD dwPageSize; void *lpMinimumApplicationAddress, *lpMaximumApplicationAddress;
                 uintptr_t dwActiveProcessorMask; DWORD dwNumberOfProcessors, dwProcessorType, dwAllocationGranularity; WORD wProcessorLevel, wProcessorRevision; } SYSTEM_INFO;
typedef struct { WORD wButtons; BYTE bLeftTrigger, bRightTrigger; int16_t sThumbLX, sThumbLY, sThumbRX, sThumbRY; } XINPUT_GAMEPAD;
typedef struct { DWORD dwPacketNumber; XINPUT_GAMEPAD Gamepad; } XINPUT_STATE;

#define DECL __declspec(dllimport)
/* kernel32 */
DECL HINSTANCE GetModuleHandleA(const char *);
DECL void ExitProcess(UINT);
DECL void Sleep(DWORD);
DECL BOOL QueryPerformanceCounter(int64_t *);
DECL BOOL QueryPerformanceFrequency(int64_t *);
DECL DWORD GetModuleFileNameA(HMODULE, char *, DWORD);
DECL HANDLE CreateFileA(const char *, DWORD, DWORD, SECURITY_ATTRIBUTES *, DWORD, DWORD, HANDLE);
DECL BOOL ReadFile(HANDLE, void *, DWORD, DWORD *, void *);
DECL BOOL WriteFile(HANDLE, const void *, DWORD, DWORD *, void *);
DECL BOOL CloseHandle(HANDLE);
DECL DWORD GetFileSize(HANDLE, DWORD *);
DECL DWORD SetFilePointer(HANDLE, LONG, LONG *, DWORD);
DECL HANDLE GetProcessHeap(void);
DECL void *HeapAlloc(HANDLE, DWORD, size_t);
DECL BOOL HeapFree(HANDLE, DWORD, void *);
DECL void *HeapReAlloc(HANDLE, DWORD, void *, size_t);
DECL BOOL CreateProcessA(const char *, char *, SECURITY_ATTRIBUTES *, SECURITY_ATTRIBUTES *, BOOL, DWORD, void *, const char *, STARTUPINFOA *, PROCESS_INFORMATION *);
DECL DWORD WaitForSingleObject(HANDLE, DWORD);
DECL BOOL GetExitCodeProcess(HANDLE, DWORD *);
DECL DWORD GetTempPathA(DWORD, char *);
DECL BOOL CreateDirectoryA(const char *, SECURITY_ATTRIBUTES *);
DECL DWORD SearchPathA(const char *, const char *, const char *, DWORD, char *, char **);
DECL HANDLE CreateThread(SECURITY_ATTRIBUTES *, size_t, THREADPROC, void *, DWORD, DWORD *);
DECL DWORD GetTickCount(void);
DECL BOOL CopyFileA(const char *, const char *, BOOL);
DECL BOOL DeleteFileA(const char *);
DECL HMODULE LoadLibraryA(const char *);
DECL void *GetProcAddress(HMODULE, const char *);
DECL DWORD GetFileAttributesA(const char *);
DECL DWORD GetEnvironmentVariableA(const char *, char *, DWORD);
DECL void GetSystemInfo(SYSTEM_INFO *);
DECL int MultiByteToWideChar(UINT, DWORD, const char *, int, uint16_t *, int);
typedef struct { DWORD lo, hi; } FILETIME_;
typedef struct { DWORD dwFileAttributes; FILETIME_ c, a, w; DWORD nFileSizeHigh, nFileSizeLow, r0, r1; char cFileName[260]; char cAlternateFileName[14]; } WIN32_FIND_DATAA;
DECL HANDLE FindFirstFileA(const char *, WIN32_FIND_DATAA *);
DECL BOOL FindNextFileA(HANDLE, WIN32_FIND_DATAA *);
DECL BOOL FindClose(HANDLE);
DECL DWORD GetPrivateProfileStringA(const char *, const char *, const char *, char *, DWORD, const char *);
DECL BOOL WritePrivateProfileStringA(const char *, const char *, const char *, const char *);
/* user32 */
DECL BOOL SetProcessDPIAware(void);
DECL WORD RegisterClassExA(const WNDCLASSEXA *);
DECL HWND CreateWindowExA(DWORD, const char *, const char *, DWORD, int, int, int, int, HWND, HMENU, HINSTANCE, void *);
DECL BOOL ShowWindow(HWND, int);
DECL BOOL PeekMessageA(MSG *, HWND, UINT, UINT, UINT);
DECL BOOL GetMessageA(MSG *, HWND, UINT, UINT);
DECL BOOL TranslateMessage(const MSG *);
DECL LRESULT DispatchMessageA(const MSG *);
DECL LRESULT DefWindowProcA(HWND, UINT, WPARAM, LPARAM);
DECL LRESULT SendMessageA(HWND, UINT, WPARAM, LPARAM);
DECL BOOL PostMessageA(HWND, UINT, WPARAM, LPARAM);
DECL void PostQuitMessage(int);
DECL HDC GetDC(HWND);
DECL int ReleaseDC(HWND, HDC);
DECL BOOL GetClientRect(HWND, RECT *);
DECL BOOL AdjustWindowRect(RECT *, DWORD, BOOL);
DECL HCURSOR LoadCursorA(HINSTANCE, const char *);
DECL HICON LoadIconA(HINSTANCE, const char *);
DECL int MessageBoxA(HWND, const char *, const char *, UINT);
DECL LONG_PTR SetWindowLongPtrA(HWND, int, LONG_PTR);
DECL BOOL SetWindowPos(HWND, HWND, int, int, int, int, UINT);
DECL BOOL GetWindowRect(HWND, RECT *);
DECL HMONITOR MonitorFromWindow(HWND, DWORD);
DECL BOOL GetMonitorInfoA(HMONITOR, MONITORINFO *);
DECL int GetSystemMetrics(int);
DECL BOOL SetWindowTextA(HWND, const char *);
DECL int GetWindowTextA(HWND, char *, int);
DECL BOOL EnableWindow(HWND, BOOL);
DECL UINT_PTR SetTimer(HWND, UINT_PTR, UINT, void *);
DECL BOOL DestroyWindow(HWND);
DECL BOOL GetCursorPos(POINT *);
DECL HWND GetDlgItem(HWND, int);
typedef struct { HDC hdc; BOOL fErase; RECT rcPaint; BOOL fRestore, fIncUpdate; BYTE rgbReserved[32]; } PAINTSTRUCT;
DECL HDC BeginPaint(HWND, PAINTSTRUCT *);
DECL BOOL EndPaint(HWND, const PAINTSTRUCT *);
DECL BOOL InvalidateRect(HWND, const RECT *, BOOL);
DECL BOOL KillTimer(HWND, UINT_PTR);
/* gdi32 */
DECL int StretchDIBits(HDC, int, int, int, int, int, int, int, int, const void *, const BITMAPINFO *, UINT, DWORD);
DECL BOOL PatBlt(HDC, int, int, int, int, DWORD);
DECL HGDIOBJ GetStockObject(int);
DECL HFONT CreateFontA(int, int, int, int, int, DWORD, DWORD, DWORD, DWORD, DWORD, DWORD, DWORD, DWORD, const char *);
DECL HGDIOBJ SelectObject(HDC, HGDIOBJ);
typedef struct { LONG cx, cy; } SIZE;
DECL BOOL GetTextExtentPoint32A(HDC, const char *, int, SIZE *);
/* winmm */
DECL UINT waveOutOpen(HWAVEOUT *, UINT, const WAVEFORMATEX *, uintptr_t, uintptr_t, DWORD);
DECL UINT waveOutPrepareHeader(HWAVEOUT, WAVEHDR *, UINT);
DECL UINT waveOutWrite(HWAVEOUT, WAVEHDR *, UINT);
DECL UINT waveOutReset(HWAVEOUT);
DECL UINT timeBeginPeriod(UINT);
/* shell32 / comdlg32 (builder only) */
DECL void DragAcceptFiles(HWND, BOOL);
DECL UINT DragQueryFileA(HDROP, UINT, char *, UINT);
DECL void DragFinish(HDROP);
DECL HINSTANCE ShellExecuteA(HWND, const char *, const char *, const char *, const char *, int);
DECL BOOL GetOpenFileNameA(OPENFILENAMEA *);

#define WM_CREATE 0x0001
#define WM_DESTROY 0x0002
#define WM_SIZE 0x0005
#define WM_KILLFOCUS 0x0008
#define WM_SETFONT 0x0030
#define WM_PAINT 0x000F
#define WM_CLOSE 0x0010
#define WM_ERASEBKGND 0x0014
#define WM_KEYDOWN 0x0100
#define WM_KEYUP 0x0101
#define WM_CHAR 0x0102
#define WM_SYSKEYDOWN 0x0104
#define WM_SYSKEYUP 0x0105
#define WM_COMMAND 0x0111
#define WM_TIMER 0x0113
#define WM_DROPFILES 0x0233
#define WM_APP 0x8000
#define WS_OVERLAPPEDWINDOW 0x00CF0000
#define WS_POPUP 0x80000000u
#define WS_VISIBLE 0x10000000
#define WS_CHILD 0x40000000
#define WS_BORDER 0x00800000
#define WS_VSCROLL 0x00200000
#define WS_TABSTOP 0x00010000
#define ES_MULTILINE 0x0004
#define ES_AUTOVSCROLL 0x0040
#define ES_AUTOHSCROLL 0x0080
#define ES_READONLY 0x0800
#define BS_PUSHBUTTON 0
#define BS_DEFPUSHBUTTON 1
#define EM_SETSEL 0x00B1
#define EM_REPLACESEL 0x00C2
#define CW_USEDEFAULT ((int)0x80000000)
#define PM_REMOVE 1
#define GWL_STYLE (-16)
#define SWP_NOZORDER 0x0004
#define SWP_FRAMECHANGED 0x0020
#define WHDR_DONE 1
#define WHDR_PREPARED 2
#define GENERIC_READ 0x80000000u
#define GENERIC_WRITE 0x40000000u
#define FILE_SHARE_READ 1
#define CREATE_ALWAYS 2
#define OPEN_EXISTING 3
#define OPEN_ALWAYS 4
#define FILE_END 2
#define INVALID_HANDLE ((HANDLE)(intptr_t)-1)
#define INFINITE 0xFFFFFFFFu
#define CREATE_NO_WINDOW 0x08000000
#define STARTF_USESTDHANDLES 0x00000100
#define STARTF_USESHOWWINDOW 0x00000001
#define INVALID_FILE_ATTRIBUTES 0xFFFFFFFFu
#endif
