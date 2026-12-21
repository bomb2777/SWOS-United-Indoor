/*
 * desktop_icon.c -- a shortcut to the game on the Windows desktop, made once.
 *
 * A project that names one (PROJECT_DESKTOP_ICON, include/project_identity.h) gets it at the first
 * start of the game on Windows: "<name>.lnk" on the player's desktop, pointing at this SWOS.exe,
 * started in its folder, with its icon. A zip unpacked by hand has no installer to make one.
 * Made once: "desktop_icon.txt" in the player's folder says it was, so a player who deletes the
 * shortcut is not given it again. Not in a test rig.
 *
 * Its own file because <windows.h> must not meet the game's headers (platform_timer.c). ole32 and
 * shell32 are loaded here, not linked: the program's imports and the shipped DLL list stay as
 * they are (both are Windows' own).
 */
#include "project_identity.h"

#if defined(PROJECT_DESKTOP_ICON) && (defined(_WIN32) || defined(__CYGWIN__)) && !defined(SWOS_OGXBOX_BUILD)

#include <stdint.h>
#include <stdio.h>
#include <wchar.h>
#include <string.h>
#include <windows.h>
#include <objbase.h>
#include <shlobj.h>
#include <shobjidl.h>

extern const char *swos_user_dir(void);

static const GUID kClsidShellLink  = {0x00021401, 0x0000, 0x0000, {0xC0, 0, 0, 0, 0, 0, 0, 0x46}};
static const GUID kIidShellLinkW   = {0x000214F9, 0x0000, 0x0000, {0xC0, 0, 0, 0, 0, 0, 0, 0x46}};
static const GUID kIidPersistFile  = {0x0000010B, 0x0000, 0x0000, {0xC0, 0, 0, 0, 0, 0, 0, 0x46}};
static const GUID kFolderDesktop   = {0xB4BFCC3A, 0xDB2C, 0x424C, {0xB0, 0x29, 0x7F, 0xE9, 0x9A, 0x87, 0xC6, 0x41}};

typedef HRESULT (WINAPI *CoInitializeEx_t)(LPVOID, DWORD);
typedef void    (WINAPI *CoUninitialize_t)(void);
typedef HRESULT (WINAPI *CoCreateInstance_t)(REFCLSID, LPUNKNOWN, DWORD, REFIID, LPVOID *);
typedef void    (WINAPI *CoTaskMemFree_t)(LPVOID);
typedef HRESULT (WINAPI *SHGetKnownFolderPath_t)(REFGUID, DWORD, HANDLE, PWSTR *);

/* 0 made (or there already), -1 not */
static int32_t make_link(void)
{
    HMODULE ole = LoadLibraryW(L"ole32.dll"), shell = LoadLibraryW(L"shell32.dll");
    CoInitializeEx_t coInit = ole ? (CoInitializeEx_t)(void *)GetProcAddress(ole, "CoInitializeEx") : NULL;
    CoUninitialize_t coUninit = ole ? (CoUninitialize_t)(void *)GetProcAddress(ole, "CoUninitialize") : NULL;
    CoCreateInstance_t coCreate = ole ? (CoCreateInstance_t)(void *)GetProcAddress(ole, "CoCreateInstance") : NULL;
    CoTaskMemFree_t coFree = ole ? (CoTaskMemFree_t)(void *)GetProcAddress(ole, "CoTaskMemFree") : NULL;
    SHGetKnownFolderPath_t knownFolder =
        shell ? (SHGetKnownFolderPath_t)(void *)GetProcAddress(shell, "SHGetKnownFolderPath") : NULL;
    WCHAR exe[MAX_PATH], dir[MAX_PATH], link[MAX_PATH + 64];
    PWSTR desktop = NULL;
    IShellLinkW *sl = NULL;
    IPersistFile *pf = NULL;
    HRESULT init = E_FAIL;
    int32_t rc = -1;
    DWORD n;

    if (!coInit || !coUninit || !coCreate || !coFree || !knownFolder)
        goto out;
    n = GetModuleFileNameW(NULL, exe, MAX_PATH);
    if (n == 0 || n >= MAX_PATH)
        goto out;
    memcpy(dir, exe, sizeof exe);
    {   WCHAR *slash = wcsrchr(dir, L'\\');
        if (!slash)
            goto out;
        *slash = 0; }
    /* (the desktop where Windows has it -- OneDrive's, when it moved it there) */
    if (FAILED(knownFolder(&kFolderDesktop, 0, NULL, &desktop)) || !desktop)
        goto out;
    /* (no swprintf: Cygwin's C library has neither _snwprintf nor %hs) */
    if (wcslen(desktop) + 1 >= MAX_PATH)
        goto out;
    wcscpy(link, desktop);
    wcscat(link, L"\\");
    n = (DWORD)wcslen(link);
    if (!MultiByteToWideChar(CP_UTF8, 0, PROJECT_DESKTOP_ICON ".lnk", -1, link + n,
                             (int)(sizeof link / sizeof link[0] - n)))
        goto out;
    if (GetFileAttributesW(link) != INVALID_FILE_ATTRIBUTES) {
        rc = 0;                         /* (there already: the player's own, kept as it is) */
        goto out;
    }
    init = coInit(NULL, COINIT_APARTMENTTHREADED);
    if (FAILED(init) && init != RPC_E_CHANGED_MODE)
        goto out;
    if (FAILED(coCreate(&kClsidShellLink, NULL, CLSCTX_INPROC_SERVER, &kIidShellLinkW, (void **)&sl)) || !sl)
        goto out;
    sl->lpVtbl->SetPath(sl, exe);
    sl->lpVtbl->SetWorkingDirectory(sl, dir);
    sl->lpVtbl->SetIconLocation(sl, exe, 0);
    sl->lpVtbl->SetDescription(sl, L"" PROJECT_NAME);
    if (SUCCEEDED(sl->lpVtbl->QueryInterface(sl, &kIidPersistFile, (void **)&pf)) && pf &&
        SUCCEEDED(pf->lpVtbl->Save(pf, link, TRUE)))
        rc = 0;
out:
    if (pf)
        pf->lpVtbl->Release(pf);
    if (sl)
        sl->lpVtbl->Release(sl);
    if (SUCCEEDED(init))
        coUninit();
    if (desktop)
        coFree(desktop);
    return rc;
}

void DesktopIcon_Once(void)
{
    char marker[1024];
    const char *user = swos_user_dir();
    FILE *f;

    if (!user || !*user)
        return;
    snprintf(marker, sizeof marker, "%s/desktop_icon.txt", user);
    if ((f = fopen(marker, "r")) != NULL) {
        fclose(f);
        return;
    }
    if (make_link() != 0) {
        fprintf(stderr, "[desktop] no shortcut \"%s\" made on the desktop (tried again next start)\n",
                PROJECT_DESKTOP_ICON);
        return;
    }
    fprintf(stderr, "[desktop] shortcut \"%s\" on the desktop\n", PROJECT_DESKTOP_ICON);
    if ((f = fopen(marker, "w")) != NULL) {
        fputs("The desktop shortcut was made once (src/desktop_icon.c). Delete this file to get it again.\n", f);
        fclose(f);
    }
}

#else

void DesktopIcon_Once(void) {}

#endif
