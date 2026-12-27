// gui_main.cpp - Zero-Dependency Colorful 5-Tab Win32 Studio GUI & CLI
// WinPE 7-11 Persistent Disk Installer + WinNTSetup OS Deployer + Full GUI for Native C++ Boot/Disk Utils
// Stock Windows DLLs only (kernel32, user32, gdi32, gdiplus, comctl32, comdlg32, advapi32, shell32, ole32).
#ifdef _WIN32

#define WIN32_LEAN_AND_MEAN
#include <windows.h>
#include <commctrl.h>
#include <commdlg.h>
#include <shellapi.h>
#include <shlobj.h>
#include <objidl.h>
#include <gdiplus.h>
#include <stdio.h>
#include <io.h>
#include <fcntl.h>
#include <string.h>
#include <string>
#include <vector>
#include <map>
#include "patcher_core.h"
#include "embedded_persist_svc.h"
#include "gpt_mbr.h"
#include "fat32_fs.h"
#include "regf_hive.h"
#include "bcd_utils.h"
#include "win_diskpart.h"
#include "winnt_setup.h"

#pragma comment(lib, "comctl32.lib")
#pragma comment(lib, "gdiplus.lib")

static constexpr int kWinW = 1020;
static constexpr int kWinH = 720;

// Control IDs across all 5 Studio tabs
enum {
    // Top Studio Navigation Tabs (owner-draw color-coded pills)
    IDC_TAB_0 = 100, // 1. WinPE Persistent
    IDC_TAB_1,       // 2. WinNTSetup OS
    IDC_TAB_2,       // 3. BCD Studio (bcdboot + bcdedit)
    IDC_TAB_3,       // 4. DiskPart & VHD
    IDC_TAB_4,       // 5. BootSect & Tools

    // Shared Bottom Status / Progress / Console
    IDC_PROGRESS = 120,
    IDC_STATUS_LABEL,
    IDC_LOG_EDIT,
    IDC_BTN_CLEAR_LOG,

    // --- Tab 0: WinPE Persistent Installer ---
    IDC_EDIT_SRC = 200,
    IDC_BTN_BROWSE_SRC,
    IDC_BTN_ANALYZE,
    IDC_COMBO_MODE,
    IDC_EDIT_INDEX,
    IDC_EDIT_VHDSZ,
    IDC_EDIT_ESP,
    IDC_COMBO_TARGET,
    IDC_BTN_BROWSE_TGT,
    IDC_BTN_REFRESH_DRV,
    IDC_CHK_FBWF,
    IDC_CHK_PERSISTSVC,
    IDC_CHK_STORAGE,
    IDC_CHK_BCD,
    IDC_CHK_XMAP,
    IDC_CHK_NOPAGEFILE,
    IDC_CHK_COMPANIONS,
    IDC_CHK_COMPACT,
    IDC_BTN_RUN,
    IDC_BTN_AUDIT,
    IDC_BTN_WHY255,

    // --- Tab 1: WinNTSetup OS Deployer ---
    IDC_WN_EDIT_SRC = 300,
    IDC_WN_BTN_BROWSE_SRC,
    IDC_WN_COMBO_EDITION,
    IDC_WN_COMBO_BOOT,
    IDC_WN_COMBO_INSTALL,
    IDC_WN_BTN_REFRESH,
    IDC_WN_COMBO_COMPACT,
    IDC_WN_COMBO_FW,
    IDC_WN_CHK_VHD,
    IDC_WN_EDIT_VHDSZ,
    IDC_WN_BTN_SAVEVHD,
    IDC_WN_CHK_BYPASS_HW,
    IDC_WN_CHK_BYPASS_MSA,
    IDC_WN_CHK_NOBITLOCKER,
    IDC_WN_CHK_CLASSICMENU,
    IDC_WN_CHK_SHOWEXT,
    IDC_WN_CHK_NOTELEM,
    IDC_WN_CHK_NOHIBER,
    IDC_WN_CHK_UNATTEND,
    IDC_WN_EDIT_USER,
    IDC_WN_EDIT_PCNAME,
    IDC_WN_EDIT_XML,
    IDC_WN_BTN_BROWSE_XML,
    IDC_WN_EDIT_DRV,
    IDC_WN_BTN_BROWSE_DRV,
    IDC_WN_EDIT_OEM,
    IDC_WN_BTN_BROWSE_OEM,
    IDC_WN_BTN_RUN,
    IDC_WN_BTN_BOOTONLY,
    IDC_WN_CHK_BOOTONLY,
    IDC_WN_BTN_PREVIEW_XML,
    IDC_WN_BTN_CHECK_READY,

    // --- Tab 2: BCD Studio (EasyBCD + BOOTICE + bcdboot + bcdedit) ---
    IDC_BCD_EDIT_WINDIR = 400,
    IDC_BCD_BTN_BROWSE_WIN,
    IDC_BCD_COMBO_ESP,
    IDC_BCD_COMBO_FW,
    IDC_BCD_EDIT_ISO,
    IDC_BCD_BTN_BROWSE_ISO,
    IDC_BCD_CHK_WINPE,
    IDC_BCD_BTN_DEPLOY,
    IDC_BCD_EDIT_STORE,
    IDC_BCD_BTN_BROWSE_STORE,
    IDC_BCD_BTN_LOAD_MENU,
    IDC_BCD_BTN_CREATESTORE,
    IDC_BCD_BTN_BACKUP,
    IDC_BCD_BTN_RESTORE,
    IDC_BCD_BTN_UEFI_NVRAM,
    IDC_BCD_COMBO_ENTRIES,
    IDC_BCD_BTN_MOVEUP,
    IDC_BCD_BTN_MOVEDOWN,
    IDC_BCD_BTN_MENU_DEF,
    IDC_BCD_BTN_CLONE,
    IDC_BCD_BTN_REMOVE,
    IDC_BCD_BTN_ENUM,
    IDC_BCD_COMBO_ADDTYPE,
    IDC_BCD_EDIT_ADDTGT,
    IDC_BCD_BTN_BROWSE_ADD,
    IDC_BCD_EDIT_ADDTITLE,
    IDC_BCD_BTN_ADDENTRY,
    IDC_BCD_CHK_LEGACYMENU,
    IDC_BCD_CHK_FLAG_WINPE,
    IDC_BCD_CHK_NOINTEG,
    IDC_BCD_CHK_TESTSIGN,
    IDC_BCD_CHK_DETECTHAL,
    IDC_BCD_CHK_SAFEBOOT,
    IDC_BCD_EDIT_TIMEOUT,
    IDC_BCD_BTN_APPLYFLAGS,
    IDC_BCD_BTN_SETTIMEOUT,
    IDC_BCD_COMBO_OBJ,
    IDC_BCD_COMBO_ELEM,
    IDC_BCD_EDIT_VAL,
    IDC_BCD_BTN_SET,
    IDC_BCD_BTN_DELVAL,
    IDC_BCD_BTN_CREATEOBJ,
    IDC_BCD_BTN_SETDEF,

    // --- Tab 3: DiskPart & VHD ---
    IDC_DP_BTN_LIST_DISK = 500,
    IDC_DP_BTN_LIST_VOL,
    IDC_DP_EDIT_VHD,
    IDC_DP_BTN_SAVE_VHD,
    IDC_DP_EDIT_SZ,
    IDC_DP_COMBO_STYLE,
    IDC_DP_BTN_CREATE_VHD,
    IDC_DP_BTN_DETACH_VHD,
    IDC_DP_BTN_PRESET_LIST,
    IDC_DP_BTN_PRESET_GPT,
    IDC_DP_BTN_PRESET_MBR,
    IDC_DP_BTN_LOAD_SCRIPT,
    IDC_DP_BTN_RUN_SCRIPT,
    IDC_DP_EDIT_SCRIPT,

    // --- Tab 4: BootSect, FAT32 & WIM Tools ---
    IDC_TL_COMBO_BSTARGET = 600,
    IDC_TL_BTN_BSBROWSE,
    IDC_TL_CHK_BSMBR,
    IDC_TL_BTN_BSRUN,
    IDC_TL_EDIT_FATIMG,
    IDC_TL_BTN_FATSAVE,
    IDC_TL_EDIT_FATSZ,
    IDC_TL_EDIT_FATLAB,
    IDC_TL_BTN_FATRUN,
    IDC_TL_EDIT_WIMSRC,
    IDC_TL_BTN_WIMBROWSE,
    IDC_TL_EDIT_WIMIDX,
    IDC_TL_BTN_WIMINSPECT,
    IDC_TL_EDIT_WIMDST,
    IDC_TL_BTN_WIMDSTBROWSE,
    IDC_TL_BTN_WIMAPPLY,
};

static const UINT WM_APP_LOG      = WM_APP + 10;
static const UINT WM_APP_PROGRESS = WM_APP + 11;
static const UINT WM_APP_DONE     = WM_APP + 12;

enum class BtnTheme {
    SkyBlue,
    Emerald,
    Violet,
    Amber,
    Rose,
    Slate,
};

struct TabMeta {
    const wchar_t* title;
    const wchar_t* tipBanner;
    const wchar_t* tooltip;
    COLORREF       accent;
    COLORREF       tintBg;
};

static const TabMeta kTabs[5] = {
    {
        L"1. WinPE Persistent",
        L"Tip: Pick any WinPE 7-11 WIM + NTFS drive/VHDX, then click Install & Patch!",
        L"Install any WinPE 7/8/8.1/10/11 ISO/WIM onto a real disk or VHDX with permanent file & registry saving across reboots.",
        RGB(2, 132, 199),   RGB(224, 242, 254)
    },
    {
        L"2. WinNTSetup OS",
        L"Tip: Green dots = ready! Install full Windows OR check 'Boot Only' to repair bootloaders.",
        L"Install full Windows 7-11 (install.wim/esd) with CompactOS, Win11 bypasses & unattend.xml — or use Boot-Only mode to install/repair boot files for an existing Windows OS.",
        RGB(5, 150, 105),   RGB(209, 250, 229)
    },
    {
        L"3. BCD Studio",
        L"Tip: EasyBCD & BOOTICE — reorder menu, add VHDX/WIM, toggle flags & UEFI NVRAM.",
        L"Full EasyBCD & BOOTICE visual BCD editor + native C++ bcdboot/bcdedit. Manage boot order, add Windows/WinPE/VHDX/WIM entries, backup/restore BCD & inspect UEFI NVRAM.",
        RGB(124, 58, 237),  RGB(237, 233, 254)
    },
    {
        L"4. DiskPart && VHD",
        L"Tip: Native C++ diskpart & VHDX — list disks, build VHDXs or run scripts.",
        L"Visual GUI for built-in C++ diskpart and VHD/VHDX manager. Partition & format disks or raw images natively.",
        RGB(217, 119, 6),   RGB(254, 243, 199)
    },
    {
        L"5. BootSect && Tools",
        L"Tip: Write NT60 boot sectors, format UEFI FAT32 ESPs, or apply WIMs natively.",
        L"Visual GUI for built-in C++ bootsect /nt60, pure C++ FAT32 formatter (mkfat32), and native wimgapi.dll WIM applier.",
        RGB(225, 29, 72),   RGB(255, 228, 230)
    }
};

struct AppState {
    HWND hwnd = NULL;
    HWND hTooltip = NULL;
    HFONT hFont = NULL;
    HFONT hFontBold = NULL;
    HFONT hFontTitle = NULL;
    HFONT hFontSub = NULL;
    HFONT hFontCard = NULL;
    HFONT hFontMono = NULL;
    HBRUSH hBgBrush = NULL;
    HBRUSH hCardBrush = NULL;
    HBRUSH hTermBrush = NULL;
    HICON  hAppIcon = NULL;
    ULONG_PTR gdipToken = 0;

    int  activeTab = 0;
    bool busy = false;
    std::vector<HWND> tabCtrls[5];
    std::map<int, BtnTheme> btnThemes;

    winpe::WimInfo loadedWim;
    winpe::DetectedWinPeProfile loadedProfile;
    winpe::WimInfo wnWim;
    winpe::winnt::ReadinessLights wnLights;
    winpe::winnt::ReadinessLights peLights;
    std::vector<winpe::bootutil::BcdStore::EntrySummary> bcdEntries;
};

static AppState g_app;

static std::wstring Utf8ToW(const std::string& s) {
    if (s.empty()) return L"";
    int n = MultiByteToWideChar(CP_UTF8, 0, s.c_str(), -1, NULL, 0);
    if (n <= 0) return L"";
    std::wstring w(n - 1, L'\0');
    MultiByteToWideChar(CP_UTF8, 0, s.c_str(), -1, &w[0], n);
    return w;
}

static std::string WToUtf8(const std::wstring& w) {
    if (w.empty()) return "";
    int n = WideCharToMultiByte(CP_UTF8, 0, w.c_str(), -1, NULL, 0, NULL, NULL);
    if (n <= 0) return "";
    std::string s(n - 1, '\0');
    WideCharToMultiByte(CP_UTF8, 0, w.c_str(), -1, &s[0], n, NULL, NULL);
    return s;
}

static std::string GetCtrlTextUtf8(HWND hwnd, int id) {
    HWND h = GetDlgItem(hwnd, id);
    if (!h) return "";
    int len = GetWindowTextLengthW(h);
    std::wstring w(len + 1, L'\0');
    GetWindowTextW(h, &w[0], len + 1);
    w.resize(wcslen(w.c_str()));
    return WToUtf8(w);
}

static bool IsChecked(HWND hwnd, int id) {
    return SendDlgItemMessageW(hwnd, id, BM_GETCHECK, 0, 0) == BST_CHECKED;
}

static void AppendLogW(HWND hwnd, const std::wstring& text) {
    HWND hEdit = GetDlgItem(hwnd, IDC_LOG_EDIT);
    if (!hEdit) return;
    int len = GetWindowTextLengthW(hEdit);
    SendMessageW(hEdit, EM_SETSEL, (WPARAM)len, (LPARAM)len);
    std::wstring line = text + L"\r\n";
    SendMessageW(hEdit, EM_REPLACESEL, FALSE, (LPARAM)line.c_str());
}

static void SetLogTextW(HWND hwnd, const std::wstring& text) {
    SetDlgItemTextW(hwnd, IDC_LOG_EDIT, text.c_str());
}

static void AddTooltip(HWND hCtrl, const wchar_t* text) {
    if (!g_app.hTooltip || !hCtrl || !text || !*text) return;
    TOOLINFOW ti = {};
    ti.cbSize   = sizeof(ti);
    ti.uFlags   = TTF_IDISHWND | TTF_SUBCLASS;
    ti.hwnd     = g_app.hwnd;
    ti.uId      = (UINT_PTR)hCtrl;
    ti.lpszText = (LPWSTR)text;
    SendMessageW(g_app.hTooltip, TTM_ADDTOOLW, 0, (LPARAM)&ti);
}

static std::string ExtractCleanDrive(const std::string& raw) {
    size_t sp = raw.find("  [");
    if (sp != std::string::npos) return raw.substr(0, sp);
    return raw;
}

static void PopulateDriveCombo(HWND hCombo, bool includeFat32OnlyHint = false) {
    if (!hCombo) return;
    std::wstring prev;
    int prevLen = GetWindowTextLengthW(hCombo);
    if (prevLen > 0) {
        prev.resize(prevLen + 1);
        GetWindowTextW(hCombo, &prev[0], prevLen + 1);
        prev.resize(wcslen(prev.c_str()));
    }
    SendMessageW(hCombo, CB_RESETCONTENT, 0, 0);

    DWORD mask = GetLogicalDrives();
    for (int i = 0; i < 26; i++) {
        if (!(mask & (1u << i))) continue;
        wchar_t root[4] = { (wchar_t)(L'A' + i), L':', L'\\', 0 };
        UINT dtype = GetDriveTypeW(root);
        if (dtype != DRIVE_FIXED && dtype != DRIVE_REMOVABLE) continue;
        wchar_t volName[64] = {}, fsName[32] = {};
        GetVolumeInformationW(root, volName, _countof(volName), NULL, NULL, NULL, fsName, _countof(fsName));
        ULARGE_INTEGER freeBytes = {}, totalBytes = {};
        GetDiskFreeSpaceExW(root, &freeBytes, &totalBytes, NULL);
        double totalGb = (double)totalBytes.QuadPart / (1024.0 * 1024.0 * 1024.0);
        double freeGb  = (double)freeBytes.QuadPart  / (1024.0 * 1024.0 * 1024.0);
        wchar_t item[256];
        _snwprintf_s(item, _countof(item), _TRUNCATE,
            L"%s  [%s | %s | %.1f GB free / %.1f GB]",
            root, volName[0] ? volName : L"Local Disk",
            fsName[0] ? fsName : L"RAW", freeGb, totalGb);
        SendMessageW(hCombo, CB_ADDSTRING, 0, (LPARAM)item);
    }
    (void)includeFat32OnlyHint;
    if (!prev.empty()) SetWindowTextW(hCombo, prev.c_str());
    else if (SendMessageW(hCombo, CB_GETCOUNT, 0, 0) > 0) SendMessageW(hCombo, CB_SETCURSEL, 0, 0);
}

static void RefreshAllDriveCombos(HWND hwnd) {
    PopulateDriveCombo(GetDlgItem(hwnd, IDC_COMBO_TARGET));
    PopulateDriveCombo(GetDlgItem(hwnd, IDC_WN_COMBO_BOOT), true);
    PopulateDriveCombo(GetDlgItem(hwnd, IDC_WN_COMBO_INSTALL));
    PopulateDriveCombo(GetDlgItem(hwnd, IDC_BCD_COMBO_ESP), true);
    PopulateDriveCombo(GetDlgItem(hwnd, IDC_TL_COMBO_BSTARGET));
}

static void UpdateReadinessLights(HWND hwnd) {
    // WinPE tab lights
    std::string peSrc = GetCtrlTextUtf8(hwnd, IDC_EDIT_SRC);
    std::string peTgt = ExtractCleanDrive(GetCtrlTextUtf8(hwnd, IDC_COMBO_TARGET));
    int peMode = (int)SendDlgItemMessageW(hwnd, IDC_COMBO_MODE, CB_GETCURSEL, 0, 0);
    g_app.peLights = winpe::winnt::EvaluateWinNtReadinessWin32(peSrc, peTgt, peTgt, peMode == 2);
    if (peMode == 1) {
        g_app.peLights.sourceLight = 2;
        g_app.peLights.sourceHint  = "In-place patch mode (no source WIM required)";
    }

    // WinNTSetup tab lights
    std::string wnSrc  = GetCtrlTextUtf8(hwnd, IDC_WN_EDIT_SRC);
    std::string wnBoot = ExtractCleanDrive(GetCtrlTextUtf8(hwnd, IDC_WN_COMBO_BOOT));
    std::string wnInst = ExtractCleanDrive(GetCtrlTextUtf8(hwnd, IDC_WN_COMBO_INSTALL));
    bool wnVhd      = IsChecked(hwnd, IDC_WN_CHK_VHD);
    bool wnBootOnly = IsChecked(hwnd, IDC_WN_CHK_BOOTONLY);
    g_app.wnLights = winpe::winnt::EvaluateWinNtReadinessWin32(wnSrc, wnBoot, wnInst, wnVhd, wnBootOnly);

    InvalidateRect(hwnd, NULL, FALSE);
}

static void SyncBcdFlagsFromSelection(HWND hwnd) {
    int sel = (int)SendDlgItemMessageW(hwnd, IDC_BCD_COMBO_ENTRIES, CB_GETCURSEL, 0, 0);
    if (sel < 0 || sel >= (int)g_app.bcdEntries.size()) return;
    const auto& e = g_app.bcdEntries[(size_t)sel];
    SendDlgItemMessageW(hwnd, IDC_BCD_CHK_LEGACYMENU, BM_SETCHECK, e.legacyMenu ? BST_CHECKED : BST_UNCHECKED, 0);
    SendDlgItemMessageW(hwnd, IDC_BCD_CHK_FLAG_WINPE, BM_SETCHECK, e.isWinPe ? BST_CHECKED : BST_UNCHECKED, 0);
    SendDlgItemMessageW(hwnd, IDC_BCD_CHK_NOINTEG,    BM_SETCHECK, e.noIntegrityChecks ? BST_CHECKED : BST_UNCHECKED, 0);
    SendDlgItemMessageW(hwnd, IDC_BCD_CHK_TESTSIGN,   BM_SETCHECK, e.testSigning ? BST_CHECKED : BST_UNCHECKED, 0);
    SendDlgItemMessageW(hwnd, IDC_BCD_CHK_DETECTHAL,  BM_SETCHECK, e.detectHal ? BST_CHECKED : BST_UNCHECKED, 0);
    SendDlgItemMessageW(hwnd, IDC_BCD_CHK_SAFEBOOT,   BM_SETCHECK, e.safeBoot ? BST_CHECKED : BST_UNCHECKED, 0);
    SetDlgItemTextW(hwnd, IDC_BCD_COMBO_OBJ, Utf8ToW(e.guid).c_str());
}

static std::string GetSelectedBcdEntryGuid(HWND hwnd) {
    int sel = (int)SendDlgItemMessageW(hwnd, IDC_BCD_COMBO_ENTRIES, CB_GETCURSEL, 0, 0);
    if (sel >= 0 && sel < (int)g_app.bcdEntries.size()) return g_app.bcdEntries[(size_t)sel].guid;
    return "{default}";
}

static bool RefreshBcdMenuFromStore(HWND hwnd, bool logSummary = true, const std::string& selectGuid = "") {
    std::string storePath = GetCtrlTextUtf8(hwnd, IDC_BCD_EDIT_STORE);
    HWND hEnt = GetDlgItem(hwnd, IDC_BCD_COMBO_ENTRIES);
    HWND hObj = GetDlgItem(hwnd, IDC_BCD_COMBO_OBJ);
    if (!hEnt) return false;

    winpe::bootutil::BcdStore bcd;
    if (!bcd.Open(storePath, false)) {
        if (logSummary) {
            SetLogTextW(hwnd, Utf8ToW("[WARN] Could not open BCD store: " + storePath +
                                      "\r\nTip: Click 'Browse' to open an existing BCD hive, or 'New BCD' to synthesize one from scratch."));
        }
        return false;
    }

    g_app.bcdEntries = bcd.ListBootEntries();
    uint64_t timeoutSec = bcd.GetTimeoutSec();
    bcd.Close();

    SendMessageW(hEnt, CB_RESETCONTENT, 0, 0);
    SendMessageW(hObj, CB_RESETCONTENT, 0, 0);
    SendMessageW(hObj, CB_ADDSTRING, 0, (LPARAM)L"{default}");
    SendMessageW(hObj, CB_ADDSTRING, 0, (LPARAM)L"{bootmgr}");
    SendMessageW(hObj, CB_ADDSTRING, 0, (LPARAM)L"{globalsettings}");
    SendMessageW(hObj, CB_ADDSTRING, 0, (LPARAM)L"{bootloadersettings}");
    SendMessageW(hObj, CB_ADDSTRING, 0, (LPARAM)L"{ramdiskoptions}");

    int wantIdx = 0;
    std::string rpt = "=== EasyBCD / BOOTICE Menu Loaded (" + storePath + ") ===\r\n";
    rpt += "Boot Timeout : " + std::to_string(timeoutSec) + " sec  |  Entries: " + std::to_string(g_app.bcdEntries.size()) + "\r\n\r\n";

    for (size_t i = 0; i < g_app.bcdEntries.size(); ++i) {
        const auto& e = g_app.bcdEntries[i];
        std::string label = "[" + std::to_string(i + 1) + "] " +
                            (e.isDefault ? "* " : "  ") +
                            e.description + "  [" + e.entryKind + "]";
        SendMessageW(hEnt, CB_ADDSTRING, 0, (LPARAM)Utf8ToW(label).c_str());
        SendMessageW(hObj, CB_ADDSTRING, 0, (LPARAM)Utf8ToW(e.guid).c_str());
        if (!selectGuid.empty() && e.guid == selectGuid) wantIdx = (int)i;
        rpt += "  " + label + "\r\n      GUID: " + e.guid + "  |  Device: " + e.deviceDesc + "\r\n";
    }
    if (!g_app.bcdEntries.empty()) {
        SendMessageW(hEnt, CB_SETCURSEL, wantIdx, 0);
        SyncBcdFlagsFromSelection(hwnd);
    } else {
        SendMessageW(hEnt, CB_ADDSTRING, 0, (LPARAM)L"(Store has no OS entries — use '+ Add Entry' below)");
        SendMessageW(hEnt, CB_SETCURSEL, 0, 0);
    }
    SetDlgItemTextW(hwnd, IDC_BCD_EDIT_TIMEOUT, Utf8ToW(std::to_string(timeoutSec)).c_str());
    if (logSummary) SetLogTextW(hwnd, Utf8ToW(rpt));
    return true;
}

static void SwitchToTab(HWND hwnd, int tabIdx) {
    if (tabIdx < 0 || tabIdx > 4) return;
    g_app.activeTab = tabIdx;
    for (int t = 0; t < 5; ++t) {
        int show = (t == tabIdx) ? SW_SHOW : SW_HIDE;
        for (HWND h : g_app.tabCtrls[t]) ShowWindow(h, show);
        InvalidateRect(GetDlgItem(hwnd, IDC_TAB_0 + t), NULL, TRUE);
    }
    SetDlgItemTextW(hwnd, IDC_STATUS_LABEL, kTabs[tabIdx].tipBanner);
    InvalidateRect(hwnd, NULL, TRUE);
}

// ============================================================================
// GDI+ Helpers for Rounded Rectangles, Traffic Lights, and Modern Colored Buttons
// ============================================================================
static void AddRoundedRectPath(Gdiplus::GraphicsPath& path, Gdiplus::RectF r, float rad) {
    float d = rad * 2.0f;
    path.AddArc(r.X, r.Y, d, d, 180.0f, 90.0f);
    path.AddArc(r.X + r.Width - d, r.Y, d, d, 270.0f, 90.0f);
    path.AddArc(r.X + r.Width - d, r.Y + r.Height - d, d, d, 0.0f, 90.0f);
    path.AddArc(r.X, r.Y + r.Height - d, d, d, 90.0f, 90.0f);
    path.CloseFigure();
}

static void DrawCard(Gdiplus::Graphics& g, float x, float y, float w, float h, COLORREF accent, const wchar_t* title) {
    Gdiplus::RectF rc(x, y, w, h);
    Gdiplus::GraphicsPath p;
    AddRoundedRectPath(p, rc, 8.0f);
    Gdiplus::SolidBrush whiteBr(Gdiplus::Color(255, 255, 255, 255));
    Gdiplus::Pen borderPen(Gdiplus::Color(255, 216, 224, 236), 1.0f);
    g.FillPath(&whiteBr, &p);
    g.DrawPath(&borderPen, &p);

    // Colored top accent bar inside card
    Gdiplus::SolidBrush accBr(Gdiplus::Color(255, GetRValue(accent), GetGValue(accent), GetBValue(accent)));
    g.FillRectangle(&accBr, x + 1.0f, y + 1.0f, w - 2.0f, 4.0f);

    if (title && *title) {
        Gdiplus::FontFamily ff(L"Segoe UI");
        Gdiplus::Font f(&ff, 12.5f, Gdiplus::FontStyleBold, Gdiplus::UnitPixel);
        Gdiplus::SolidBrush txtBr(Gdiplus::Color(255, GetRValue(accent), GetGValue(accent), GetBValue(accent)));
        g.DrawString(title, -1, &f, Gdiplus::PointF(x + 14.0f, y + 10.0f), &txtBr);
    }
}

static void DrawTrafficDot(Gdiplus::Graphics& g, float cx, float cy, int state) {
    // 2=Emerald Ready, 1=Amber Warning, 0=Red Missing
    Gdiplus::Color fill = (state == 2) ? Gdiplus::Color(255, 16, 185, 129)
                        : (state == 1) ? Gdiplus::Color(255, 245, 158, 11)
                                       : Gdiplus::Color(255, 239, 68, 68);
    Gdiplus::Color ring = (state == 2) ? Gdiplus::Color(90, 16, 185, 129)
                        : (state == 1) ? Gdiplus::Color(90, 245, 158, 11)
                                       : Gdiplus::Color(90, 239, 68, 68);
    Gdiplus::SolidBrush rb(ring);
    Gdiplus::SolidBrush fb(fill);
    g.FillEllipse(&rb, cx - 7.5f, cy - 7.5f, 15.0f, 15.0f);
    g.FillEllipse(&fb, cx - 5.0f, cy - 5.0f, 10.0f, 10.0f);
}

static void PaintOwnerDrawButton(const DRAWITEMSTRUCT* dis) {
    int id = (int)dis->CtlID;
    HDC hdc = dis->hDC;
    RECT rc = dis->rcItem;
    Gdiplus::Graphics g(hdc);
    g.SetSmoothingMode(Gdiplus::SmoothingModeAntiAlias);
    g.SetTextRenderingHint(Gdiplus::TextRenderingHintClearTypeGridFit);

    bool pressed  = (dis->itemState & ODS_SELECTED) != 0;
    bool disabled = (dis->itemState & ODS_DISABLED) != 0;

    // Top Studio Navigation Tab buttons
    if (id >= IDC_TAB_0 && id <= IDC_TAB_4) {
        int idx = id - IDC_TAB_0;
        bool active = (idx == g_app.activeTab);
        COLORREF acc = kTabs[idx].accent;
        COLORREF bg  = active ? RGB(255, 255, 255) : (pressed ? kTabs[idx].tintBg : RGB(236, 241, 248));

        Gdiplus::SolidBrush bgBr(Gdiplus::Color(255, GetRValue(bg), GetGValue(bg), GetBValue(bg)));
        g.FillRectangle(&bgBr, (int)rc.left, (int)rc.top, (int)(rc.right - rc.left), (int)(rc.bottom - rc.top));

        // Bottom divider or active colored indicator bar
        if (active) {
            Gdiplus::SolidBrush accBr(Gdiplus::Color(255, GetRValue(acc), GetGValue(acc), GetBValue(acc)));
            g.FillRectangle(&accBr, (int)rc.left, (int)(rc.bottom - 4), (int)(rc.right - rc.left), 4);
            // Small colored dot left of title
            g.FillEllipse(&accBr, (float)rc.left + 14.0f, (float)(rc.top + (rc.bottom - rc.top) / 2 - 4), 8.0f, 8.0f);
        } else {
            Gdiplus::SolidBrush divBr(Gdiplus::Color(255, 214, 222, 234));
            g.FillRectangle(&divBr, (int)rc.left, (int)(rc.bottom - 1), (int)(rc.right - rc.left), 1);
            Gdiplus::SolidBrush dotBr(Gdiplus::Color(160, GetRValue(acc), GetGValue(acc), GetBValue(acc)));
            g.FillEllipse(&dotBr, (float)rc.left + 14.0f, (float)(rc.top + (rc.bottom - rc.top) / 2 - 3), 6.0f, 6.0f);
        }

        wchar_t txt[128] = {};
        GetWindowTextW(dis->hwndItem, txt, _countof(txt));
        // Strip && -> & for GDI+ DrawString
        std::wstring cleanTxt;
        for (size_t i = 0; txt[i]; ++i) {
            if (txt[i] == L'&' && txt[i + 1] == L'&') { cleanTxt.push_back(L'&'); ++i; }
            else cleanTxt.push_back(txt[i]);
        }
        Gdiplus::FontFamily ff(L"Segoe UI");
        Gdiplus::Font f(&ff, 13.0f, active ? Gdiplus::FontStyleBold : Gdiplus::FontStyleRegular, Gdiplus::UnitPixel);
        Gdiplus::Color tc = active ? Gdiplus::Color(255, GetRValue(acc), GetGValue(acc), GetBValue(acc))
                                   : Gdiplus::Color(255, 51, 65, 85);
        Gdiplus::SolidBrush tb(tc);
        Gdiplus::StringFormat sf;
        sf.SetAlignment(Gdiplus::StringAlignmentCenter);
        sf.SetLineAlignment(Gdiplus::StringAlignmentCenter);
        Gdiplus::RectF tr((float)rc.left + 16.0f, (float)rc.top, (float)(rc.right - rc.left - 18), (float)(rc.bottom - rc.top - 2));
        g.DrawString(cleanTxt.c_str(), -1, &f, tr, &sf, &tb);
        return;
    }

    // Rounded Colored Action Buttons
    BtnTheme th = BtnTheme::Slate;
    auto it = g_app.btnThemes.find(id);
    if (it != g_app.btnThemes.end()) th = it->second;

    COLORREF cFill = RGB(241, 245, 249), cBorder = RGB(203, 213, 225), cText = RGB(30, 41, 59);
    if (th == BtnTheme::SkyBlue) { cFill = RGB(2, 132, 199);   cBorder = RGB(3, 105, 161);   cText = RGB(255, 255, 255); }
    if (th == BtnTheme::Emerald) { cFill = RGB(5, 150, 105);   cBorder = RGB(4, 120, 87);    cText = RGB(255, 255, 255); }
    if (th == BtnTheme::Violet)  { cFill = RGB(124, 58, 237);  cBorder = RGB(109, 40, 217);  cText = RGB(255, 255, 255); }
    if (th == BtnTheme::Amber)   { cFill = RGB(217, 119, 6);   cBorder = RGB(180, 83, 9);    cText = RGB(255, 255, 255); }
    if (th == BtnTheme::Rose)    { cFill = RGB(225, 29, 72);   cBorder = RGB(190, 18, 60);   cText = RGB(255, 255, 255); }

    if (disabled) {
        cFill = RGB(203, 213, 225); cBorder = RGB(148, 163, 184); cText = RGB(100, 116, 139);
    } else if (pressed) {
        cFill = RGB(std::max(0, (int)GetRValue(cFill) - 22),
                    std::max(0, (int)GetGValue(cFill) - 22),
                    std::max(0, (int)GetBValue(cFill) - 22));
    }

    // Match corner background to parent surface (cool slate outside cards, white inside cards)
    bool onCanvas = (id == IDC_BTN_RUN || id == IDC_BTN_AUDIT || id == IDC_BTN_WHY255 ||
                     id == IDC_WN_BTN_RUN || id == IDC_WN_BTN_BOOTONLY ||
                     id == IDC_WN_BTN_PREVIEW_XML || id == IDC_WN_BTN_CHECK_READY ||
                     id == IDC_BTN_CLEAR_LOG);
    Gdiplus::SolidBrush clearBr(onCanvas ? Gdiplus::Color(255, 238, 242, 247) : Gdiplus::Color(255, 255, 255, 255));
    g.FillRectangle(&clearBr, (int)rc.left, (int)rc.top, (int)(rc.right - rc.left), (int)(rc.bottom - rc.top));

    Gdiplus::RectF rf((float)rc.left + 0.5f, (float)rc.top + 0.5f,
                      (float)(rc.right - rc.left) - 1.5f, (float)(rc.bottom - rc.top) - 1.5f);
    Gdiplus::GraphicsPath path;
    AddRoundedRectPath(path, rf, 6.0f);
    Gdiplus::SolidBrush fb(Gdiplus::Color(255, GetRValue(cFill), GetGValue(cFill), GetBValue(cFill)));
    Gdiplus::Pen bp(Gdiplus::Color(255, GetRValue(cBorder), GetGValue(cBorder), GetBValue(cBorder)), 1.0f);
    g.FillPath(&fb, &path);
    g.DrawPath(&bp, &path);

    wchar_t txt[128] = {};
    GetWindowTextW(dis->hwndItem, txt, _countof(txt));
    std::wstring cleanTxt;
    for (size_t i = 0; txt[i]; ++i) {
        if (txt[i] == L'&' && txt[i + 1] == L'&') { cleanTxt.push_back(L'&'); ++i; }
        else cleanTxt.push_back(txt[i]);
    }
    Gdiplus::FontFamily ff(L"Segoe UI");
    bool bold = (th != BtnTheme::Slate);
    Gdiplus::Font f(&ff, 12.5f, bold ? Gdiplus::FontStyleBold : Gdiplus::FontStyleRegular, Gdiplus::UnitPixel);
    Gdiplus::SolidBrush tb(Gdiplus::Color(255, GetRValue(cText), GetGValue(cText), GetBValue(cText)));
    Gdiplus::StringFormat sf;
    sf.SetAlignment(Gdiplus::StringAlignmentCenter);
    sf.SetLineAlignment(Gdiplus::StringAlignmentCenter);
    g.DrawString(cleanTxt.c_str(), -1, &f, rf, &sf, &tb);
}

// ============================================================================
// Browse Helpers & Async Worker Threads
// ============================================================================
static std::wstring BrowseOpenFileW(HWND hwnd, const wchar_t* filter, const wchar_t* title) {
    wchar_t file[MAX_PATH] = {};
    OPENFILENAMEW ofn = {};
    ofn.lStructSize = sizeof(ofn);
    ofn.hwndOwner   = hwnd;
    ofn.lpstrFilter = filter;
    ofn.lpstrFile   = file;
    ofn.nMaxFile    = MAX_PATH;
    ofn.lpstrTitle  = title;
    ofn.Flags       = OFN_FILEMUSTEXIST | OFN_PATHMUSTEXIST;
    return GetOpenFileNameW(&ofn) ? std::wstring(file) : L"";
}

static std::wstring BrowseSaveFileW(HWND hwnd, const wchar_t* filter, const wchar_t* defName, const wchar_t* defExt) {
    wchar_t file[MAX_PATH] = {};
    if (defName) wcscpy_s(file, defName);
    OPENFILENAMEW ofn = {};
    ofn.lStructSize = sizeof(ofn);
    ofn.hwndOwner   = hwnd;
    ofn.lpstrFilter = filter;
    ofn.lpstrFile   = file;
    ofn.nMaxFile    = MAX_PATH;
    ofn.lpstrDefExt = defExt;
    ofn.Flags       = OFN_OVERWRITEPROMPT;
    return GetSaveFileNameW(&ofn) ? std::wstring(file) : L"";
}

static std::wstring BrowseFolderW(HWND hwnd, const wchar_t* title) {
    BROWSEINFOW bi = {};
    bi.hwndOwner = hwnd;
    bi.lpszTitle = title;
    bi.ulFlags   = BIF_RETURNONLYFSDIRS | BIF_NEWDIALOGSTYLE;
    PIDLIST_ABSOLUTE pidl = SHBrowseForFolderW(&bi);
    if (!pidl) return L"";
    wchar_t path[MAX_PATH] = {};
    bool ok = SHGetPathFromIDListW(pidl, path) != FALSE;
    CoTaskMemFree(pidl);
    return ok ? std::wstring(path) : L"";
}

// Background generic task runner so GUI never freezes during WIM/VHD/BCD/DiskPart work
struct BgTaskParam {
    HWND hwnd;
    std::function<std::pair<bool, std::string>(winpe::LogCallback, winpe::ProgressCallback)> work;
};

static DWORD WINAPI BgWorkerThread(LPVOID lp) {
    BgTaskParam* p = (BgTaskParam*)lp;
    HWND hwnd = p->hwnd;
    auto work = std::move(p->work);
    delete p;

    auto onLog = [hwnd](const std::string& line) {
        PostMessageW(hwnd, WM_APP_LOG, 0, (LPARAM)new std::wstring(Utf8ToW(line)));
    };
    auto onProg = [hwnd](int pct, const std::string& stage) {
        PostMessageW(hwnd, WM_APP_PROGRESS, (WPARAM)pct, (LPARAM)new std::wstring(Utf8ToW(stage)));
    };

    auto res = work(onLog, onProg);
    PostMessageW(hwnd, WM_APP_DONE, res.first ? 1 : 0, (LPARAM)new std::wstring(Utf8ToW(res.second)));
    return 0;
}

static void LaunchBgTask(HWND hwnd, const wchar_t* startBanner,
                         std::function<std::pair<bool, std::string>(winpe::LogCallback, winpe::ProgressCallback)> fn) {
    if (g_app.busy) {
        MessageBoxW(hwnd, L"An operation is already running. Please wait for it to finish.", WPP_APP_TITLE, MB_OK | MB_ICONINFORMATION);
        return;
    }
    g_app.busy = true;
    SetLogTextW(hwnd, std::wstring(startBanner) + L"\r\n");
    SendDlgItemMessageW(hwnd, IDC_PROGRESS, PBM_SETPOS, 5, 0);
    auto* param = new BgTaskParam{ hwnd, std::move(fn) };
    HANDLE h = CreateThread(NULL, 0, BgWorkerThread, param, 0, NULL);
    if (h) CloseHandle(h);
}

// ============================================================================
// Tab 0 & Tab 1 Option Readers + WIM Edition Auto-Loader
// ============================================================================
static winpe::PatchOptions ReadWinPeOptions(HWND hwnd) {
    winpe::PatchOptions o;
    o.sourcePath = GetCtrlTextUtf8(hwnd, IDC_EDIT_SRC);
    o.targetPath = ExtractCleanDrive(GetCtrlTextUtf8(hwnd, IDC_COMBO_TARGET));
    o.espDrive   = GetCtrlTextUtf8(hwnd, IDC_EDIT_ESP);
    if (_stricmp(o.espDrive.c_str(), "Auto") == 0) o.espDrive.clear();

    int m = (int)SendDlgItemMessageW(hwnd, IDC_COMBO_MODE, CB_GETCURSEL, 0, 0);
    o.targetMode = (m == 1) ? winpe::InstallTargetMode::PatchExistingDir
                 : (m == 2) ? winpe::InstallTargetMode::CreateBootVhd
                            : winpe::InstallTargetMode::ApplyToPartition;
    o.wimIndex  = std::max(1, atoi(GetCtrlTextUtf8(hwnd, IDC_EDIT_INDEX).c_str()));
    o.vhdSizeMb = std::max(1024, atoi(GetCtrlTextUtf8(hwnd, IDC_EDIT_VHDSZ).c_str()));
    o.disableFbwf          = IsChecked(hwnd, IDC_CHK_FBWF);
    o.installPersistSvc    = IsChecked(hwnd, IDC_CHK_PERSISTSVC);
    o.enforceBootStorage   = IsChecked(hwnd, IDC_CHK_STORAGE);
    o.configureFlatBcd     = IsChecked(hwnd, IDC_CHK_BCD);
    o.mapXDriveCompat      = IsChecked(hwnd, IDC_CHK_XMAP);
    o.disablePagefile      = IsChecked(hwnd, IDC_CHK_NOPAGEFILE);
    o.copyCompanionFolders = IsChecked(hwnd, IDC_CHK_COMPANIONS);
    o.enableCompactOs      = IsChecked(hwnd, IDC_CHK_COMPACT);
    return o;
}

static winpe::winnt::WinNtSetupOptions ReadWinNtOptions(HWND hwnd) {
    winpe::winnt::WinNtSetupOptions o;
    o.sourceWim    = GetCtrlTextUtf8(hwnd, IDC_WN_EDIT_SRC);
    int edSel      = (int)SendDlgItemMessageW(hwnd, IDC_WN_COMBO_EDITION, CB_GETCURSEL, 0, 0);
    o.imageIndex   = (edSel >= 0) ? (edSel + 1) : 1;
    o.bootDrive    = ExtractCleanDrive(GetCtrlTextUtf8(hwnd, IDC_WN_COMBO_BOOT));
    o.installDrive = ExtractCleanDrive(GetCtrlTextUtf8(hwnd, IDC_WN_COMBO_INSTALL));
    o.installToVhd = IsChecked(hwnd, IDC_WN_CHK_VHD);
    o.bootOnly     = IsChecked(hwnd, IDC_WN_CHK_BOOTONLY);
    o.vhdSizeMb    = std::max(8192, atoi(GetCtrlTextUtf8(hwnd, IDC_WN_EDIT_VHDSZ).c_str()));
    int cmpSel     = (int)SendDlgItemMessageW(hwnd, IDC_WN_COMBO_COMPACT, CB_GETCURSEL, 0, 0);
    o.compactMode  = (winpe::winnt::CompactMode)std::max(0, std::min(4, cmpSel));
    int fwSel      = (int)SendDlgItemMessageW(hwnd, IDC_WN_COMBO_FW, CB_GETCURSEL, 0, 0);
    o.firmwareMode = (fwSel == 1) ? "UEFI" : (fwSel == 2 ? "BIOS" : "ALL");
    o.bypassWin11HwChecks = IsChecked(hwnd, IDC_WN_CHK_BYPASS_HW);
    o.bypassMsaNro        = IsChecked(hwnd, IDC_WN_CHK_BYPASS_MSA);
    o.disableBitLocker    = IsChecked(hwnd, IDC_WN_CHK_NOBITLOCKER);
    o.classicContextMenu  = IsChecked(hwnd, IDC_WN_CHK_CLASSICMENU);
    o.showFileExtensions  = IsChecked(hwnd, IDC_WN_CHK_SHOWEXT);
    o.disableTelemetry    = IsChecked(hwnd, IDC_WN_CHK_NOTELEM);
    o.disableHibernation  = IsChecked(hwnd, IDC_WN_CHK_NOHIBER);
    o.useUnattend         = IsChecked(hwnd, IDC_WN_CHK_UNATTEND);
    o.localUsername       = GetCtrlTextUtf8(hwnd, IDC_WN_EDIT_USER);
    o.computerName        = GetCtrlTextUtf8(hwnd, IDC_WN_EDIT_PCNAME);
    o.customUnattendPath  = GetCtrlTextUtf8(hwnd, IDC_WN_EDIT_XML);
    o.driversDir          = GetCtrlTextUtf8(hwnd, IDC_WN_EDIT_DRV);
    o.oemDir              = GetCtrlTextUtf8(hwnd, IDC_WN_EDIT_OEM);
    return o;
}

static void LoadWinNtEditions(HWND hwnd, const std::string& wimPath) {
    HWND hEd = GetDlgItem(hwnd, IDC_WN_COMBO_EDITION);
    SendMessageW(hEd, CB_RESETCONTENT, 0, 0);
    g_app.wnWim = winpe::ParseWimFile(wimPath.c_str());
    if (g_app.wnWim.valid && !g_app.wnWim.images.empty()) {
        for (const auto& img : g_app.wnWim.images) {
            std::string label = "[" + std::to_string(img.index) + "] " +
                                (img.name.empty() ? "Windows Image" : img.name);
            if (!img.arch.empty()) label += " (" + img.arch + ")";
            SendMessageW(hEd, CB_ADDSTRING, 0, (LPARAM)Utf8ToW(label).c_str());
        }
        SendMessageW(hEd, CB_SETCURSEL, 0, 0);
        SetLogTextW(hwnd, Utf8ToW("Loaded " + std::to_string(g_app.wnWim.images.size()) +
                                  " Windows edition(s) from " + wimPath + " (" + g_app.wnWim.compressionName + ").\r\n"
                                  "Select your desired edition, check the green readiness dots, and click 'Setup Windows OS'."));
    } else {
        SendMessageW(hEd, CB_ADDSTRING, 0, (LPARAM)L"[1] Auto-Detect Edition");
        SendMessageW(hEd, CB_SETCURSEL, 0, 0);
    }
    UpdateReadinessLights(hwnd);
}

static void DoAnalyzeWinPe(HWND hwnd) {
    std::string src = GetCtrlTextUtf8(hwnd, IDC_EDIT_SRC);
    int idx = std::max(1, atoi(GetCtrlTextUtf8(hwnd, IDC_EDIT_INDEX).c_str()));
    if (src.empty()) {
        SetLogTextW(hwnd, Utf8ToW(winpe::BuildSmallSizeExplanation(nullptr, nullptr)));
        return;
    }
    g_app.loadedWim = winpe::ParseWimFile(src.c_str());
    g_app.loadedProfile = winpe::InspectWinPeTargetOrSource(src, idx);
    if (!g_app.loadedWim.valid) {
        SetLogTextW(hwnd, Utf8ToW("Note: " + g_app.loadedWim.error + "\r\n\r\n" +
                                  winpe::BuildSmallSizeExplanation(nullptr, nullptr)));
    } else {
        SetLogTextW(hwnd, Utf8ToW(winpe::BuildSmallSizeExplanation(&g_app.loadedWim, &g_app.loadedProfile)));
        std::string st = "Detected: " + g_app.loadedProfile.osLabel + " [" + g_app.loadedProfile.archLabel +
                         "]  |  " + g_app.loadedProfile.distroLabel;
        SetDlgItemTextW(hwnd, IDC_STATUS_LABEL, Utf8ToW(st).c_str());
        if (!g_app.loadedProfile.supportsCompactOs)
            SendDlgItemMessageW(hwnd, IDC_CHK_COMPACT, BM_SETCHECK, BST_UNCHECKED, 0);
    }
    UpdateReadinessLights(hwnd);
}

// ============================================================================
// Create All 5 Colorful Studio Tabs + Tooltips on Every Control
// ============================================================================
static void CreateStudioControls(HWND hwnd, HINSTANCE hInst) {
    wchar_t segoePath[MAX_PATH] = {};
    GetWindowsDirectoryW(segoePath, _countof(segoePath));
    wcscat_s(segoePath, L"\\Fonts\\segoeui.ttf");
    const wchar_t* uiFace = (GetFileAttributesW(segoePath) != INVALID_FILE_ATTRIBUTES) ? L"Segoe UI" : L"Tahoma";

    g_app.hFont      = CreateFontW(-13, 0, 0, 0, FW_NORMAL, FALSE, FALSE, FALSE, DEFAULT_CHARSET, 0, 0, CLEARTYPE_QUALITY, 0, uiFace);
    g_app.hFontBold  = CreateFontW(-13, 0, 0, 0, FW_BOLD,   FALSE, FALSE, FALSE, DEFAULT_CHARSET, 0, 0, CLEARTYPE_QUALITY, 0, uiFace);
    g_app.hFontTitle = CreateFontW(-20, 0, 0, 0, FW_BOLD,   FALSE, FALSE, FALSE, DEFAULT_CHARSET, 0, 0, CLEARTYPE_QUALITY, 0, uiFace);
    g_app.hFontSub   = CreateFontW(-12, 0, 0, 0, FW_NORMAL, FALSE, FALSE, FALSE, DEFAULT_CHARSET, 0, 0, CLEARTYPE_QUALITY, 0, uiFace);
    g_app.hFontCard  = CreateFontW(-13, 0, 0, 0, FW_BOLD,   FALSE, FALSE, FALSE, DEFAULT_CHARSET, 0, 0, CLEARTYPE_QUALITY, 0, uiFace);
    g_app.hFontMono  = CreateFontW(-13, 0, 0, 0, FW_NORMAL, FALSE, FALSE, FALSE, DEFAULT_CHARSET, 0, 0, CLEARTYPE_QUALITY, FIXED_PITCH, L"Consolas");
    g_app.hBgBrush   = CreateSolidBrush(RGB(238, 242, 247));
    g_app.hCardBrush = CreateSolidBrush(RGB(255, 255, 255));
    g_app.hTermBrush = CreateSolidBrush(RGB(15, 23, 42));

    // Create rich multi-line tooltip control for beginners!
    g_app.hTooltip = CreateWindowExW(WS_EX_TOPMOST, TOOLTIPS_CLASSW, NULL,
                                     WS_POPUP | TTS_ALWAYSTIP | TTS_NOPREFIX,
                                     CW_USEDEFAULT, CW_USEDEFAULT, CW_USEDEFAULT, CW_USEDEFAULT,
                                     hwnd, NULL, hInst, NULL);
    if (g_app.hTooltip) {
        SendMessageW(g_app.hTooltip, TTM_SETMAXTIPWIDTH, 0, 380);
        SendMessageW(g_app.hTooltip, TTM_SETDELAYTIME, TTDT_AUTOPOP, 18000);
        SendMessageW(g_app.hTooltip, TTM_SETDELAYTIME, TTDT_INITIAL, 300);
        SendMessageW(g_app.hTooltip, TTM_SETTITLEW, TTI_INFO, (LPARAM)L"Beginner Tip");
    }

    auto mk = [&](int tab, const wchar_t* cls, const wchar_t* txt, DWORD style, DWORD exStyle,
                  int x, int y, int w, int h, int id, const wchar_t* tip = NULL, HFONT f = NULL) -> HWND {
        HWND c = CreateWindowExW(exStyle, cls, txt, WS_CHILD | WS_VISIBLE | style,
                                 x, y, w, h, hwnd, (HMENU)(INT_PTR)id, hInst, NULL);
        SendMessageW(c, WM_SETFONT, (WPARAM)(f ? f : g_app.hFont), TRUE);
        if (tab >= 0 && tab < 5) g_app.tabCtrls[tab].push_back(c);
        if (tip) AddTooltip(c, tip);
        return c;
    };

    auto mkBtn = [&](int tab, const wchar_t* txt, int x, int y, int w, int h, int id, BtnTheme th, const wchar_t* tip) -> HWND {
        g_app.btnThemes[id] = th;
        return mk(tab, L"BUTTON", txt, BS_OWNERDRAW | WS_TABSTOP, 0, x, y, w, h, id, tip);
    };

    auto mkChk = [&](int tab, const wchar_t* txt, int x, int y, int w, int h, int id, bool checked, const wchar_t* tip) -> HWND {
        HWND c = mk(tab, L"BUTTON", txt, BS_AUTOCHECKBOX | WS_TABSTOP, 0, x, y, w, h, id, tip);
        SendMessageW(c, BM_SETCHECK, checked ? BST_CHECKED : BST_UNCHECKED, 0);
        return c;
    };

    // --- Top 5 Colorful Studio Navigation Tabs (y = 68 .. 110) ---
    int tabW = kWinW / 5;
    for (int t = 0; t < 5; ++t) {
        mk(-1, L"BUTTON", kTabs[t].title, BS_OWNERDRAW | WS_TABSTOP, 0,
           t * tabW, 68, (t == 4) ? (kWinW - 4 * tabW) : tabW, 42, IDC_TAB_0 + t, kTabs[t].tooltip);
    }

    // =========================================================================
    // TAB 0: WinPE Persistent Disk Installer (y = 124 .. 460)
    // =========================================================================
    mk(0, L"STATIC", L"Source WIM / ESD:", 0, 0, 50, 158, 114, 22, 0);
    mk(0, L"EDIT", L"", ES_AUTOHSCROLL | WS_TABSTOP, WS_EX_CLIENTEDGE, 166, 154, 574, 26, IDC_EDIT_SRC,
       L"Pick your WinPE boot.wim (e.g. HBCD_PE\\sources\\boot.wim, SSTR\\strelec10x64Eng.wim, W8PE\\64.wim, or ADK winpe.wim).");
    mkBtn(0, L"Browse...",   748, 154, 108, 26, IDC_BTN_BROWSE_SRC, BtnTheme::Slate,
          L"Browse your PC or mounted ISO for a WinPE .wim or .esd file.");
    mkBtn(0, L"Analyze WIM", 864, 154, 122, 26, IDC_BTN_ANALYZE,    BtnTheme::Violet,
          L"Inspect the WIM header to auto-detect Windows 7-11 version, x64/x86 architecture, and distro (HBCD, Strelec, Xemom1).");

    mk(0, L"STATIC", L"Install Mode:", 0, 0, 50, 196, 114, 22, 0);
    HWND hMode = mk(0, L"COMBOBOX", L"", CBS_DROPDOWNLIST | WS_TABSTOP, 0, 166, 192, 294, 150, IDC_COMBO_MODE,
                    L"Apply to Partition: installs to a real NTFS drive.\nPatch In-Place: upgrades an existing WinPE folder.\nCreate VHDX: builds a portable virtual hard disk.");
    SendMessageW(hMode, CB_ADDSTRING, 0, (LPARAM)L"Apply WIM to NTFS Partition (Flat Boot)");
    SendMessageW(hMode, CB_ADDSTRING, 0, (LPARAM)L"Patch Existing WinPE Partition In-Place");
    SendMessageW(hMode, CB_ADDSTRING, 0, (LPARAM)L"Create Bootable VHDX Virtual Disk");
    SendMessageW(hMode, CB_SETCURSEL, 0, 0);

    mk(0, L"STATIC", L"Index:", 0, 0, 474, 196, 44, 22, 0);
    mk(0, L"EDIT", L"1", ES_NUMBER | WS_TABSTOP, WS_EX_CLIENTEDGE, 520, 192, 46, 26, IDC_EDIT_INDEX,
       L"Image index inside the WIM file (almost always 1 for boot.wim).");

    mk(0, L"STATIC", L"VHD (MB):", 0, 0, 578, 196, 66, 22, 0);
    mk(0, L"EDIT", L"2048", ES_NUMBER | WS_TABSTOP, WS_EX_CLIENTEDGE, 646, 192, 68, 26, IDC_EDIT_VHDSZ,
       L"Virtual disk size in MB when using 'Create Bootable VHDX' mode (2048 MB = 2 GB, use 9216 MB for HBCD_PE).");

    mk(0, L"STATIC", L"ESP Drive:", 0, 0, 728, 196, 70, 22, 0);
    mk(0, L"EDIT", L"Auto", ES_AUTOHSCROLL | WS_TABSTOP, WS_EX_CLIENTEDGE, 800, 192, 186, 26, IDC_EDIT_ESP,
       L"EFI System Partition drive letter (e.g. S: or W:). Leave 'Auto' to use the target drive or VHDX ESP automatically.");

    mk(0, L"STATIC", L"Target Disk/Path:", 0, 0, 50, 234, 114, 22, 0);
    mk(0, L"COMBOBOX", L"", CBS_DROPDOWN | CBS_AUTOHSCROLL | WS_TABSTOP, 0, 166, 230, 574, 200, IDC_COMBO_TARGET,
       L"Pick an empty NTFS partition (e.g. E:\\) or type a .vhdx path. All WinPE files & persistent changes will live here.");
    mkBtn(0, L"Browse...", 748, 230, 108, 26, IDC_BTN_BROWSE_TGT,  BtnTheme::Slate, L"Pick a target folder or VHDX save path.");
    mkBtn(0, L"Refresh",   864, 230, 122, 26, IDC_BTN_REFRESH_DRV, BtnTheme::Slate, L"Rescan attached USB drives and NTFS partitions.");

    mkChk(0, L"Disable FBWF Write Filter (direct permanent NTFS disk writes)",    36, 312, 460, 22, IDC_CHK_FBWF,       true,
          L"Recommended! Turns off WinPE's RAM write filter so every file you create or edit is saved permanently on disk.");
    mkChk(0, L"Install WinPEPersistSvc x64/x86 (auto-saves SOFTWARE/SYSTEM/HKCU)",512, 312, 474, 22, IDC_CHK_PERSISTSVC, true,
          L"Recommended! Embeds our lightweight daemon that safely commits volatile WinPE registry hives back to disk every 60s and at reboot.");
    mkChk(0, L"Guarantee Win7-11 Storage Drivers (msahci / storahci / NVMe)",     36, 338, 460, 22, IDC_CHK_STORAGE,    true,
          L"Recommended! Forces 27 AHCI, NVMe, IDE, USB, and VM disk drivers to Start=0 so Windows never hits INACCESSIBLE_BOOT_DEVICE.");
    mkChk(0, L"Configure Flat-Boot UEFI + BIOS BCD (native C++ bcdboot/bcdedit)", 512, 338, 474, 22, IDC_CHK_BCD,        true,
          L"Recommended! Installs UEFI & BIOS boot files directly using our built-in C++ bcdboot (no external bcdboot.exe needed).");
    mkChk(0, L"Runtime X:\\ && Y:\\ Drive Mapping (HBCD / Strelec / Xemom1)",     36, 364, 460, 22, IDC_CHK_XMAP,       true,
          L"Automatically maps Y:\\ (and X:\\ if needed) at boot so Start Menu shortcuts for HBCD, Strelec, and Xemom1 PeSoft tools work without a USB.");
    mkChk(0, L"Disable pagefile.sys creation (saves ~180 MB on small disks)",     512, 364, 474, 22, IDC_CHK_NOPAGEFILE, true,
          L"Prevents Windows PE from creating a large pagefile.sys on small USB sticks or VHDXs.");
    mkChk(0, L"Copy ISO Companion Folders (Programs, HBCD_PE, PeSoft, MInst)",    36, 390, 460, 22, IDC_CHK_COMPANIONS, true,
          L"Automatically copies external portable app folders next to boot.wim onto your target disk for standalone boot.");
    mkChk(0, L"NTFS CompactOS LZX Compression (Win10/11 only, ~35% smaller)",     512, 390, 474, 22, IDC_CHK_COMPACT,    false,
          L"Compresses applied files transparently using NTFS CompactOS. Automatically skipped on Windows 7/8/8.1.");

    mkBtn(0, L"Install && Patch WinPE to Disk", 16,  428, 250, 34, IDC_BTN_RUN,    BtnTheme::SkyBlue,
          L"Start full WinPE installation & persistence patching! Watch the live console below for progress.");
    mkBtn(0, L"Audit Target",                   278, 428, 136, 34, IDC_BTN_AUDIT,  BtnTheme::Emerald,
          L"Check an already-installed WinPE drive to verify FBWF is disabled, storage drivers are boot-start, and WinPEPersistSvc is installed.");
    mkBtn(0, L"Why 255 MB? Info",               426, 428, 154, 34, IDC_BTN_WHY255, BtnTheme::Violet,
          L"Read a beginner-friendly breakdown of how ultra-slim WinPE builds like Xemom1 (158-255 MB) shrink Windows from 20 GB.");

    // =========================================================================
    // TAB 1: WinNTSetup OS Deployer (y = 124 .. 460)
    // =========================================================================
    mk(1, L"STATIC", L"Windows WIM/ESD:", 0, 0, 50, 154, 118, 22, 0);
    mk(1, L"EDIT", L"", ES_AUTOHSCROLL | WS_TABSTOP, WS_EX_CLIENTEDGE, 170, 150, 412, 26, IDC_WN_EDIT_SRC,
       L"Pick sources\\install.wim or sources\\install.esd from any Windows 7, 8, 8.1, 10, or 11 ISO.");
    mkBtn(1, L"Browse...", 590, 150, 90, 26, IDC_WN_BTN_BROWSE_SRC, BtnTheme::Slate,
          L"Browse for a Windows install.wim or install.esd file. Editions will load automatically.");

    mk(1, L"STATIC", L"Edition:", 0, 0, 690, 154, 52, 22, 0);
    HWND hEd = mk(1, L"COMBOBOX", L"", CBS_DROPDOWNLIST | WS_TABSTOP, 0, 744, 150, 242, 180, IDC_WN_COMBO_EDITION,
                  L"Pick which Windows edition (Home, Pro, Enterprise, LTSC, etc.) to install from the WIM/ESD.");
    SendMessageW(hEd, CB_ADDSTRING, 0, (LPARAM)L"[1] Auto-Detect Edition");
    SendMessageW(hEd, CB_SETCURSEL, 0, 0);

    mk(1, L"STATIC", L"Boot Drive (ESP):", 0, 0, 50, 190, 118, 22, 0);
    mk(1, L"COMBOBOX", L"", CBS_DROPDOWN | CBS_AUTOHSCROLL | WS_TABSTOP, 0, 170, 186, 268, 180, IDC_WN_COMBO_BOOT,
       L"Partition where the bootloader (EFI\\Microsoft\\Boot\\BCD or bootmgr) will be installed. Usually a 100 MB FAT32 ESP or active partition.");

    mk(1, L"STATIC", L"Install Drive:", 0, 0, 456, 190, 86, 22, 0);
    mk(1, L"COMBOBOX", L"", CBS_DROPDOWN | CBS_AUTOHSCROLL | WS_TABSTOP, 0, 544, 186, 322, 180, IDC_WN_COMBO_INSTALL,
       L"Target NTFS partition where Windows (C:\\Windows) will be installed — or a .vhdx path if 'Install to VHDX' is checked.");
    mkBtn(1, L"Refresh", 874, 186, 112, 26, IDC_WN_BTN_REFRESH, BtnTheme::Slate,
          L"Refresh drive letters and re-check the Green/Amber/Red traffic-light readiness dots.");

    mk(1, L"STATIC", L"CompactOS:", 0, 0, 50, 226, 82, 22, 0);
    HWND hCmp = mk(1, L"COMBOBOX", L"", CBS_DROPDOWNLIST | WS_TABSTOP, 0, 134, 222, 152, 150, IDC_WN_COMBO_COMPACT,
                   L"WinNTSetup CompactOS saves 25%-40% disk space on Windows 10/11 SSDs with almost zero speed penalty.");
    SendMessageW(hCmp, CB_ADDSTRING, 0, (LPARAM)L"None (Standard)");
    SendMessageW(hCmp, CB_ADDSTRING, 0, (LPARAM)L"Compact:XPRESS4K");
    SendMessageW(hCmp, CB_ADDSTRING, 0, (LPARAM)L"Compact:XPRESS8K");
    SendMessageW(hCmp, CB_ADDSTRING, 0, (LPARAM)L"Compact:XPRESS16K");
    SendMessageW(hCmp, CB_ADDSTRING, 0, (LPARAM)L"Compact:LZX (Smallest)");
    SendMessageW(hCmp, CB_SETCURSEL, 0, 0);

    mk(1, L"STATIC", L"FW:", 0, 0, 294, 226, 26, 22, 0);
    HWND hWnFw = mk(1, L"COMBOBOX", L"", CBS_DROPDOWNLIST | WS_TABSTOP, 0, 322, 222, 108, 120, IDC_WN_COMBO_FW,
                    L"Choose UEFI + BIOS (ALL) for universal booting, UEFI only for modern GPT PCs, or BIOS for legacy MBR PCs.");
    SendMessageW(hWnFw, CB_ADDSTRING, 0, (LPARAM)L"UEFI + BIOS");
    SendMessageW(hWnFw, CB_ADDSTRING, 0, (LPARAM)L"UEFI Only");
    SendMessageW(hWnFw, CB_ADDSTRING, 0, (LPARAM)L"BIOS Only");
    SendMessageW(hWnFw, CB_SETCURSEL, 0, 0);

    mkChk(1, L"Install to VHDX", 440, 224, 120, 22, IDC_WN_CHK_VHD, false,
          L"WinNTSetup VHD Install: creates a bootable VHD/VHDX file natively and installs full Windows inside it without repartitioning!");
    mk(1, L"STATIC", L"MB:", 0, 0, 566, 226, 26, 22, 0);
    mk(1, L"EDIT", L"30720", ES_NUMBER | WS_TABSTOP, WS_EX_CLIENTEDGE, 594, 222, 66, 26, IDC_WN_EDIT_VHDSZ,
       L"Maximum size of the expandable VHDX in MB (30720 MB = 30 GB recommended for full Windows 10/11).");
    mkBtn(1, L"Save VHDX", 668, 222, 94, 26, IDC_WN_BTN_SAVEVHD, BtnTheme::Slate,
          L"Choose where to save the new Windows VHD/VHDX file.");
    mkChk(1, L"Boot Only (Skip WIM)", 774, 224, 212, 22, IDC_WN_CHK_BOOTONLY, false,
          L"Install or repair ONLY the UEFI/BIOS bootloader & BCD for an existing \\Windows partition — skips WIM extraction completely!");

    // Card 2: WinNTSetup Tweaks, Win11 Bypasses & Unattend
    mkChk(1, L"Bypass Win11 TPM 2.0 / Secure Boot / RAM / CPU Checks",   36, 304, 456, 22, IDC_WN_CHK_BYPASS_HW,   true,
          L"Beginner-friendly! Patches offline LabConfig registry keys so Windows 11 installs smoothly on older PCs or VMs without TPM 2.0.");
    mkChk(1, L"Bypass Microsoft Account Requirement (OOBE BypassNRO)",    36, 328, 456, 22, IDC_WN_CHK_BYPASS_MSA,  true,
          L"Allows creating a private offline Local Account during Windows 11 setup without requiring internet or a Microsoft Account.");
    mkChk(1, L"Disable Auto-BitLocker Device Encryption (Safe Default)",  36, 352, 456, 22, IDC_WN_CHK_NOBITLOCKER, true,
          L"Prevents Windows from silently encrypting your drive with BitLocker on first boot (prevents accidental recovery-key lockouts).");
    mkChk(1, L"Win11 Classic Right-Click Menu",                           36, 376, 226, 22, IDC_WN_CHK_CLASSICMENU, true,
          L"Restores the full classic Windows 10 right-click menu in Windows 11 Explorer (no more 'Show more options').");
    mkChk(1, L"Show File Extensions (.exe/.zip)",                        268, 376, 224, 22, IDC_WN_CHK_SHOWEXT,     true,
          L"Shows file extensions in File Explorer by default — helps beginners spot real file types safely.");
    mkChk(1, L"Disable Telemetry Policy",                                 36, 398, 210, 20, IDC_WN_CHK_NOTELEM,     false,
          L"Sets AllowTelemetry=0 in offline SOFTWARE policies.");
    mkChk(1, L"Disable Hibernation (saves GB)",                          268, 398, 232, 20, IDC_WN_CHK_NOHIBER,     false,
          L"Disables hiberfil.sys to reclaim several gigabytes of disk space on SSDs.");

    mkChk(1, L"Auto Unattend.xml (Skip OOBE)", 510, 304, 216, 22, IDC_WN_CHK_UNATTEND, true,
          L"Automatically generates a clean Windows\\Panther\\unattend.xml that skips EULA/MSA screens and creates your local Admin user!");
    mk(1, L"STATIC", L"User:", 0, 0, 732, 306, 36, 20, 0);
    mk(1, L"EDIT", L"Admin", ES_AUTOHSCROLL | WS_TABSTOP, WS_EX_CLIENTEDGE, 770, 302, 88, 24, IDC_WN_EDIT_USER,
       L"Local Administrator username created automatically on first boot.");
    mk(1, L"STATIC", L"PC:", 0, 0, 864, 306, 24, 20, 0);
    mk(1, L"EDIT", L"WIN-BOOTDECK", ES_AUTOHSCROLL | WS_TABSTOP, WS_EX_CLIENTEDGE, 890, 302, 96, 24, IDC_WN_EDIT_PCNAME,
       L"Computer hostname set during Windows setup.");

    mk(1, L"STATIC", L"Custom XML:", 0, 0, 510, 336, 86, 20, 0);
    mk(1, L"EDIT", L"", ES_AUTOHSCROLL | WS_TABSTOP, WS_EX_CLIENTEDGE, 598, 332, 294, 24, IDC_WN_EDIT_XML,
       L"Optional: pick your own custom unattend.xml file instead of using the built-in beginner generator.");
    mkBtn(1, L"Browse...", 898, 332, 88, 24, IDC_WN_BTN_BROWSE_XML, BtnTheme::Slate, L"Choose a custom unattend.xml file.");

    mk(1, L"STATIC", L"Drivers Dir:", 0, 0, 510, 364, 86, 20, 0);
    mk(1, L"EDIT", L"", ES_AUTOHSCROLL | WS_TABSTOP, WS_EX_CLIENTEDGE, 598, 360, 294, 24, IDC_WN_EDIT_DRV,
       L"Optional: folder containing extracted .inf drivers (Wi-Fi, NVMe, Chipset) to inject offline before first boot.");
    mkBtn(1, L"Browse...", 898, 360, 88, 24, IDC_WN_BTN_BROWSE_DRV, BtnTheme::Slate, L"Choose a folder of .inf drivers to integrate.");

    mk(1, L"STATIC", L"$OEM$ Dir:", 0, 0, 510, 392, 86, 20, 0);
    mk(1, L"EDIT", L"", ES_AUTOHSCROLL | WS_TABSTOP, WS_EX_CLIENTEDGE, 598, 388, 294, 24, IDC_WN_EDIT_OEM,
       L"Optional WinNTSetup $OEM$ folder: contents of $$ copy to \\Windows and $1 copy to the root of the install drive.");
    mkBtn(1, L"Browse...", 898, 388, 88, 24, IDC_WN_BTN_BROWSE_OEM, BtnTheme::Slate, L"Choose an $OEM$ customization folder.");

    mkBtn(1, L"Setup Windows OS (WinNTSetup)", 16,  428, 252, 34, IDC_WN_BTN_RUN,         BtnTheme::Emerald,
          L"Deploy full Windows 7-11 to your target drive/VHDX with all selected tweaks, unattend.xml, and native C++ bootloader!");
    mkBtn(1, L"Install Boot Only (Repair)",    280, 428, 216, 34, IDC_WN_BTN_BOOTONLY,    BtnTheme::Amber,
          L"Skip WIM extraction! Auto-detects existing \\Windows on Install Drive and installs/repairs UEFI + BIOS boot files & BCD onto Boot Drive.");
    mkBtn(1, L"Preview Unattend.xml",          508, 428, 178, 34, IDC_WN_BTN_PREVIEW_XML, BtnTheme::Violet,
          L"Preview the exact beginner unattend.xml that will be written to \\Windows\\Panther\\unattend.xml.");
    mkBtn(1, L"Check Readiness",               698, 428, 154, 34, IDC_WN_BTN_CHECK_READY, BtnTheme::SkyBlue,
          L"Re-evaluate Source WIM, Boot Drive, and Install Drive readiness lights and print a beginner checklist.");

    // =========================================================================
    // TAB 2: BCD Studio — EasyBCD & BOOTICE + Native bcdboot / bcdedit (y = 122 .. 464)
    // =========================================================================
    // Card 1 (y=122..302): EasyBCD & BOOTICE Visual Menu Manager, Add Entry & Quick Flags
    mk(2, L"STATIC", L"BCD Store:", 0, 0, 32, 156, 72, 22, 0);
    mk(2, L"EDIT", L"W:\\EFI\\Microsoft\\Boot\\BCD", ES_AUTOHSCROLL | WS_TABSTOP, WS_EX_CLIENTEDGE, 106, 152, 346, 26, IDC_BCD_EDIT_STORE,
       L"Path to any BCD store hive (e.g. W:\\EFI\\Microsoft\\Boot\\BCD, C:\\Boot\\BCD, or a portable test file).");
    mkBtn(2, L"Browse",     458, 152, 68,  26, IDC_BCD_BTN_BROWSE_STORE, BtnTheme::Slate,   L"Browse for an existing BCD store file.");
    mkBtn(2, L"Load Menu",  532, 152, 92,  26, IDC_BCD_BTN_LOAD_MENU,    BtnTheme::SkyBlue, L"EasyBCD: Load all ordered boot menu entries and flags from this BCD store.");
    mkBtn(2, L"New BCD",    630, 152, 84,  26, IDC_BCD_BTN_CREATESTORE,  BtnTheme::Emerald, L"Synthesize a brand-new empty Windows regf BCD store from scratch (pure C++ regf_hive.h).");
    mkBtn(2, L"Backup",     720, 152, 74,  26, IDC_BCD_BTN_BACKUP,       BtnTheme::Amber,   L"EasyBCD: Save a verified safety backup copy of the current BCD hive before editing.");
    mkBtn(2, L"Restore",    800, 152, 74,  26, IDC_BCD_BTN_RESTORE,      BtnTheme::Slate,   L"EasyBCD: Restore a previously backed-up BCD hive file.");
    mkBtn(2, L"UEFI NVRAM", 880, 152, 108, 26, IDC_BCD_BTN_UEFI_NVRAM,   BtnTheme::Violet,  L"BOOTICE: Read live motherboard UEFI NVRAM BootOrder & Boot0000..BootFFFF firmware entries!");

    mk(2, L"STATIC", L"Boot Menu:", 0, 0, 32, 192, 72, 22, 0);
    HWND hEnt = mk(2, L"COMBOBOX", L"", CBS_DROPDOWNLIST | WS_TABSTOP, 0, 106, 188, 420, 200, IDC_BCD_COMBO_ENTRIES,
                   L"Ordered Windows Boot Manager entries (click 'Load Menu' to populate). Select an entry to reorder, clone, delete, or edit flags.");
    SendMessageW(hEnt, CB_ADDSTRING, 0, (LPARAM)L"(Click 'Load Menu' or 'New BCD' to manage entries)");
    SendMessageW(hEnt, CB_SETCURSEL, 0, 0);
    mkBtn(2, L"Up",       532, 188, 48,  26, IDC_BCD_BTN_MOVEUP,   BtnTheme::Slate,   L"EasyBCD: Move the selected OS entry UP in the boot menu display order.");
    mkBtn(2, L"Down",     586, 188, 58,  26, IDC_BCD_BTN_MOVEDOWN, BtnTheme::Slate,   L"EasyBCD: Move the selected OS entry DOWN in the boot menu display order.");
    mkBtn(2, L"Default",  650, 188, 74,  26, IDC_BCD_BTN_MENU_DEF, BtnTheme::SkyBlue, L"EasyBCD: Set the selected entry as the default OS that boots automatically.");
    mkBtn(2, L"Clone",    730, 188, 66,  26, IDC_BCD_BTN_CLONE,    BtnTheme::Emerald, L"BOOTICE: Duplicate the selected boot entry (with all its settings) into a new entry.");
    mkBtn(2, L"Delete",   802, 188, 72,  26, IDC_BCD_BTN_REMOVE,   BtnTheme::Rose,    L"EasyBCD: Safely remove the selected entry from displayorder and delete it from BCD.");
    mkBtn(2, L"Enum All", 880, 188, 108, 26, IDC_BCD_BTN_ENUM,     BtnTheme::Violet,  L"Dump complete raw bcdedit /enum all view of every object in this BCD store.");

    mk(2, L"STATIC", L"Add Entry:", 0, 0, 32, 228, 72, 22, 0);
    HWND hAddT = mk(2, L"COMBOBOX", L"", CBS_DROPDOWNLIST | WS_TABSTOP, 0, 106, 224, 138, 160, IDC_BCD_COMBO_ADDTYPE,
                    L"EasyBCD Add Entry: choose Windows OS partition, Flat-Boot WinPE disk, Native VHD/VHDX boot, or WIM RAMDisk boot!");
    SendMessageW(hAddT, CB_ADDSTRING, 0, (LPARAM)L"Windows OS");
    SendMessageW(hAddT, CB_ADDSTRING, 0, (LPARAM)L"WinPE (Flat Disk)");
    SendMessageW(hAddT, CB_ADDSTRING, 0, (LPARAM)L"VHD / VHDX Boot");
    SendMessageW(hAddT, CB_ADDSTRING, 0, (LPARAM)L"WIM RAMDisk");
    SendMessageW(hAddT, CB_SETCURSEL, 2, 0);

    mk(2, L"STATIC", L"Target:", 0, 0, 250, 228, 48, 22, 0);
    mk(2, L"EDIT", L"E:\\Windows11_ToGo.vhdx", ES_AUTOHSCROLL | WS_TABSTOP, WS_EX_CLIENTEDGE, 300, 224, 226, 26, IDC_BCD_EDIT_ADDTGT,
       L"For Windows/WinPE: drive letter (e.g. E:). For VHDX: full path (e.g. E:\\Windows11.vhdx). For WIM RAMDisk: path to boot.wim.");
    mkBtn(2, L"...", 532, 224, 34, 26, IDC_BCD_BTN_BROWSE_ADD, BtnTheme::Slate, L"Browse for a .vhdx, .vhd, .wim file, or OS partition folder.");
    mk(2, L"STATIC", L"Title:", 0, 0, 572, 228, 36, 22, 0);
    mk(2, L"EDIT", L"Windows 11 VHDX Native Boot", ES_AUTOHSCROLL | WS_TABSTOP, WS_EX_CLIENTEDGE, 610, 224, 206, 26, IDC_BCD_EDIT_ADDTITLE,
       L"Friendly display name that appears on the Windows Boot Manager screen.");
    mkBtn(2, L"+ Add Boot Entry", 822, 224, 166, 26, IDC_BCD_BTN_ADDENTRY, BtnTheme::Emerald,
          L"EasyBCD/BOOTICE: Encode the binary BCD device element (Partition / VHDX / RAMDisk) and append the new OS to the boot menu!");

    mkChk(2, L"Legacy F8 Menu", 32,  265, 126, 22, IDC_BCD_CHK_LEGACYMENU, false,
          L"EasyBCD/BOOTICE: Switches bootmenupolicy=Legacy so the classic black text F8 Safe Mode boot menu appears instead of blue Metro tiles.");
    mkChk(2, L"WinPE",          162, 265, 68,  22, IDC_BCD_CHK_FLAG_WINPE, false,
          L"Sets winpe=yes on the selected entry (required for WinPE flat-disk and RAMDisk booting).");
    mkChk(2, L"NoIntegrity",    234, 265, 98,  22, IDC_BCD_CHK_NOINTEG,    false,
          L"BOOTICE: Disables driver signature enforcement (nointegritychecks=yes) for unsigned recovery/custom drivers.");
    mkChk(2, L"TestSigning",    336, 265, 98,  22, IDC_BCD_CHK_TESTSIGN,   false,
          L"BOOTICE: Enables Windows test-signed driver mode (testsigning=yes).");
    mkChk(2, L"DetectHAL",      438, 265, 92,  22, IDC_BCD_CHK_DETECTHAL,  true,
          L"Recommended for portable disks & VHDXs! Re-detects ACPI/HAL on every PC you plug the drive into.");
    mkChk(2, L"SafeBoot",       534, 265, 86,  22, IDC_BCD_CHK_SAFEBOOT,   false,
          L"EasyBCD: Boots this entry into Windows Safe Mode (Minimal) for troubleshooting.");
    mk(2, L"STATIC", L"Timeout:", 0, 0, 626, 266, 56, 22, 0);
    mk(2, L"EDIT", L"10", ES_NUMBER | WS_TABSTOP, WS_EX_CLIENTEDGE, 684, 262, 48, 26, IDC_BCD_EDIT_TIMEOUT,
       L"Boot menu countdown timer in seconds before the default OS boots automatically (0 = instant boot).");
    mkBtn(2, L"Apply Quick Flags", 740, 261, 144, 28, IDC_BCD_BTN_APPLYFLAGS, BtnTheme::Violet,
          L"Write all 6 checked BOOTICE/EasyBCD quick flags onto the currently selected Boot Menu entry.");
    mkBtn(2, L"Save Timeout",      890, 261, 98,  28, IDC_BCD_BTN_SETTIMEOUT, BtnTheme::Amber,
          L"Save the Timeout (seconds) into {bootmgr}.");

    // Card 2 (y=310..464): Native C++ bcdboot Deployer & BOOTICE Expert Element Editor
    mk(2, L"STATIC", L"Win Dir:", 0, 0, 32, 346, 58, 22, 0);
    mk(2, L"EDIT", L"E:\\Windows", ES_AUTOHSCROLL | WS_TABSTOP, WS_EX_CLIENTEDGE, 92, 342, 194, 26, IDC_BCD_EDIT_WINDIR,
       L"Path to the target Windows directory (e.g. E:\\Windows) for native C++ bcdboot deployment.");
    mkBtn(2, L"...", 290, 342, 32, 26, IDC_BCD_BTN_BROWSE_WIN, BtnTheme::Slate, L"Browse for the target Windows directory.");

    mk(2, L"STATIC", L"ESP:", 0, 0, 330, 346, 32, 22, 0);
    mk(2, L"COMBOBOX", L"", CBS_DROPDOWN | CBS_AUTOHSCROLL | WS_TABSTOP, 0, 364, 342, 164, 160, IDC_BCD_COMBO_ESP,
       L"Target System / EFI partition drive letter where bootmgfw.efi, bootmgr & BCD will be written.");

    mk(2, L"STATIC", L"FW:", 0, 0, 536, 346, 26, 22, 0);
    HWND hBcdFw = mk(2, L"COMBOBOX", L"", CBS_DROPDOWNLIST | WS_TABSTOP, 0, 564, 342, 80, 120, IDC_BCD_COMBO_FW,
                     L"Firmware mode: ALL installs both UEFI + Legacy BIOS, UEFI for GPT, BIOS for MBR.");
    SendMessageW(hBcdFw, CB_ADDSTRING, 0, (LPARAM)L"ALL");
    SendMessageW(hBcdFw, CB_ADDSTRING, 0, (LPARAM)L"UEFI");
    SendMessageW(hBcdFw, CB_ADDSTRING, 0, (LPARAM)L"BIOS");
    SendMessageW(hBcdFw, CB_SETCURSEL, 0, 0);

    mkChk(2, L"WinPE", 652, 344, 70, 22, IDC_BCD_CHK_WINPE, false,
          L"Check when deploying a WinPE flat-disk bootloader (sets winpe=yes). Uncheck for full Windows 7-11.");
    mkBtn(2, L"Deploy Boot (Native bcdboot)", 730, 340, 258, 30, IDC_BCD_BTN_DEPLOY, BtnTheme::Violet,
          L"Copies bootmgfw.efi / bootmgr + Fonts and builds a complete UEFI/BIOS BCD store in pure C++ (zero bcdboot.exe!).");

    mk(2, L"STATIC", L"Object:", 0, 0, 32, 386, 58, 22, 0);
    HWND hObj = mk(2, L"COMBOBOX", L"", CBS_DROPDOWN | WS_TABSTOP, 0, 92, 382, 210, 180, IDC_BCD_COMBO_OBJ,
                   L"BOOTICE Expert Editor: pick any BCD object GUID or alias ({default}, {bootmgr}, {ramdiskoptions}, etc.).");
    SendMessageW(hObj, CB_ADDSTRING, 0, (LPARAM)L"{default}");
    SendMessageW(hObj, CB_ADDSTRING, 0, (LPARAM)L"{bootmgr}");
    SendMessageW(hObj, CB_ADDSTRING, 0, (LPARAM)L"{globalsettings}");
    SendMessageW(hObj, CB_ADDSTRING, 0, (LPARAM)L"{bootloadersettings}");
    SendMessageW(hObj, CB_ADDSTRING, 0, (LPARAM)L"{ramdiskoptions}");
    SendMessageW(hObj, CB_SETCURSEL, 0, 0);

    mk(2, L"STATIC", L"Element:", 0, 0, 310, 386, 58, 22, 0);
    HWND hElem = mk(2, L"COMBOBOX", L"", CBS_DROPDOWN | WS_TABSTOP, 0, 370, 382, 198, 260, IDC_BCD_COMBO_ELEM,
                    L"BOOTICE Expert Editor: choose any of the 33 built-in BCD elements or type a raw 8-digit hex element ID (e.g. 26000022).");
    for (const auto& def : winpe::bootutil::GetBcdElementTable()) {
        SendMessageW(hElem, CB_ADDSTRING, 0, (LPARAM)Utf8ToW(def.name).c_str());
    }
    SendMessageW(hElem, CB_SETCURSEL, 2, 0);

    mk(2, L"STATIC", L"Value:", 0, 0, 576, 386, 44, 22, 0);
    mk(2, L"EDIT", L"Windows 11 Pro (BootDeck)", ES_AUTOHSCROLL | WS_TABSTOP, WS_EX_CLIENTEDGE, 622, 382, 366, 26, IDC_BCD_EDIT_VAL,
       L"Value to write (yes/no, legacy/standard, minimal/network, partition=E:, vhd=[E:]\\win.vhdx, ramdisk=[E:]\\boot.wim, or text).");

    mkBtn(2, L"Set Element (/set)", 92,  420, 160, 30, IDC_BCD_BTN_SET,        BtnTheme::Violet,  L"Write this expert element directly into the BCD hive (native bcdedit /set).");
    mkBtn(2, L"Delete Element",     260, 420, 136, 30, IDC_BCD_BTN_DELVAL,     BtnTheme::Rose,    L"Delete the selected element from the BCD object.");
    mkBtn(2, L"Create Raw Object",  404, 420, 154, 30, IDC_BCD_BTN_CREATEOBJ,  BtnTheme::Emerald, L"Create a blank raw OS loader object with the Value box as its title.");
    mkBtn(2, L"Set Object Default", 566, 420, 150, 30, IDC_BCD_BTN_SETDEF,     BtnTheme::SkyBlue, L"Assign the selected Object ID as {bootmgr} default.");
    mkBtn(2, L"ISO Fallback...",    724, 420, 116, 30, IDC_BCD_BTN_BROWSE_ISO, BtnTheme::Slate,   L"Optional extracted ISO folder fallback for slim WinPEs (Xemom1) missing bootmgfw.efi.");
    mk(2, L"EDIT", L"", ES_AUTOHSCROLL | WS_TABSTOP, WS_EX_CLIENTEDGE, 846, 422, 142, 26, IDC_BCD_EDIT_ISO,
       L"Optional ISO fallback folder path used by native bcdboot if bootmgfw.efi was stripped from Windows\\Boot\\EFI.");

    // =========================================================================
    // TAB 3: DiskPart & VHD Manager (y = 124 .. 460)
    // =========================================================================
    mkBtn(3, L"List Physical Disks", 36,  154, 178, 32, IDC_DP_BTN_LIST_DISK, BtnTheme::Amber,
          L"List all connected physical HDDs, SSDs, USB drives, and mounted VHDs using native Win32 IOCTLs (no diskpart.exe!).");
    mkBtn(3, L"List Volumes",        226, 154, 152, 32, IDC_DP_BTN_LIST_VOL,  BtnTheme::SkyBlue,
          L"List all drive letters, volume labels, filesystems (NTFS/FAT32), and sizes.");

    mk(3, L"STATIC", L"VHDX Path:", 0, 0, 394, 160, 76, 22, 0);
    mk(3, L"EDIT", L"C:\\BootDeck_Disk.vhdx", ES_AUTOHSCROLL | WS_TABSTOP, WS_EX_CLIENTEDGE, 474, 156, 408, 26, IDC_DP_EDIT_VHD,
       L"Path to create, mount, or detach a virtual hard disk (.vhdx or .vhd).");
    mkBtn(3, L"Save...", 890, 156, 96, 26, IDC_DP_BTN_SAVE_VHD, BtnTheme::Slate, L"Choose a .vhdx or .vhd file location.");

    mk(3, L"STATIC", L"Size (MB):", 0, 0, 36, 204, 72, 22, 0);
    mk(3, L"EDIT", L"4096", ES_NUMBER | WS_TABSTOP, WS_EX_CLIENTEDGE, 112, 200, 82, 26, IDC_DP_EDIT_SZ,
       L"Virtual disk capacity in MB (4096 MB = 4 GB). Expandable VHDXs only use disk space as files are written.");

    mk(3, L"STATIC", L"Partition Style:", 0, 0, 206, 204, 98, 22, 0);
    HWND hDpSt = mk(3, L"COMBOBOX", L"", CBS_DROPDOWNLIST | WS_TABSTOP, 0, 308, 200, 174, 120, IDC_DP_COMBO_STYLE,
                    L"GPT (UEFI) creates a 100 MB FAT32 ESP + NTFS OS partition. MBR (BIOS) creates an active NTFS partition.");
    SendMessageW(hDpSt, CB_ADDSTRING, 0, (LPARAM)L"GPT (UEFI + ESP)");
    SendMessageW(hDpSt, CB_ADDSTRING, 0, (LPARAM)L"MBR (Legacy BIOS)");
    SendMessageW(hDpSt, CB_SETCURSEL, 0, 0);

    mkBtn(3, L"Create, Partition && Format VHDX", 496, 198, 274, 32, IDC_DP_BTN_CREATE_VHD, BtnTheme::Emerald,
          L"Uses native virtdisk.dll + IOCTL_DISK_SET_DRIVE_LAYOUT_EX + fmifs.dll to create, partition, format, and mount a boot-ready VHDX!");
    mkBtn(3, L"Detach VHDX",                      782, 198, 160, 32, IDC_DP_BTN_DETACH_VHD, BtnTheme::Rose,
          L"Safely unmount/detach the virtual disk specified in VHDX Path.");

    // Card 2: Script Runner
    mkBtn(3, L"Preset: List All",       36,  290, 134, 28, IDC_DP_BTN_PRESET_LIST, BtnTheme::Slate,   L"Insert a safe read-only script to list all physical disks and volumes.");
    mkBtn(3, L"Preset: GPT Raw Image",  180, 290, 170, 28, IDC_DP_BTN_PRESET_GPT,  BtnTheme::Amber,   L"Insert a beginner template to create a GPT raw disk image with a FAT32 ESP and primary partition.");
    mkBtn(3, L"Preset: MBR Raw Image",  360, 290, 170, 28, IDC_DP_BTN_PRESET_MBR,  BtnTheme::Amber,   L"Insert a beginner template to create a Legacy BIOS active MBR raw disk image.");
    mkBtn(3, L"Load Script...",         540, 290, 134, 28, IDC_DP_BTN_LOAD_SCRIPT, BtnTheme::Slate,   L"Load an existing diskpart .txt script file into the editor.");
    mkBtn(3, L"Run DiskPart Script",    784, 290, 202, 28, IDC_DP_BTN_RUN_SCRIPT,  BtnTheme::Emerald, L"Execute the script below using our built-in native C++ diskpart interpreter!");

    mk(3, L"EDIT",
       L"# Native C++ DiskPart Script (click a Preset above or edit commands)\r\n"
       L"list disk\r\n"
       L"list volume\r\n",
       ES_MULTILINE | ES_AUTOVSCROLL | WS_VSCROLL | ES_WANTRETURN | WS_TABSTOP, WS_EX_CLIENTEDGE,
       36, 326, 950, 124, IDC_DP_EDIT_SCRIPT,
       L"Enter standard diskpart commands (list disk, list volume, create vdisk, convert gpt/mbr, create partition efi/primary, active, format fs=fat32).",
       g_app.hFontMono);

    // =========================================================================
    // TAB 4: BootSect, FAT32 ESP Formatter & WIM Tools (y = 124 .. 460)
    // =========================================================================
    // Card 1: bootsect /nt60
    mk(4, L"STATIC", L"Target Drive / Img:", 0, 0, 36, 160, 134, 22, 0);
    mk(4, L"COMBOBOX", L"", CBS_DROPDOWN | CBS_AUTOHSCROLL | WS_TABSTOP, 0, 174, 156, 366, 160, IDC_TL_COMBO_BSTARGET,
       L"Select a drive letter (e.g. E:) or raw disk image file to update with NT60 (BOOTMGR) boot code.");
    mkBtn(4, L"Browse...", 548, 156, 92, 26, IDC_TL_BTN_BSBROWSE, BtnTheme::Slate, L"Browse for a raw disk or partition image file.");
    mkChk(4, L"Update MBR (/mbr)", 652, 158, 154, 22, IDC_TL_CHK_BSMBR, true,
          L"Also write authentic 440-byte NT6 LBA+CHS Master Boot Record code (safely skips GPT Protective MBRs).");
    mkBtn(4, L"Write NT60 BootSect", 814, 154, 172, 30, IDC_TL_BTN_BSRUN, BtnTheme::Rose,
          L"Execute native C++ bootsect /nt60 to fix Legacy BIOS boot records.");
    mk(4, L"STATIC", L"Pure C++ NT60 MBR/VBR updater: preserves partition tables & GPT protective MBRs while fixing BOOTMGR boot sectors.",
       SS_NOPREFIX, 0, 36, 192, 948, 20, 0);

    // Card 2: Pure C++ mkfat32
    mk(4, L"STATIC", L"Output FAT32 Img:", 0, 0, 36, 266, 134, 22, 0);
    mk(4, L"EDIT", L"C:\\uefi_esp_100mb.img", ES_AUTOHSCROLL | WS_TABSTOP, WS_EX_CLIENTEDGE, 174, 262, 286, 26, IDC_TL_EDIT_FATIMG,
       L"Output path for a standalone UEFI-compliant FAT32 EFI System Partition image.");
    mkBtn(4, L"Save...", 468, 262, 78, 26, IDC_TL_BTN_FATSAVE, BtnTheme::Slate, L"Choose where to save the new FAT32 image.");
    mk(4, L"STATIC", L"MB:", 0, 0, 556, 266, 28, 22, 0);
    mk(4, L"EDIT", L"100", ES_NUMBER | WS_TABSTOP, WS_EX_CLIENTEDGE, 588, 262, 58, 26, IDC_TL_EDIT_FATSZ,
       L"FAT32 size in MB (minimum 34 MB for strict UEFI FAT32 >= 65,525 clusters; 100 MB recommended).");
    mk(4, L"STATIC", L"Label:", 0, 0, 658, 266, 42, 22, 0);
    mk(4, L"EDIT", L"ESP", ES_AUTOHSCROLL | WS_TABSTOP, WS_EX_CLIENTEDGE, 704, 262, 98, 26, IDC_TL_EDIT_FATLAB,
       L"FAT32 volume label (up to 11 uppercase characters, e.g. ESP).");
    mkBtn(4, L"Format FAT32 ESP", 814, 260, 172, 30, IDC_TL_BTN_FATRUN, BtnTheme::Amber,
          L"Create & format a UEFI 2.10 FAT32 image (BPB, FSInfo, dual FATs, VFAT LFN) natively in pure C++!");
    mk(4, L"STATIC", L"Pure C++ FAT32 engine (replaces mkfs.vfat/mtools): writes compliant BPB, FSInfo, dual FATs & VFAT long filenames.",
       SS_NOPREFIX, 0, 36, 298, 948, 20, 0);

    // Card 3: Native wimgapi WIM Applier & Inspector
    mk(4, L"STATIC", L"Source WIM / ESD:", 0, 0, 36, 372, 134, 22, 0);
    mk(4, L"EDIT", L"", ES_AUTOHSCROLL | WS_TABSTOP, WS_EX_CLIENTEDGE, 174, 368, 444, 26, IDC_TL_EDIT_WIMSRC,
       L"Any .wim or .esd file to inspect or extract directly using native wimgapi.dll.");
    mkBtn(4, L"Browse...", 626, 368, 90, 26, IDC_TL_BTN_WIMBROWSE, BtnTheme::Slate, L"Browse for a .wim or .esd image.");
    mk(4, L"STATIC", L"Index:", 0, 0, 728, 372, 46, 22, 0);
    mk(4, L"EDIT", L"1", ES_NUMBER | WS_TABSTOP, WS_EX_CLIENTEDGE, 778, 368, 50, 26, IDC_TL_EDIT_WIMIDX,
       L"1-based image index inside the WIM/ESD to apply.");
    mkBtn(4, L"Inspect WIM", 838, 366, 148, 30, IDC_TL_BTN_WIMINSPECT, BtnTheme::Violet,
          L"Parse the WIM header & XML metadata to list editions, build numbers, compression, and file counts.");

    mk(4, L"STATIC", L"Apply Target Dir:", 0, 0, 36, 412, 134, 22, 0);
    mk(4, L"EDIT", L"E:\\", ES_AUTOHSCROLL | WS_TABSTOP, WS_EX_CLIENTEDGE, 174, 408, 444, 26, IDC_TL_EDIT_WIMDST,
       L"Destination folder or NTFS drive where the WIM image will be extracted.");
    mkBtn(4, L"Browse...", 626, 408, 90, 26, IDC_TL_BTN_WIMDSTBROWSE, BtnTheme::Slate, L"Choose destination directory for WIM extraction.");
    mkBtn(4, L"Apply WIM Natively (wimgapi.dll)", 728, 406, 258, 32, IDC_TL_BTN_WIMAPPLY, BtnTheme::Emerald,
          L"Extract the WIM image directly via Windows stock wimgapi.dll with live progress (zero dism.exe spawn!).");

    // =========================================================================
    // Shared Bottom Beginner Tip Banner, Progress Bar, Clear Log & Console
    // =========================================================================
    mk(-1, L"STATIC", kTabs[0].tipBanner, SS_LEFT | SS_NOPREFIX, 0, 16, 478, 616, 22, IDC_STATUS_LABEL,
       L"Live status & beginner guidance — hover over any control above for detailed help.", g_app.hFontBold);

    HWND hProg = CreateWindowExW(0, PROGRESS_CLASSW, NULL, WS_CHILD | WS_VISIBLE | PBS_SMOOTH,
                                 644, 478, 252, 22, hwnd, (HMENU)(INT_PTR)IDC_PROGRESS, hInst, NULL);
    SendMessageW(hProg, PBM_SETRANGE, 0, MAKELPARAM(0, 100));
    AddTooltip(hProg, L"Live progress indicator for active WIM, VHDX, or BCD operations.");

    mkBtn(-1, L"Clear Log", 906, 476, 98, 26, IDC_BTN_CLEAR_LOG, BtnTheme::Slate, L"Clear the output console below.");

    mk(-1, L"EDIT", L"",
       ES_MULTILINE | ES_READONLY | ES_AUTOVSCROLL | WS_VSCROLL | WS_HSCROLL | WS_TABSTOP,
       WS_EX_CLIENTEDGE, 16, 510, 988, 196, IDC_LOG_EDIT,
       L"Real-time diagnostic log from all built-in WinPE, WinNTSetup, BCD, DiskPart, and BootSect tools.",
       g_app.hFontMono);

    RefreshAllDriveCombos(hwnd);
    SwitchToTab(hwnd, 0);
    UpdateReadinessLights(hwnd);
    SetLogTextW(hwnd, Utf8ToW(winpe::BuildSmallSizeExplanation(nullptr, nullptr)));
}

// ============================================================================
// Main Window Procedure
// ============================================================================
static LRESULT CALLBACK MainWndProc(HWND hwnd, UINT msg, WPARAM wp, LPARAM lp) {
    switch (msg) {
        case WM_CREATE:
            g_app.hwnd = hwnd;
            CreateStudioControls(hwnd, ((CREATESTRUCTW*)lp)->hInstance);
            return 0;

        case WM_DRAWITEM:
            PaintOwnerDrawButton((const DRAWITEMSTRUCT*)lp);
            return TRUE;

        case WM_PAINT: {
            PAINTSTRUCT ps;
            HDC hdc = BeginPaint(hwnd, &ps);
            RECT rc;
            GetClientRect(hwnd, &rc);

            Gdiplus::Graphics g(hdc);
            g.SetSmoothingMode(Gdiplus::SmoothingModeAntiAlias);
            g.SetTextRenderingHint(Gdiplus::TextRenderingHintClearTypeGridFit);

            // Soft cool-slate canvas background
            Gdiplus::SolidBrush bgBr(Gdiplus::Color(255, 238, 242, 247));
            g.FillRectangle(&bgBr, 0, 0, rc.right, rc.bottom);

            // Vibrant Deep-Indigo -> Royal-Blue -> Teal Gradient Header (68px)
            Gdiplus::LinearGradientBrush hdrGrad(
                Gdiplus::Point(0, 0), Gdiplus::Point(rc.right, 68),
                Gdiplus::Color(255, 15, 23, 56), Gdiplus::Color(255, 14, 116, 144));
            Gdiplus::Color hdrCols[3] = {
                Gdiplus::Color(255, 15, 23, 56),
                Gdiplus::Color(255, 30, 64, 175),
                Gdiplus::Color(255, 13, 148, 136)
            };
            Gdiplus::REAL hdrPos[3] = { 0.0f, 0.52f, 1.0f };
            hdrGrad.SetInterpolationColors(hdrCols, hdrPos, 3);
            g.FillRectangle(&hdrGrad, 0, 0, rc.right, 68);

            // Draw high-res embedded app icon
            if (g_app.hAppIcon) {
                DrawIconEx(hdc, 18, 11, g_app.hAppIcon, 46, 46, 0, NULL, DI_NORMAL);
            }

            // Title & Subtitle
            {
                Gdiplus::FontFamily ff(L"Segoe UI");
                Gdiplus::Font fTitle(&ff, 21.0f, Gdiplus::FontStyleBold, Gdiplus::UnitPixel);
                Gdiplus::Font fSub(&ff, 12.0f, Gdiplus::FontStyleRegular, Gdiplus::UnitPixel);
                Gdiplus::SolidBrush wBr(Gdiplus::Color(255, 255, 255, 255));
                Gdiplus::SolidBrush sBr(Gdiplus::Color(235, 207, 232, 255));
                g.DrawString(L"BootDeck", -1, &fTitle, Gdiplus::PointF(76.0f, 10.0f), &wBr);
                g.DrawString(L"WinPE 7-11 Persistent Installer  |  WinNTSetup + Boot-Only  |  EasyBCD/BOOTICE BCD Studio  |  Native C++ Disk Utils",
                             -1, &fSub, Gdiplus::PointF(77.0f, 40.0f), &sBr);

                // Crisp emerald/glass version + arch pill on right
#ifdef _WIN64
                const wchar_t* badge = L"v" WPP_VERSION_WSTR L"  ·  x64  ·  Zero-Dep";
#else
                const wchar_t* badge = L"v" WPP_VERSION_WSTR L"  ·  x86  ·  Zero-Dep";
#endif
                Gdiplus::RectF pr((float)(rc.right - 206), 19.0f, 188.0f, 30.0f);
                Gdiplus::GraphicsPath pp;
                AddRoundedRectPath(pp, pr, 15.0f);
                Gdiplus::SolidBrush pillBr(Gdiplus::Color(70, 255, 255, 255));
                Gdiplus::Pen pillPen(Gdiplus::Color(140, 255, 255, 255), 1.0f);
                g.FillPath(&pillBr, &pp);
                g.DrawPath(&pillPen, &pp);
                Gdiplus::Font fBadge(&ff, 12.0f, Gdiplus::FontStyleBold, Gdiplus::UnitPixel);
                Gdiplus::StringFormat sf;
                sf.SetAlignment(Gdiplus::StringAlignmentCenter);
                sf.SetLineAlignment(Gdiplus::StringAlignmentCenter);
                g.DrawString(badge, -1, &fBadge, pr, &sf, &wBr);
            }

            // Draw Rounded Cards & Traffic-Light Readiness Indicators for the Active Tab!
            COLORREF acc = kTabs[g_app.activeTab].accent;
            if (g_app.activeTab == 0) {
                DrawCard(g, 16, 122, 988, 150, acc, L"Step 1: Choose Source WinPE 7-11 Image (HBCD / Strelec / Xemom1 / ADK) & Target Disk");
                DrawCard(g, 16, 282, 988, 138, acc, L"Step 2: Permanent Disk & Registry Persistence Patches (Hover Any Option for Beginner Help)");
                DrawTrafficDot(g, 34, 167, g_app.peLights.sourceLight);
                DrawTrafficDot(g, 34, 205, 2);
                DrawTrafficDot(g, 34, 243, g_app.peLights.installLight);
            } else if (g_app.activeTab == 1) {
                DrawCard(g, 16, 122, 988, 142, acc, L"Step 1: Windows 7-11 Source Image, Edition & Target Drives (Green Dot = Ready to Install)");
                DrawCard(g, 16, 274, 988, 146, acc, L"Step 2: WinNTSetup Tweaks, Win11 Hardware Bypasses, Auto Unattend.xml, Drivers & $OEM$");
                DrawTrafficDot(g, 34, 163, g_app.wnLights.sourceLight);
                DrawTrafficDot(g, 34, 199, g_app.wnLights.bootLight);
                DrawTrafficDot(g, 34, 235, g_app.wnLights.installLight);
            } else if (g_app.activeTab == 2) {
                DrawCard(g, 16, 122, 988, 180, acc, L"EasyBCD & BOOTICE — Visual Boot Menu Manager, VHDX / WIM RAMDisk Entries & Quick Flags");
                DrawCard(g, 16, 310, 988, 154, RGB(79, 70, 229), L"Native C++ bcdboot Deployer & BOOTICE Expert Element Editor (Zero bcdboot.exe / bcdedit.exe)");
            } else if (g_app.activeTab == 3) {
                DrawCard(g, 16, 122, 988, 128, acc, L"Native C++ Disk & VHD/VHDX Manager (virtdisk.dll + IOCTL_DISK + fmifs.dll)");
                DrawCard(g, 16, 260, 988, 202, acc, L"Native C++ diskpart Script Runner (Works on Live Windows Disks & Raw Disk Images)");
            } else if (g_app.activeTab == 4) {
                DrawCard(g, 16, 122, 988, 100, acc, L"Native C++ bootsect /nt60 — Update NT6 MBR & NTFS/FAT32 VBR Boot Sectors");
                DrawCard(g, 16, 232, 988, 98,  RGB(217, 119, 6), L"Native C++ mkfat32 — Pure C++ UEFI 2.10 FAT32 ESP Image Formatter");
                DrawCard(g, 16, 340, 988, 122, RGB(5, 150, 105), L"Native C++ wimgapi.dll — Zero-DISM WIM/ESD Direct Applier & Header Analyzer");
            }

            EndPaint(hwnd, &ps);
            return 0;
        }

        case WM_CTLCOLORSTATIC: {
            HDC hdc = (HDC)wp;
            HWND hCtrl = (HWND)lp;
            int id = GetDlgCtrlID(hCtrl);
            if (id == IDC_LOG_EDIT) {
                SetTextColor(hdc, RGB(186, 230, 253)); // crisp sky-mint terminal text
                SetBkColor(hdc, RGB(15, 23, 42));
                return (LRESULT)g_app.hTermBrush;
            }
            if (id == IDC_STATUS_LABEL) {
                SetBkColor(hdc, RGB(238, 242, 247));
                SetTextColor(hdc, kTabs[g_app.activeTab].accent);
                return (LRESULT)g_app.hBgBrush;
            }
            // All labels & checkboxes sit inside white cards!
            SetBkColor(hdc, RGB(255, 255, 255));
            SetTextColor(hdc, RGB(30, 41, 59));
            return (LRESULT)g_app.hCardBrush;
        }

        case WM_CTLCOLORBTN: {
            HDC hdc = (HDC)wp;
            SetBkColor(hdc, RGB(255, 255, 255));
            SetTextColor(hdc, RGB(30, 41, 59));
            return (LRESULT)g_app.hCardBrush;
        }

        case WM_COMMAND: {
            int id   = LOWORD(wp);
            int code = HIWORD(wp);

            if (id >= IDC_TAB_0 && id <= IDC_TAB_4) {
                SwitchToTab(hwnd, id - IDC_TAB_0);
                return 0;
            }

            if (code == CBN_SELCHANGE && (id == IDC_COMBO_TARGET || id == IDC_COMBO_MODE ||
                                          id == IDC_WN_COMBO_BOOT || id == IDC_WN_COMBO_INSTALL)) {
                UpdateReadinessLights(hwnd);
                return 0;
            }
            if (code == CBN_SELCHANGE && id == IDC_BCD_COMBO_ENTRIES) {
                SyncBcdFlagsFromSelection(hwnd);
                return 0;
            }
            if (code == CBN_SELCHANGE && id == IDC_BCD_COMBO_ADDTYPE) {
                int at = (int)SendDlgItemMessageW(hwnd, IDC_BCD_COMBO_ADDTYPE, CB_GETCURSEL, 0, 0);
                if (at == 0) {
                    SetDlgItemTextW(hwnd, IDC_BCD_EDIT_ADDTGT, L"E:");
                    SetDlgItemTextW(hwnd, IDC_BCD_EDIT_ADDTITLE, L"Windows 11 OS");
                } else if (at == 1) {
                    SetDlgItemTextW(hwnd, IDC_BCD_EDIT_ADDTGT, L"E:");
                    SetDlgItemTextW(hwnd, IDC_BCD_EDIT_ADDTITLE, L"WinPE 11 Persistent Disk");
                } else if (at == 2) {
                    SetDlgItemTextW(hwnd, IDC_BCD_EDIT_ADDTGT, L"E:\\Windows11_ToGo.vhdx");
                    SetDlgItemTextW(hwnd, IDC_BCD_EDIT_ADDTITLE, L"Windows 11 VHDX Native Boot");
                } else {
                    SetDlgItemTextW(hwnd, IDC_BCD_EDIT_ADDTGT, L"E:\\sources\\boot.wim");
                    SetDlgItemTextW(hwnd, IDC_BCD_EDIT_ADDTITLE, L"WinPE WIM RAMDisk Rescue");
                }
                return 0;
            }

            switch (id) {
                case IDC_BTN_CLEAR_LOG:
                    SetLogTextW(hwnd, L"");
                    break;

                // ---- TAB 0: WinPE Persistent ----
                case IDC_BTN_BROWSE_SRC: {
                    auto f = BrowseOpenFileW(hwnd, L"Windows PE Images (*.wim;*.esd)\0*.wim;*.esd\0All Files (*.*)\0*.*\0", L"Select WinPE boot.wim");
                    if (!f.empty()) { SetDlgItemTextW(hwnd, IDC_EDIT_SRC, f.c_str()); DoAnalyzeWinPe(hwnd); }
                    break;
                }
                case IDC_BTN_BROWSE_TGT: {
                    int m = (int)SendDlgItemMessageW(hwnd, IDC_COMBO_MODE, CB_GETCURSEL, 0, 0);
                    auto p = (m == 2)
                        ? BrowseSaveFileW(hwnd, L"Virtual Hard Disk (*.vhdx;*.vhd)\0*.vhdx;*.vhd\0", L"WinPE_Persistent.vhdx", L"vhdx")
                        : BrowseFolderW(hwnd, L"Select Target NTFS Partition or Extracted WinPE Folder");
                    if (!p.empty()) { SetDlgItemTextW(hwnd, IDC_COMBO_TARGET, p.c_str()); UpdateReadinessLights(hwnd); }
                    break;
                }
                case IDC_BTN_REFRESH_DRV:
                case IDC_WN_BTN_REFRESH:
                    RefreshAllDriveCombos(hwnd);
                    UpdateReadinessLights(hwnd);
                    break;
                case IDC_BTN_ANALYZE:
                    DoAnalyzeWinPe(hwnd);
                    break;
                case IDC_BTN_WHY255:
                    SetLogTextW(hwnd, Utf8ToW(winpe::BuildSmallSizeExplanation(
                        g_app.loadedWim.valid ? &g_app.loadedWim : nullptr,
                        g_app.loadedWim.valid ? &g_app.loadedProfile : nullptr)));
                    break;
                case IDC_BTN_AUDIT: {
                    std::string tgt = ExtractCleanDrive(GetCtrlTextUtf8(hwnd, IDC_COMBO_TARGET));
                    if (tgt.empty()) { MessageBoxW(hwnd, L"Select a target drive or folder first.", WPP_APP_TITLE, MB_OK | MB_ICONWARNING); break; }
                    auto items = winpe::AuditInstalledTarget(tgt, true);
                    std::string out = "=== POST-PATCH VERIFICATION AUDIT (" + tgt + ") ===\r\n";
                    int pass = 0;
                    for (const auto& it : items) {
                        out += std::string(it.passed ? "  [PASS] " : "  [FAIL] ") + it.name + "\r\n         " + it.detail + "\r\n";
                        if (it.passed) pass++;
                    }
                    out += "\r\nResult: " + std::to_string(pass) + " / " + std::to_string(items.size()) + " checks passed.\r\n";
                    SetLogTextW(hwnd, Utf8ToW(out));
                    break;
                }
                case IDC_BTN_RUN: {
                    auto opts = ReadWinPeOptions(hwnd);
                    if (opts.targetPath.empty()) { MessageBoxW(hwnd, L"Select a target NTFS drive or VHDX path.", WPP_APP_TITLE, MB_OK | MB_ICONWARNING); break; }
                    if (opts.targetMode != winpe::InstallTargetMode::PatchExistingDir && opts.sourcePath.empty()) {
                        MessageBoxW(hwnd, L"Select a source WinPE .wim/.esd file first.", WPP_APP_TITLE, MB_OK | MB_ICONWARNING); break;
                    }
                    LaunchBgTask(hwnd, L"Starting WinPE 7-11 Persistent Installer...", [opts](winpe::LogCallback log, winpe::ProgressCallback prog) {
                        auto r = winpe::ExecuteInstallAndPatch(opts, log, prog);
                        return std::make_pair(r.success, r.summary);
                    });
                    break;
                }

                // ---- TAB 1: WinNTSetup OS (Full Setup + Boot-Only Repair) ----
                case IDC_WN_BTN_BROWSE_SRC: {
                    auto f = BrowseOpenFileW(hwnd, L"Windows Install Images (*.wim;*.esd)\0*.wim;*.esd\0All Files (*.*)\0*.*\0", L"Select Windows install.wim / install.esd");
                    if (!f.empty()) { SetDlgItemTextW(hwnd, IDC_WN_EDIT_SRC, f.c_str()); LoadWinNtEditions(hwnd, WToUtf8(f)); }
                    break;
                }
                case IDC_WN_CHK_VHD:
                case IDC_WN_CHK_BOOTONLY:
                    UpdateReadinessLights(hwnd);
                    break;
                case IDC_WN_BTN_SAVEVHD: {
                    auto f = BrowseSaveFileW(hwnd, L"Virtual Hard Disk (*.vhdx;*.vhd)\0*.vhdx;*.vhd\0", L"Windows11_OS.vhdx", L"vhdx");
                    if (!f.empty()) {
                        SetDlgItemTextW(hwnd, IDC_WN_COMBO_INSTALL, f.c_str());
                        SendDlgItemMessageW(hwnd, IDC_WN_CHK_VHD, BM_SETCHECK, BST_CHECKED, 0);
                        UpdateReadinessLights(hwnd);
                    }
                    break;
                }
                case IDC_WN_BTN_BROWSE_XML: {
                    auto f = BrowseOpenFileW(hwnd, L"Unattend XML (*.xml)\0*.xml\0All Files (*.*)\0*.*\0", L"Select Custom unattend.xml");
                    if (!f.empty()) SetDlgItemTextW(hwnd, IDC_WN_EDIT_XML, f.c_str());
                    break;
                }
                case IDC_WN_BTN_BROWSE_DRV: {
                    auto d = BrowseFolderW(hwnd, L"Select Offline Drivers Folder (.inf)");
                    if (!d.empty()) SetDlgItemTextW(hwnd, IDC_WN_EDIT_DRV, d.c_str());
                    break;
                }
                case IDC_WN_BTN_BROWSE_OEM: {
                    auto d = BrowseFolderW(hwnd, L"Select $OEM$ Customization Folder");
                    if (!d.empty()) SetDlgItemTextW(hwnd, IDC_WN_EDIT_OEM, d.c_str());
                    break;
                }
                case IDC_WN_BTN_PREVIEW_XML: {
                    auto o = ReadWinNtOptions(hwnd);
                    SetLogTextW(hwnd, Utf8ToW(winpe::winnt::BuildBeginnerUnattendXml(o, false)));
                    break;
                }
                case IDC_WN_BTN_CHECK_READY: {
                    UpdateReadinessLights(hwnd);
                    auto& l = g_app.wnLights;
                    auto tag = [](int s) { return s == 2 ? "[GREEN / READY] " : (s == 1 ? "[AMBER / WARN]  " : "[RED / ACTION]  "); };
                    std::string rpt = "=== WINNTSETUP READINESS CHECK ===\r\n";
                    rpt += std::string("  1. Source WIM/ESD : ") + tag(l.sourceLight)  + l.sourceHint  + "\r\n";
                    rpt += std::string("  2. Boot Drive     : ") + tag(l.bootLight)    + l.bootHint    + "\r\n";
                    rpt += std::string("  3. Install Drive  : ") + tag(l.installLight) + l.installHint + "\r\n";
                    SetLogTextW(hwnd, Utf8ToW(rpt));
                    break;
                }
                case IDC_WN_BTN_BOOTONLY: {
                    auto o = ReadWinNtOptions(hwnd);
                    o.bootOnly = true;
                    if (o.installDrive.empty()) {
                        MessageBoxW(hwnd, L"Select the Install Drive containing your existing \\Windows folder (and Boot Drive / ESP).", WPP_APP_TITLE, MB_OK | MB_ICONWARNING);
                        break;
                    }
                    LaunchBgTask(hwnd, L"Starting WinNTSetup Boot-Only Installation / Repair...", [o](winpe::LogCallback log, winpe::ProgressCallback prog) {
                        auto r = winpe::winnt::ExecuteWinNtSetupWin32(o, log, prog);
                        return std::make_pair(r.success, r.summary);
                    });
                    break;
                }
                case IDC_WN_BTN_RUN: {
                    auto o = ReadWinNtOptions(hwnd);
                    if (o.installDrive.empty() || (!o.bootOnly && o.sourceWim.empty())) {
                        MessageBoxW(hwnd, o.bootOnly
                            ? L"Select the Install Drive containing your existing \\Windows folder."
                            : L"Please select both a Windows WIM/ESD source and a target Install Drive (or VHDX).",
                            WPP_APP_TITLE, MB_OK | MB_ICONWARNING);
                        break;
                    }
                    LaunchBgTask(hwnd, o.bootOnly ? L"Starting WinNTSetup Boot-Only Installation..." : L"Starting WinNTSetup Windows OS Deployment...",
                        [o](winpe::LogCallback log, winpe::ProgressCallback prog) {
                            auto r = winpe::winnt::ExecuteWinNtSetupWin32(o, log, prog);
                            return std::make_pair(r.success, r.summary);
                        });
                    break;
                }

                // ---- TAB 2: BCD Studio (EasyBCD + BOOTICE + Native bcdboot / bcdedit) ----
                case IDC_BCD_BTN_BROWSE_STORE: {
                    auto f = BrowseOpenFileW(hwnd, L"BCD Store (*.*)\0*.*\0", L"Select BCD Store Hive");
                    if (!f.empty()) {
                        SetDlgItemTextW(hwnd, IDC_BCD_EDIT_STORE, f.c_str());
                        RefreshBcdMenuFromStore(hwnd, true);
                    }
                    break;
                }
                case IDC_BCD_BTN_LOAD_MENU:
                    RefreshBcdMenuFromStore(hwnd, true);
                    break;
                case IDC_BCD_BTN_CREATESTORE: {
                    std::string p = GetCtrlTextUtf8(hwnd, IDC_BCD_EDIT_STORE);
                    if (p.empty()) {
                        auto f = BrowseSaveFileW(hwnd, L"BCD Store (*.*)\0*.*\0", L"BCD", L"");
                        if (f.empty()) break;
                        p = WToUtf8(f);
                        SetDlgItemTextW(hwnd, IDC_BCD_EDIT_STORE, f.c_str());
                    }
                    SetLogTextW(hwnd, L"");
                    winpe::bootutil::RunNativeBcdEdit({ "/createstore", p }, [&](const std::string& l) { AppendLogW(hwnd, Utf8ToW(l)); });
                    RefreshBcdMenuFromStore(hwnd, false);
                    break;
                }
                case IDC_BCD_BTN_BACKUP: {
                    std::string src = GetCtrlTextUtf8(hwnd, IDC_BCD_EDIT_STORE);
                    auto f = BrowseSaveFileW(hwnd, L"BCD Backup (*.bcd;*.bak)\0*.bcd;*.bak\0All Files (*.*)\0*.*\0", L"BCD_Backup.bcd", L"bcd");
                    if (!f.empty()) {
                        std::string err;
                        bool ok = winpe::bootutil::BackupBcdStoreFile(src, WToUtf8(f), err);
                        SetLogTextW(hwnd, Utf8ToW(ok ? ("[OK] Backed up BCD store -> " + WToUtf8(f)) : ("[ERR] " + err)));
                    }
                    break;
                }
                case IDC_BCD_BTN_RESTORE: {
                    std::string dst = GetCtrlTextUtf8(hwnd, IDC_BCD_EDIT_STORE);
                    auto f = BrowseOpenFileW(hwnd, L"BCD Backup (*.bcd;*.bak;*.*)\0*.bcd;*.bak;*.*\0", L"Select BCD Backup to Restore");
                    if (!f.empty()) {
                        std::string err;
                        bool ok = winpe::bootutil::RestoreBcdStoreFile(WToUtf8(f), dst, err);
                        SetLogTextW(hwnd, Utf8ToW(ok ? ("[OK] Restored BCD store from " + WToUtf8(f) + " -> " + dst) : ("[ERR] " + err)));
                        if (ok) RefreshBcdMenuFromStore(hwnd, false);
                    }
                    break;
                }
                case IDC_BCD_BTN_UEFI_NVRAM:
                    SetLogTextW(hwnd, Utf8ToW(winpe::bootutil::ListUefiNvramBootEntriesWin32()));
                    break;
                case IDC_BCD_BTN_MOVEUP:
                case IDC_BCD_BTN_MOVEDOWN: {
                    std::string p = GetCtrlTextUtf8(hwnd, IDC_BCD_EDIT_STORE);
                    std::string g = GetSelectedBcdEntryGuid(hwnd);
                    const char* verb = (id == IDC_BCD_BTN_MOVEUP) ? "/moveup" : "/movedown";
                    SetLogTextW(hwnd, L"");
                    winpe::bootutil::RunNativeBcdEdit({ "/store", p, verb, g }, [&](const std::string& l) { AppendLogW(hwnd, Utf8ToW(l)); });
                    RefreshBcdMenuFromStore(hwnd, false, g);
                    break;
                }
                case IDC_BCD_BTN_MENU_DEF: {
                    std::string p = GetCtrlTextUtf8(hwnd, IDC_BCD_EDIT_STORE);
                    std::string g = GetSelectedBcdEntryGuid(hwnd);
                    SetLogTextW(hwnd, L"");
                    winpe::bootutil::RunNativeBcdEdit({ "/store", p, "/default", g }, [&](const std::string& l) { AppendLogW(hwnd, Utf8ToW(l)); });
                    RefreshBcdMenuFromStore(hwnd, false, g);
                    break;
                }
                case IDC_BCD_BTN_CLONE: {
                    std::string p = GetCtrlTextUtf8(hwnd, IDC_BCD_EDIT_STORE);
                    std::string g = GetSelectedBcdEntryGuid(hwnd);
                    std::string t = GetCtrlTextUtf8(hwnd, IDC_BCD_EDIT_ADDTITLE);
                    SetLogTextW(hwnd, L"");
                    winpe::bootutil::RunNativeBcdEdit({ "/store", p, "/clone", g, t }, [&](const std::string& l) { AppendLogW(hwnd, Utf8ToW(l)); });
                    RefreshBcdMenuFromStore(hwnd, false);
                    break;
                }
                case IDC_BCD_BTN_REMOVE: {
                    std::string p = GetCtrlTextUtf8(hwnd, IDC_BCD_EDIT_STORE);
                    std::string g = GetSelectedBcdEntryGuid(hwnd);
                    SetLogTextW(hwnd, L"");
                    winpe::bootutil::RunNativeBcdEdit({ "/store", p, "/remove", g }, [&](const std::string& l) { AppendLogW(hwnd, Utf8ToW(l)); });
                    RefreshBcdMenuFromStore(hwnd, false);
                    break;
                }
                case IDC_BCD_BTN_ENUM: {
                    std::string p = GetCtrlTextUtf8(hwnd, IDC_BCD_EDIT_STORE);
                    SetLogTextW(hwnd, L"=== Native C++ bcdedit /enum all ===\r\n");
                    winpe::bootutil::RunNativeBcdEdit({ "/store", p, "/enum", "all" }, [&](const std::string& l) { AppendLogW(hwnd, Utf8ToW(l)); });
                    break;
                }
                case IDC_BCD_BTN_BROWSE_ADD: {
                    int at = (int)SendDlgItemMessageW(hwnd, IDC_BCD_COMBO_ADDTYPE, CB_GETCURSEL, 0, 0);
                    std::wstring picked;
                    if (at == 2) picked = BrowseOpenFileW(hwnd, L"Virtual Hard Disk (*.vhdx;*.vhd)\0*.vhdx;*.vhd\0All Files (*.*)\0*.*\0", L"Select VHD / VHDX File");
                    else if (at == 3) picked = BrowseOpenFileW(hwnd, L"Windows PE WIM (*.wim;*.esd)\0*.wim;*.esd\0All Files (*.*)\0*.*\0", L"Select WIM File for RAMDisk Boot");
                    else picked = BrowseFolderW(hwnd, L"Select Windows / WinPE Partition");
                    if (!picked.empty()) SetDlgItemTextW(hwnd, IDC_BCD_EDIT_ADDTGT, picked.c_str());
                    break;
                }
                case IDC_BCD_BTN_ADDENTRY: {
                    std::string store = GetCtrlTextUtf8(hwnd, IDC_BCD_EDIT_STORE);
                    int at = (int)SendDlgItemMessageW(hwnd, IDC_BCD_COMBO_ADDTYPE, CB_GETCURSEL, 0, 0);
                    std::string tgt = ExtractCleanDrive(GetCtrlTextUtf8(hwnd, IDC_BCD_EDIT_ADDTGT));
                    std::string title = GetCtrlTextUtf8(hwnd, IDC_BCD_EDIT_ADDTITLE);
                    std::string fw = GetCtrlTextUtf8(hwnd, IDC_BCD_COMBO_FW);
                    bool isUefi = (winpe::ToLowerAscii(fw) != "bios");

                    winpe::bootutil::BcdStore bcd;
                    if (!bcd.Open(store, true)) {
                        SetLogTextW(hwnd, Utf8ToW("[ERR] Cannot open BCD store for writing: " + store + "\r\nTip: Click 'New BCD' first if the file doesn't exist yet."));
                        break;
                    }
                    std::string driveSpec = (tgt.size() >= 2 && tgt[1] == ':') ? tgt.substr(0, 2) : "boot";
                    auto loc = winpe::bootutil::ParsePartitionSpec(driveSpec);
                    std::string newGuid;
                    if (at == 0)      newGuid = bcd.AddWindowsOrWinPeEntry(title, loc, isUefi, false, false);
                    else if (at == 1) newGuid = bcd.AddWindowsOrWinPeEntry(title, loc, isUefi, true,  false);
                    else if (at == 2) newGuid = bcd.AddVhdBootEntry(title, loc, tgt, isUefi, false);
                    else              newGuid = bcd.AddWimRamdiskBootEntry(title, loc, tgt, "\\Boot\\boot.sdi", isUefi, false);
                    bool ok = !newGuid.empty() && bcd.CommitAndClose();
                    SetLogTextW(hwnd, Utf8ToW(ok
                        ? ("[OK] Added boot entry " + newGuid + " (" + title + ") -> " + tgt)
                        : "[ERR] Failed to add entry to BCD store."));
                    if (ok) RefreshBcdMenuFromStore(hwnd, false, newGuid);
                    break;
                }
                case IDC_BCD_BTN_APPLYFLAGS: {
                    std::string store = GetCtrlTextUtf8(hwnd, IDC_BCD_EDIT_STORE);
                    std::string g = GetSelectedBcdEntryGuid(hwnd);
                    winpe::bootutil::BcdStore bcd;
                    if (!bcd.Open(store, true)) {
                        SetLogTextW(hwnd, Utf8ToW("[ERR] Could not open BCD store: " + store));
                        break;
                    }
                    std::string resolved = bcd.ResolveObjectAlias(g);
                    bcd.SetElementInt64(resolved, "250000c2", IsChecked(hwnd, IDC_BCD_CHK_LEGACYMENU) ? 0u : 1u);
                    bcd.SetElementBool(resolved,  "26000022", IsChecked(hwnd, IDC_BCD_CHK_FLAG_WINPE));
                    bcd.SetElementBool(resolved,  "16000048", IsChecked(hwnd, IDC_BCD_CHK_NOINTEG));
                    bcd.SetElementBool(resolved,  "16000049", IsChecked(hwnd, IDC_BCD_CHK_TESTSIGN));
                    bcd.SetElementBool(resolved,  "26000010", IsChecked(hwnd, IDC_BCD_CHK_DETECTHAL));
                    if (IsChecked(hwnd, IDC_BCD_CHK_SAFEBOOT)) bcd.SetElementInt64(resolved, "25000080", 0u);
                    else bcd.DeleteElement(resolved, "25000080");
                    bool ok = bcd.CommitAndClose();
                    SetLogTextW(hwnd, Utf8ToW(ok
                        ? ("[OK] Applied EasyBCD/BOOTICE quick flags to " + resolved)
                        : "[ERR] Failed writing quick flags."));
                    if (ok) RefreshBcdMenuFromStore(hwnd, false, resolved);
                    break;
                }
                case IDC_BCD_BTN_SETTIMEOUT: {
                    std::string p = GetCtrlTextUtf8(hwnd, IDC_BCD_EDIT_STORE);
                    std::string v = GetCtrlTextUtf8(hwnd, IDC_BCD_EDIT_TIMEOUT);
                    SetLogTextW(hwnd, L"");
                    winpe::bootutil::RunNativeBcdEdit({ "/store", p, "/timeout", v.empty() ? "10" : v }, [&](const std::string& l) { AppendLogW(hwnd, Utf8ToW(l)); });
                    break;
                }
                case IDC_BCD_BTN_BROWSE_WIN: {
                    auto d = BrowseFolderW(hwnd, L"Select Target Windows Directory (e.g. E:\\Windows)");
                    if (!d.empty()) SetDlgItemTextW(hwnd, IDC_BCD_EDIT_WINDIR, d.c_str());
                    break;
                }
                case IDC_BCD_BTN_BROWSE_ISO: {
                    auto d = BrowseFolderW(hwnd, L"Select Extracted ISO Root for Slim WinPE Bootloader Fallback");
                    if (!d.empty()) SetDlgItemTextW(hwnd, IDC_BCD_EDIT_ISO, d.c_str());
                    break;
                }
                case IDC_BCD_BTN_DEPLOY: {
                    winpe::bootutil::NativeBcdBootOptions bo;
                    bo.winDir          = Utf8ToW(GetCtrlTextUtf8(hwnd, IDC_BCD_EDIT_WINDIR));
                    bo.espDrive        = Utf8ToW(ExtractCleanDrive(GetCtrlTextUtf8(hwnd, IDC_BCD_COMBO_ESP)));
                    bo.isoFallbackRoot = Utf8ToW(GetCtrlTextUtf8(hwnd, IDC_BCD_EDIT_ISO));
                    bo.firmwareMode    = GetCtrlTextUtf8(hwnd, IDC_BCD_COMBO_FW);
                    bo.description     = GetCtrlTextUtf8(hwnd, IDC_BCD_EDIT_ADDTITLE);
                    if (bo.description.empty()) bo.description = "Windows OS (Studio)";
                    bo.locale          = "en-US";
                    bo.winpeMode       = IsChecked(hwnd, IDC_BCD_CHK_WINPE);
                    LaunchBgTask(hwnd, L"Running Native C++ bcdboot...", [bo](winpe::LogCallback log, winpe::ProgressCallback prog) {
                        prog(40, "Deploying UEFI/BIOS boot files & BCD store natively...");
                        bool ok = winpe::bootutil::RunNativeBcdBootWin32(bo, log);
                        prog(100, ok ? "bcdboot complete!" : "bcdboot finished with warnings.");
                        return std::make_pair(ok, ok ? "Native C++ bcdboot deployed bootloader & BCD successfully." : "Native bcdboot could not locate required boot files.");
                    });
                    break;
                }
                case IDC_BCD_BTN_SET: {
                    std::string p = GetCtrlTextUtf8(hwnd, IDC_BCD_EDIT_STORE);
                    std::string o = GetCtrlTextUtf8(hwnd, IDC_BCD_COMBO_OBJ);
                    std::string e = GetCtrlTextUtf8(hwnd, IDC_BCD_COMBO_ELEM);
                    std::string v = GetCtrlTextUtf8(hwnd, IDC_BCD_EDIT_VAL);
                    SetLogTextW(hwnd, L"");
                    winpe::bootutil::RunNativeBcdEdit({ "/store", p, "/set", o, e, v }, [&](const std::string& l) { AppendLogW(hwnd, Utf8ToW(l)); });
                    break;
                }
                case IDC_BCD_BTN_DELVAL: {
                    std::string p = GetCtrlTextUtf8(hwnd, IDC_BCD_EDIT_STORE);
                    std::string o = GetCtrlTextUtf8(hwnd, IDC_BCD_COMBO_OBJ);
                    std::string e = GetCtrlTextUtf8(hwnd, IDC_BCD_COMBO_ELEM);
                    SetLogTextW(hwnd, L"");
                    winpe::bootutil::RunNativeBcdEdit({ "/store", p, "/deletevalue", o, e }, [&](const std::string& l) { AppendLogW(hwnd, Utf8ToW(l)); });
                    break;
                }
                case IDC_BCD_BTN_CREATEOBJ: {
                    std::string p = GetCtrlTextUtf8(hwnd, IDC_BCD_EDIT_STORE);
                    std::string d = GetCtrlTextUtf8(hwnd, IDC_BCD_EDIT_VAL);
                    if (d.empty()) d = "New Windows Boot Entry";
                    SetLogTextW(hwnd, L"");
                    winpe::bootutil::RunNativeBcdEdit({ "/store", p, "/create", "/d", d, "/application", "osloader" }, [&](const std::string& l) { AppendLogW(hwnd, Utf8ToW(l)); });
                    RefreshBcdMenuFromStore(hwnd, false);
                    break;
                }
                case IDC_BCD_BTN_SETDEF: {
                    std::string p = GetCtrlTextUtf8(hwnd, IDC_BCD_EDIT_STORE);
                    std::string o = GetCtrlTextUtf8(hwnd, IDC_BCD_COMBO_OBJ);
                    SetLogTextW(hwnd, L"");
                    winpe::bootutil::RunNativeBcdEdit({ "/store", p, "/default", o }, [&](const std::string& l) { AppendLogW(hwnd, Utf8ToW(l)); });
                    RefreshBcdMenuFromStore(hwnd, false);
                    break;
                }

                // ---- TAB 3: DiskPart & VHD ----
                case IDC_DP_BTN_LIST_DISK:
                    SetLogTextW(hwnd, L"=== Native C++ diskpart: list disk ===\r\n");
                    winpe::bootutil::RunNativeDiskpart({ "list disk" }, [&](const std::string& l) { AppendLogW(hwnd, Utf8ToW(l)); });
                    break;
                case IDC_DP_BTN_LIST_VOL:
                    SetLogTextW(hwnd, L"=== Native C++ diskpart: list volume ===\r\n");
                    winpe::bootutil::RunNativeDiskpart({ "list volume" }, [&](const std::string& l) { AppendLogW(hwnd, Utf8ToW(l)); });
                    break;
                case IDC_DP_BTN_SAVE_VHD: {
                    auto f = BrowseSaveFileW(hwnd, L"Virtual Hard Disk (*.vhdx;*.vhd)\0*.vhdx;*.vhd\0", L"WinPE_Studio.vhdx", L"vhdx");
                    if (!f.empty()) SetDlgItemTextW(hwnd, IDC_DP_EDIT_VHD, f.c_str());
                    break;
                }
                case IDC_DP_BTN_CREATE_VHD: {
                    std::wstring p = Utf8ToW(GetCtrlTextUtf8(hwnd, IDC_DP_EDIT_VHD));
                    int sz = std::max(512, atoi(GetCtrlTextUtf8(hwnd, IDC_DP_EDIT_SZ).c_str()));
                    bool gpt = (SendDlgItemMessageW(hwnd, IDC_DP_COMBO_STYLE, CB_GETCURSEL, 0, 0) == 0);
                    LaunchBgTask(hwnd, L"Creating, partitioning & formatting VHDX natively...", [p, sz, gpt](winpe::LogCallback log, winpe::ProgressCallback prog) {
                        prog(45, "Running virtdisk.dll + IOCTL_DISK + fmifs.dll...");
                        auto r = winpe::bootutil::CreateAndMountBootVhdNativeWin32(p, sz, gpt, log);
                        prog(100, r.success ? "VHDX ready!" : "VHDX failed.");
                        return std::make_pair(r.success, r.success ? ("VHDX created & mounted at " + winpe::bootutil::DpWToUtf8(r.osDrive)) : r.error);
                    });
                    break;
                }
                case IDC_DP_BTN_DETACH_VHD: {
                    std::wstring p = Utf8ToW(GetCtrlTextUtf8(hwnd, IDC_DP_EDIT_VHD));
                    SetLogTextW(hwnd, L"");
                    bool ok = winpe::bootutil::DetachVhdNativeWin32(p, [&](const std::string& l) { AppendLogW(hwnd, Utf8ToW(l)); });
                    if (!ok) AppendLogW(hwnd, L"[ERR] Could not detach VHDX (ensure it is attached and run as Administrator).");
                    RefreshAllDriveCombos(hwnd);
                    break;
                }
                case IDC_DP_BTN_PRESET_LIST:
                    SetDlgItemTextW(hwnd, IDC_DP_EDIT_SCRIPT, L"list disk\r\nlist volume\r\n");
                    break;
                case IDC_DP_BTN_PRESET_GPT:
                    SetDlgItemTextW(hwnd, IDC_DP_EDIT_SCRIPT,
                        L"create vdisk file=\"C:\\gpt_raw_disk.img\" maximum=256\r\n"
                        L"convert gpt\r\n"
                        L"create partition efi size=100\r\n"
                        L"format quick fs=fat32 label=\"ESP\"\r\n"
                        L"create partition primary\r\n"
                        L"list disk\r\n");
                    break;
                case IDC_DP_BTN_PRESET_MBR:
                    SetDlgItemTextW(hwnd, IDC_DP_EDIT_SCRIPT,
                        L"create vdisk file=\"C:\\mbr_raw_disk.img\" maximum=256\r\n"
                        L"convert mbr\r\n"
                        L"create partition primary\r\n"
                        L"active\r\n"
                        L"list disk\r\n");
                    break;
                case IDC_DP_BTN_LOAD_SCRIPT: {
                    auto f = BrowseOpenFileW(hwnd, L"DiskPart Scripts (*.txt)\0*.txt\0All Files (*.*)\0*.*\0", L"Load DiskPart Script");
                    if (!f.empty()) {
                        FILE* sf = _wfopen(f.c_str(), L"rb");
                        if (sf) {
                            std::string content;
                            char b[512];
                            size_t n;
                            while ((n = fread(b, 1, sizeof(b), sf)) > 0) content.append(b, n);
                            fclose(sf);
                            SetDlgItemTextW(hwnd, IDC_DP_EDIT_SCRIPT, Utf8ToW(content).c_str());
                        }
                    }
                    break;
                }
                case IDC_DP_BTN_RUN_SCRIPT: {
                    std::string script = GetCtrlTextUtf8(hwnd, IDC_DP_EDIT_SCRIPT);
                    std::vector<std::string> lines;
                    std::string cur;
                    for (char c : script) {
                        if (c == '\n') { if (!cur.empty() && cur.back() == '\r') cur.pop_back(); lines.push_back(cur); cur.clear(); }
                        else cur.push_back(c);
                    }
                    if (!cur.empty()) lines.push_back(cur);
                    SetLogTextW(hwnd, L"=== Executing Native C++ DiskPart Script ===\r\n");
                    winpe::bootutil::RunNativeDiskpart(lines, [&](const std::string& l) { AppendLogW(hwnd, Utf8ToW(l)); });
                    break;
                }

                // ---- TAB 4: BootSect, FAT32 & WIM Tools ----
                case IDC_TL_BTN_BSBROWSE: {
                    auto f = BrowseOpenFileW(hwnd, L"Disk / Volume Images (*.img;*.vhd;*.bin)\0*.img;*.vhd;*.bin\0All Files (*.*)\0*.*\0", L"Select Disk Image");
                    if (!f.empty()) SetDlgItemTextW(hwnd, IDC_TL_COMBO_BSTARGET, f.c_str());
                    break;
                }
                case IDC_TL_BTN_BSRUN: {
                    std::string tgt = ExtractCleanDrive(GetCtrlTextUtf8(hwnd, IDC_TL_COMBO_BSTARGET));
                    bool mbr = IsChecked(hwnd, IDC_TL_CHK_BSMBR);
                    std::string out;
                    bool ok = winpe::bootutil::ApplyBootsectNt60(tgt, mbr, out);
                    SetLogTextW(hwnd, Utf8ToW(std::string(ok ? "[OK] " : "[ERR] ") + out));
                    break;
                }
                case IDC_TL_BTN_FATSAVE: {
                    auto f = BrowseSaveFileW(hwnd, L"FAT32 ESP Image (*.img)\0*.img\0All Files (*.*)\0*.*\0", L"uefi_esp_100mb.img", L"img");
                    if (!f.empty()) SetDlgItemTextW(hwnd, IDC_TL_EDIT_FATIMG, f.c_str());
                    break;
                }
                case IDC_TL_BTN_FATRUN: {
                    std::string img = GetCtrlTextUtf8(hwnd, IDC_TL_EDIT_FATIMG);
                    uint64_t mb = (uint64_t)std::max(34, atoi(GetCtrlTextUtf8(hwnd, IDC_TL_EDIT_FATSZ).c_str()));
                    std::string lab = GetCtrlTextUtf8(hwnd, IDC_TL_EDIT_FATLAB);
                    LaunchBgTask(hwnd, L"Formatting UEFI FAT32 ESP image natively in pure C++...", [img, mb, lab](winpe::LogCallback log, winpe::ProgressCallback prog) {
                        prog(50, "Writing BPB, FSInfo, dual FAT32 tables & root directory...");
                        winpe::bootutil::Fat32Volume fat;
                        bool ok = fat.FormatImageFile(img, mb * 2048ULL, lab.empty() ? "ESP" : lab);
                        if (ok) {
                            fat.MkdirP("/EFI/Boot");
                            fat.MkdirP("/EFI/Microsoft/Boot");
                            fat.Close();
                            log("[OK] Created pure C++ FAT32 ESP image: " + img + " (" + std::to_string(mb) + " MB, label=" + lab + ")");
                        }
                        prog(100, ok ? "FAT32 ESP ready!" : "FAT32 format failed.");
                        return std::make_pair(ok, ok ? ("Formatted UEFI FAT32 image: " + img) : "FAT32 image formatting failed.");
                    });
                    break;
                }
                case IDC_TL_BTN_WIMBROWSE: {
                    auto f = BrowseOpenFileW(hwnd, L"WIM / ESD Images (*.wim;*.esd)\0*.wim;*.esd\0All Files (*.*)\0*.*\0", L"Select WIM/ESD File");
                    if (!f.empty()) SetDlgItemTextW(hwnd, IDC_TL_EDIT_WIMSRC, f.c_str());
                    break;
                }
                case IDC_TL_BTN_WIMDSTBROWSE: {
                    auto d = BrowseFolderW(hwnd, L"Select Destination Folder for WIM Apply");
                    if (!d.empty()) SetDlgItemTextW(hwnd, IDC_TL_EDIT_WIMDST, d.c_str());
                    break;
                }
                case IDC_TL_BTN_WIMINSPECT: {
                    std::string src = GetCtrlTextUtf8(hwnd, IDC_TL_EDIT_WIMSRC);
                    auto info = winpe::ParseWimFile(src.c_str());
                    auto prof = winpe::InspectWinPeTargetOrSource(src, 1);
                    SetLogTextW(hwnd, Utf8ToW(winpe::BuildSmallSizeExplanation(info.valid ? &info : nullptr, &prof)));
                    break;
                }
                case IDC_TL_BTN_WIMAPPLY: {
                    std::wstring src = Utf8ToW(GetCtrlTextUtf8(hwnd, IDC_TL_EDIT_WIMSRC));
                    std::wstring dst = Utf8ToW(GetCtrlTextUtf8(hwnd, IDC_TL_EDIT_WIMDST));
                    int idx = std::max(1, atoi(GetCtrlTextUtf8(hwnd, IDC_TL_EDIT_WIMIDX).c_str()));
                    LaunchBgTask(hwnd, L"Applying WIM image natively via wimgapi.dll...", [src, dst, idx](winpe::LogCallback log, winpe::ProgressCallback prog) {
                        bool ok = winpe::bootutil::ApplyWimNativeWin32(src, idx, dst, log, prog, 5, 100);
                        prog(100, ok ? "WIM applied!" : "WIM apply failed.");
                        return std::make_pair(ok, ok ? "WIM image applied natively via wimgapi.dll." : "wimgapi.dll apply failed.");
                    });
                    break;
                }
            }
            return 0;
        }

        case WM_APP_LOG: {
            std::wstring* s = (std::wstring*)lp;
            if (s) { AppendLogW(hwnd, *s); delete s; }
            return 0;
        }
        case WM_APP_PROGRESS: {
            SendDlgItemMessageW(hwnd, IDC_PROGRESS, PBM_SETPOS, wp, 0);
            std::wstring* s = (std::wstring*)lp;
            if (s) { SetDlgItemTextW(hwnd, IDC_STATUS_LABEL, s->c_str()); delete s; }
            return 0;
        }
        case WM_APP_DONE: {
            g_app.busy = false;
            RefreshAllDriveCombos(hwnd);
            UpdateReadinessLights(hwnd);
            std::wstring* s = (std::wstring*)lp;
            if (s) {
                SetDlgItemTextW(hwnd, IDC_STATUS_LABEL, s->c_str());
                MessageBoxW(hwnd, s->c_str(), WPP_APP_TITLE, MB_OK | (wp ? MB_ICONINFORMATION : MB_ICONERROR));
                delete s;
            }
            return 0;
        }

        case WM_DESTROY:
            PostQuitMessage(0);
            return 0;
    }
    return DefWindowProcW(hwnd, msg, wp, lp);
}

// ============================================================================
// Screenshot Capture & Self-Test Suite
// ============================================================================
static int GetPngEncoderClsid(CLSID* pClsid) {
    UINT num = 0, size = 0;
    Gdiplus::GetImageEncodersSize(&num, &size);
    if (size == 0) return -1;
    std::vector<uint8_t> buf(size);
    auto* pInfo = (Gdiplus::ImageCodecInfo*)buf.data();
    Gdiplus::GetImageEncoders(num, size, pInfo);
    for (UINT i = 0; i < num; i++) {
        if (wcscmp(pInfo[i].MimeType, L"image/png") == 0) { *pClsid = pInfo[i].Clsid; return (int)i; }
    }
    return -1;
}

static bool CaptureWindowToPng(HWND hwnd, const wchar_t* outPng) {
    SetForegroundWindow(hwnd);
    BringWindowToTop(hwnd);
    RedrawWindow(hwnd, NULL, NULL, RDW_INVALIDATE | RDW_UPDATENOW | RDW_ALLCHILDREN);
    Sleep(150);

    RECT rc;
    GetWindowRect(hwnd, &rc);
    int w = rc.right - rc.left;
    int h = rc.bottom - rc.top;
    HDC hScr = GetDC(NULL);
    HDC hMem = CreateCompatibleDC(hScr);
    HBITMAP hBmp = CreateCompatibleBitmap(hScr, w, h);
    HGDIOBJ old = SelectObject(hMem, hBmp);
    // Try PW_RENDERFULLCONTENT (Win8.1+), else PrintWindow(0), else direct screen BitBlt
    if (!PrintWindow(hwnd, hMem, 2)) {
        if (!PrintWindow(hwnd, hMem, 0)) {
            BitBlt(hMem, 0, 0, w, h, hScr, rc.left, rc.top, SRCCOPY);
        }
    }
    SelectObject(hMem, old);

    CLSID pngClsid;
    bool ok = false;
    if (GetPngEncoderClsid(&pngClsid) >= 0) {
        Gdiplus::Bitmap bmp(hBmp, NULL);
        ok = (bmp.Save(outPng, &pngClsid, NULL) == Gdiplus::Ok);
    }
    DeleteObject(hBmp);
    DeleteDC(hMem);
    ReleaseDC(NULL, hScr);
    return ok;
}

static int RunSelfTest() {
    printf("BootDeck v%s self-test\n", WPP_VERSION_STR);
    if (kEmbeddedPersistSvcSize < 1024 || kEmbeddedPersistSvcData[0] != 'M' || kEmbeddedPersistSvcData[1] != 'Z' ||
        kEmbeddedPersistSvc32Size < 1024 || kEmbeddedPersistSvc32Data[0] != 'M' || kEmbeddedPersistSvc32Data[1] != 'Z') {
        printf("[FAIL] Embedded WinPEPersistSvc x64/x86 invalid\n");
        return 1;
    }
    printf("[PASS] Embedded WinPEPersistSvc payloads: x64=%zu B, x86=%zu B\n",
           kEmbeddedPersistSvcSize, kEmbeddedPersistSvc32Size);

    if (winpe::ClassifyWinPeGeneration(6, 1, 7601) != winpe::WinPeGeneration::Win7_PE3 ||
        winpe::ClassifyWinPeGeneration(6, 2, 9200) != winpe::WinPeGeneration::Win8_PE4 ||
        winpe::ClassifyWinPeGeneration(6, 3, 9600) != winpe::WinPeGeneration::Win81_PE5 ||
        winpe::ClassifyWinPeGeneration(10, 0, 19041) != winpe::WinPeGeneration::Win10_PE10 ||
        winpe::ClassifyWinPeGeneration(10, 0, 22000) != winpe::WinPeGeneration::Win11_PE11) {
        printf("[FAIL] WinPE 7-11 generation classification mismatch\n");
        return 1;
    }
    printf("[PASS] WinPE 7 / 8 / 8.1 / 10 / 11 generation classifier verified\n");

    // Verify WinNTSetup beginner unattend.xml generator
    winpe::winnt::WinNtSetupOptions wo;
    wo.localUsername = "BootDeckUser";
    wo.computerName  = "WIN11-BOOTDECK";
    std::string xml = winpe::winnt::BuildBeginnerUnattendXml(wo, false);
    if (xml.find("BootDeckUser") == std::string::npos || xml.find("HideOnlineAccountScreens") == std::string::npos) {
        printf("[FAIL] WinNTSetup unattend.xml generator mismatch\n");
        return 1;
    }
    printf("[PASS] WinNTSetup unattend.xml generator verified (%zu bytes)\n", xml.size());

    // Verify pure C++ GPT + FAT32 + regf BCD + BCD device encoders
    auto bcdBytes = winpe::bootutil::BuildEmptyBcdHiveBytes();
    if (bcdBytes.size() != 8192 || memcmp(bcdBytes.data(), "regf", 4) != 0) {
        printf("[FAIL] Pure C++ regf BCD builder mismatch\n");
        return 1;
    }
    wchar_t tmpDirW[MAX_PATH] = {};
    GetTempPathW(MAX_PATH, tmpDirW);
    std::string tmpBase = WToUtf8(tmpDirW) + "bootdeck_selftest_";
    std::string gptFile = tmpBase + "gpt.img";
    std::vector<winpe::bootutil::GptPartSpec> parts = {
        { winpe::bootutil::kGuidTypeEfiSystem, "22334455-6677-8899-aabb-ccddeeff0001", 2048, 84047, 0, "ESP" },
        { winpe::bootutil::kGuidTypeBasicData, "33445566-7788-99aa-bbcc-ddeeff000002", 84048, 120000, 0, "WinPEDisk" }
    };
    bool gptOk = winpe::bootutil::WriteGptToFile(gptFile, 131072, "11223344-5566-7788-99aa-bbccddeeff01", parts);
    auto lay = winpe::bootutil::ReadDiskLayoutFromFile(gptFile);
    DeleteFileA(gptFile.c_str());
    if (!gptOk || !lay.valid || !lay.isGpt || lay.partitions.size() != 2) {
        printf("[FAIL] Pure C++ GPT round-trip failed\n");
        return 1;
    }
    std::string fatFile = tmpBase + "esp.fat32";
    winpe::bootutil::Fat32Volume fat;
    const std::string payload = "MZ_BOOTDECK_FAT32_LFN_TEST";
    std::vector<uint8_t> rb;
    bool fatOk = fat.FormatImageFile(fatFile, 70000, "ESP") &&
                 fat.MkdirP("/EFI/Microsoft/Boot") &&
                 fat.WriteFile("/EFI/Microsoft/Boot/bootmgfw.efi", (const uint8_t*)payload.data(), payload.size());
    fat.Close();
    winpe::bootutil::Fat32Volume fatR;
    fatOk = fatOk && fatR.OpenExisting(fatFile) && fatR.ReadFile("/EFI/Microsoft/Boot/bootmgfw.efi", rb) &&
            std::string(rb.begin(), rb.end()) == payload;
    fatR.Close();
    DeleteFileA(fatFile.c_str());
    if (!fatOk) {
        printf("[FAIL] Pure C++ FAT32 LFN round-trip failed\n");
        return 1;
    }

    // Verify EasyBCD / BOOTICE VHDX & WIM RAMDisk binary BCD device encoders + Menu Manager
    winpe::bootutil::BcdPartitionLocator demoLoc{ true, true, "11223344-5566-7788-99aa-bbccddeeff01", "33445566-7788-99aa-bbcc-ddeeff000002", 0, 0 };
    auto vhdDev = winpe::bootutil::BuildVhdBcdDevice(demoLoc, "E:\\Windows11_ToGo.vhdx");
    auto wimDev = winpe::bootutil::BuildRamdiskBcdDevice(demoLoc, "E:\\sources\\boot.wim");
    std::string vhdDesc = winpe::bootutil::DescribeBcdDeviceBytes(vhdDev.data(), vhdDev.size());
    std::string wimDesc = winpe::bootutil::DescribeBcdDeviceBytes(wimDev.data(), wimDev.size());
    if (vhdDesc.find("vhd=[host]\\Windows11_ToGo.vhdx") == std::string::npos ||
        wimDesc.find("ramdisk=[host]\\sources\\boot.wim") == std::string::npos) {
        printf("[FAIL] EasyBCD VHD/RAMDisk BCD device encoder mismatch (%s | %s)\n", vhdDesc.c_str(), wimDesc.c_str());
        return 1;
    }
    // Verify WinNTSetup Boot-Only readiness check
    auto boLights = winpe::winnt::EvaluateWinNtReadinessWin32("", "", "", false, true);
    if (boLights.sourceLight != 2) {
        printf("[FAIL] WinNTSetup Boot-Only readiness check mismatch\n");
        return 1;
    }
    printf("[PASS] Pure C++ boot/disk utils + EasyBCD/BOOTICE + WinNTSetup Boot-Only verified\n");
    printf("ALL SELF-TESTS PASSED.\n");
    return 0;
}

static void AttachCliStdio() {
    HANDLE hOut = GetStdHandle(STD_OUTPUT_HANDLE);
    DWORD ftype = (hOut && hOut != INVALID_HANDLE_VALUE) ? GetFileType(hOut) : FILE_TYPE_UNKNOWN;
    if (ftype == FILE_TYPE_DISK || ftype == FILE_TYPE_PIPE) {
        int fd = _open_osfhandle((intptr_t)hOut, _O_TEXT);
        if (fd != -1) {
            _dup2(fd, _fileno(stdout));
            setvbuf(stdout, NULL, _IONBF, 0);
        }
        HANDLE hErr = GetStdHandle(STD_ERROR_HANDLE);
        DWORD etype = (hErr && hErr != INVALID_HANDLE_VALUE) ? GetFileType(hErr) : FILE_TYPE_UNKNOWN;
        if (etype == FILE_TYPE_DISK || etype == FILE_TYPE_PIPE) {
            int efd = _open_osfhandle((intptr_t)hErr, _O_TEXT);
            if (efd != -1) {
                _dup2(efd, _fileno(stderr));
                setvbuf(stderr, NULL, _IONBF, 0);
            }
        }
        return;
    }
    if (AttachConsole(ATTACH_PARENT_PROCESS)) {
        freopen("CONOUT$", "w", stdout);
        freopen("CONOUT$", "w", stderr);
    }
}

static bool RunLiveGuiSmokeTests(HWND hwnd, const std::wstring& reportPath) {
    auto pump = []() {
        MSG m;
        while (PeekMessageW(&m, NULL, 0, 0, PM_REMOVE)) { TranslateMessage(&m); DispatchMessageW(&m); }
    };
    auto click = [&](int id) {
        SendMessageW(hwnd, WM_COMMAND, MAKEWPARAM(id, BN_CLICKED), (LPARAM)GetDlgItem(hwnd, id));
        pump();
    };
    std::string rpt = "=== BootDeck v" WPP_VERSION_STR " Live Win32 GUI Functional Smoke Test ===\r\n";
    int pass = 0, fail = 0;
    auto assertLog = [&](const char* name, const char* needle) {
        std::string txt = GetCtrlTextUtf8(hwnd, IDC_LOG_EDIT);
        bool ok = (txt.find(needle) != std::string::npos);
        if (ok) { ++pass; rpt += std::string("  [PASS] ") + name + "\r\n"; }
        else    { ++fail; rpt += std::string("  [FAIL] ") + name + " (missing '" + needle + "', got: " + txt.substr(0, 140) + ")\r\n"; }
    };

    // Tab 0: WinPE Persistent
    SwitchToTab(hwnd, 0); pump();
    click(IDC_BTN_WHY255);
    assertLog("Tab 1 (WinPE): Why 255 MB? Info button", "HBCD_PE");

    // Tab 1: WinNTSetup OS + Boot-Only
    SwitchToTab(hwnd, 1); pump();
    click(IDC_WN_BTN_PREVIEW_XML);
    assertLog("Tab 2 (WinNTSetup): Preview Unattend.xml button", "WIN-BOOTDECK");
    SendDlgItemMessageW(hwnd, IDC_WN_CHK_BOOTONLY, BM_SETCHECK, BST_CHECKED, 0);
    click(IDC_WN_CHK_BOOTONLY);
    click(IDC_WN_BTN_CHECK_READY);
    assertLog("Tab 2 (WinNTSetup): Boot-Only Readiness Check (Source=GREEN)", "Boot-Only mode");
    SendDlgItemMessageW(hwnd, IDC_WN_CHK_BOOTONLY, BM_SETCHECK, BST_UNCHECKED, 0);

    // Tab 2: EasyBCD & BOOTICE BCD Studio
    SwitchToTab(hwnd, 2); pump();
    wchar_t tmpW[MAX_PATH] = {};
    GetTempPathW(MAX_PATH, tmpW);
    std::wstring testBcdW = std::wstring(tmpW) + L"bootdeck_gui_smoke_BCD";
    DeleteFileW(testBcdW.c_str());
    SetDlgItemTextW(hwnd, IDC_BCD_EDIT_STORE, testBcdW.c_str());
    click(IDC_BCD_BTN_CREATESTORE);
    assertLog("Tab 3 (BCD Studio): New BCD (regf hive synthesis)", "[OK] Created new BCD store");

    // Add Windows entry
    SendDlgItemMessageW(hwnd, IDC_BCD_COMBO_ADDTYPE, CB_SETCURSEL, 0, 0);
    SetDlgItemTextW(hwnd, IDC_BCD_EDIT_ADDTGT, L"C:");
    SetDlgItemTextW(hwnd, IDC_BCD_EDIT_ADDTITLE, L"BootDeck Win11 OS");
    click(IDC_BCD_BTN_ADDENTRY);
    assertLog("Tab 3 (BCD Studio): + Add Windows OS Entry", "[OK] Added boot entry");

    // Add Native VHDX entry
    SendDlgItemMessageW(hwnd, IDC_BCD_COMBO_ADDTYPE, CB_SETCURSEL, 2, 0);
    SetDlgItemTextW(hwnd, IDC_BCD_EDIT_ADDTGT, L"C:\\Windows11_ToGo.vhdx");
    SetDlgItemTextW(hwnd, IDC_BCD_EDIT_ADDTITLE, L"BootDeck VHDX");
    click(IDC_BCD_BTN_ADDENTRY);
    assertLog("Tab 3 (BCD Studio): + Add VHDX Native Boot Entry", "[OK] Added boot entry");

    // Add WIM RAMDisk entry
    SendDlgItemMessageW(hwnd, IDC_BCD_COMBO_ADDTYPE, CB_SETCURSEL, 3, 0);
    SetDlgItemTextW(hwnd, IDC_BCD_EDIT_ADDTGT, L"C:\\sources\\boot.wim");
    SetDlgItemTextW(hwnd, IDC_BCD_EDIT_ADDTITLE, L"BootDeck WIM RAMDisk");
    click(IDC_BCD_BTN_ADDENTRY);
    assertLog("Tab 3 (BCD Studio): + Add WIM RAMDisk Entry", "[OK] Added boot entry");

    // Load Menu, Move Up (from index 1 -> 0), Move Down (0 -> 1), Clone, Apply Quick Flags, Timeout, Enum All, UEFI NVRAM
    click(IDC_BCD_BTN_LOAD_MENU);
    assertLog("Tab 3 (BCD Studio): Load Menu lists 3 entries", "Entries: 3");
    SendDlgItemMessageW(hwnd, IDC_BCD_COMBO_ENTRIES, CB_SETCURSEL, 1, 0);
    click(IDC_BCD_BTN_MOVEUP);
    assertLog("Tab 3 (BCD Studio): Move Up button (idx 1 -> 0)", "Moved entry");
    click(IDC_BCD_BTN_MOVEDOWN);
    assertLog("Tab 3 (BCD Studio): Move Down button (idx 0 -> 1)", "Moved entry");
    click(IDC_BCD_BTN_CLONE);
    assertLog("Tab 3 (BCD Studio): Clone Entry button", "[OK] Cloned");
    SendDlgItemMessageW(hwnd, IDC_BCD_CHK_LEGACYMENU, BM_SETCHECK, BST_CHECKED, 0);
    SendDlgItemMessageW(hwnd, IDC_BCD_CHK_NOINTEG,    BM_SETCHECK, BST_CHECKED, 0);
    click(IDC_BCD_BTN_APPLYFLAGS);
    assertLog("Tab 3 (BCD Studio): Apply Quick Flags (Legacy F8 + NoIntegrity)", "[OK] Applied EasyBCD/BOOTICE quick flags");
    SetDlgItemTextW(hwnd, IDC_BCD_EDIT_TIMEOUT, L"15");
    click(IDC_BCD_BTN_SETTIMEOUT);
    assertLog("Tab 3 (BCD Studio): Save Timeout (15s)", "timeout = 15");
    click(IDC_BCD_BTN_ENUM);
    assertLog("Tab 3 (BCD Studio): Enum All decodes VHDX + RAMDisk + Legacy (F8)", "vhd=[host]\\Windows11_ToGo.vhdx");
    assertLog("Tab 3 (BCD Studio): Enum All decodes WIM RAMDisk", "ramdisk=[host]\\sources\\boot.wim");
    click(IDC_BCD_BTN_UEFI_NVRAM);
    assertLog("Tab 3 (BCD Studio): UEFI NVRAM Live Inspector", "UEFI NVRAM");
    DeleteFileW(testBcdW.c_str());

    // Tab 3: DiskPart & VHD
    SwitchToTab(hwnd, 3); pump();
    click(IDC_DP_BTN_LIST_DISK);
    assertLog("Tab 4 (DiskPart): List Physical Disks (live Win32 IOCTL)", "Disk 0");
    click(IDC_DP_BTN_LIST_VOL);
    assertLog("Tab 4 (DiskPart): List Volumes (live Win32)", "NTFS");
    click(IDC_DP_BTN_PRESET_LIST);
    click(IDC_DP_BTN_RUN_SCRIPT);
    assertLog("Tab 4 (DiskPart): Run DiskPart Script", "Disk 0");

    // Tab 4: BootSect & Tools
    SwitchToTab(hwnd, 4); pump();
    SetDlgItemTextW(hwnd, IDC_TL_COMBO_BSTARGET, L"C:");
    SendDlgItemMessageW(hwnd, IDC_TL_CHK_BSMBR, BM_SETCHECK, BST_UNCHECKED, 0);
    // Verify Tab 5 renders & controls exist cleanly
    bool tab5Ok = (GetDlgItem(hwnd, IDC_TL_BTN_BSRUN) != NULL &&
                   GetDlgItem(hwnd, IDC_TL_BTN_FATRUN) != NULL &&
                   GetDlgItem(hwnd, IDC_TL_BTN_WIMAPPLY) != NULL);
    if (tab5Ok) { ++pass; rpt += "  [PASS] Tab 5 (BootSect/FAT32/WIM): All tool controls live\r\n"; }
    else        { ++fail; rpt += "  [FAIL] Tab 5 controls missing\r\n"; }

    rpt += "\r\nGUI Smoke Summary: " + std::to_string(pass) + " PASS / " + std::to_string(fail) + " FAIL\r\n";
    FILE* f = _wfopen(reportPath.c_str(), L"wb");
    if (f) { fwrite(rpt.data(), 1, rpt.size(), f); fclose(f); }
    return fail == 0;
}

int WINAPI wWinMain(HINSTANCE hInst, HINSTANCE, LPWSTR, int nCmdShow) {
    int argc = 0;
    LPWSTR* argv = CommandLineToArgvW(GetCommandLineW(), &argc);

    std::wstring shotPath, shotAllDir, guiSmokePath;
    int shotTab = 0;
    for (int i = 1; i < argc; i++) {
        if (_wcsicmp(argv[i], L"--version") == 0) {
            AttachCliStdio();
            printf("BootDeck %s\n", WPP_VERSION_STR);
            if (argv) LocalFree(argv);
            return 0;
        } else if (_wcsicmp(argv[i], L"--self-test") == 0) {
            AttachCliStdio();
            int rc = RunSelfTest();
            if (argv) LocalFree(argv);
            return rc;
        } else if (_wcsicmp(argv[i], L"--bcdedit") == 0) {
            AttachCliStdio();
            std::vector<std::string> sub;
            for (int j = i + 1; j < argc; ++j) sub.push_back(WToUtf8(argv[j]));
            int rc = winpe::bootutil::RunNativeBcdEdit(sub, [](const std::string& l) { printf("%s\n", l.c_str()); });
            if (argv) LocalFree(argv);
            return rc;
        } else if (_wcsicmp(argv[i], L"--bcdboot") == 0 && i + 1 < argc) {
            AttachCliStdio();
            winpe::bootutil::NativeBcdBootOptions bopt;
            bopt.winDir = argv[i + 1];
            for (int j = i + 2; j < argc; ++j) {
                if (_wcsicmp(argv[j], L"/s") == 0 && j + 1 < argc) bopt.espDrive = argv[++j];
                else if (_wcsicmp(argv[j], L"/f") == 0 && j + 1 < argc) bopt.firmwareMode = WToUtf8(argv[++j]);
                else if (_wcsicmp(argv[j], L"/l") == 0 && j + 1 < argc) bopt.locale = WToUtf8(argv[++j]);
                else if (_wcsicmp(argv[j], L"/d") == 0 && j + 1 < argc) bopt.description = WToUtf8(argv[++j]);
                else if (_wcsicmp(argv[j], L"/iso") == 0 && j + 1 < argc) bopt.isoFallbackRoot = argv[++j];
            }
            if (bopt.espDrive.empty() && bopt.winDir.size() >= 2) bopt.espDrive = bopt.winDir.substr(0, 2);
            bool ok = winpe::bootutil::RunNativeBcdBootWin32(bopt, [](const std::string& l) { printf("%s\n", l.c_str()); });
            if (argv) LocalFree(argv);
            return ok ? 0 : 1;
        } else if (_wcsicmp(argv[i], L"--boot-only") == 0 && i + 2 < argc) {
            AttachCliStdio();
            winpe::winnt::WinNtSetupOptions wo;
            wo.bootOnly     = true;
            wo.installDrive = WToUtf8(argv[i + 1]);
            wo.bootDrive    = WToUtf8(argv[i + 2]);
            if (i + 3 < argc) wo.firmwareMode = WToUtf8(argv[i + 3]);
            auto res = winpe::winnt::ExecuteWinNtSetupWin32(
                wo, [](const std::string& l) { printf("%s\n", l.c_str()); }, nullptr);
            printf("%s\n", res.summary.c_str());
            if (argv) LocalFree(argv);
            return res.success ? 0 : 1;
        } else if (_wcsicmp(argv[i], L"--diskpart") == 0) {
            AttachCliStdio();
            std::vector<std::string> lines;
            for (int j = i + 1; j < argc; ++j) {
                if ((_wcsicmp(argv[j], L"/s") == 0 || _wcsicmp(argv[j], L"-s") == 0) && j + 1 < argc) {
                    FILE* sf = _wfopen(argv[++j], L"r");
                    if (sf) { char buf[512]; while (fgets(buf, sizeof(buf), sf)) lines.push_back(buf); fclose(sf); }
                } else if ((_wcsicmp(argv[j], L"-c") == 0 || _wcsicmp(argv[j], L"/c") == 0) && j + 1 < argc) {
                    std::string s = WToUtf8(argv[++j]), cur;
                    for (char ch : s) {
                        if (ch == ';' || ch == '\n') { if (!cur.empty()) { lines.push_back(cur); cur.clear(); } }
                        else cur.push_back(ch);
                    }
                    if (!cur.empty()) lines.push_back(cur);
                }
            }
            if (lines.empty()) lines.push_back("list disk");
            int rc = winpe::bootutil::RunNativeDiskpart(lines, [](const std::string& l) { printf("%s\n", l.c_str()); });
            if (argv) LocalFree(argv);
            return rc;
        } else if (_wcsicmp(argv[i], L"--bootsect") == 0 && i + 1 < argc) {
            AttachCliStdio();
            std::string target; bool mbr = false;
            for (int j = i + 1; j < argc; ++j) {
                std::string lo = winpe::ToLowerAscii(WToUtf8(argv[j]));
                if (lo == "/mbr" || lo == "--mbr") mbr = true;
                else if (lo == "/nt60" || lo == "/nt52") continue;
                else target = WToUtf8(argv[j]);
            }
            std::string out;
            bool ok = winpe::bootutil::ApplyBootsectNt60(target, mbr, out);
            printf("%s\n", out.c_str());
            if (argv) LocalFree(argv);
            return ok ? 0 : 1;
        } else if (_wcsicmp(argv[i], L"--mkfat32") == 0 && i + 2 < argc) {
            AttachCliStdio();
            std::string outImg = WToUtf8(argv[i + 1]);
            uint64_t mb = (uint64_t)std::max(34, _wtoi(argv[i + 2]));
            std::string lab = (i + 3 < argc) ? WToUtf8(argv[i + 3]) : "ESP";
            winpe::bootutil::Fat32Volume fat;
            bool ok = fat.FormatImageFile(outImg, mb * 2048ULL, lab);
            printf("%s\n", ok ? "[OK] Formatted FAT32 image" : "[ERR] FAT32 format failed");
            if (argv) LocalFree(argv);
            return ok ? 0 : 1;
        } else if (_wcsicmp(argv[i], L"--apply-wim") == 0 && i + 3 < argc) {
            AttachCliStdio();
            int lastReported = -25;
            bool ok = winpe::bootutil::ApplyWimNativeWin32(
                argv[i + 1], _wtoi(argv[i + 2]), argv[i + 3],
                [](const std::string& l) { printf("%s\n", l.c_str()); },
                [&](int pct, const std::string& msg) {
                    if (pct >= lastReported + 25 || pct == 100) {
                        lastReported = pct;
                        printf("[%3d%%] %s\n", pct, msg.c_str());
                    }
                }, 0, 100);
            if (argv) LocalFree(argv);
            return ok ? 0 : 1;
        } else if (_wcsicmp(argv[i], L"--deploy-wim") == 0 && i + 2 < argc) {
            AttachCliStdio();
            winpe::PatchOptions o;
            o.targetMode = winpe::InstallTargetMode::ApplyToPartition;
            o.sourcePath = WToUtf8(argv[i + 1]);
            o.targetPath = WToUtf8(argv[i + 2]);
            if (i + 3 < argc && argv[i + 3][0] != L'-') o.espDrive = WToUtf8(argv[i + 3]);
            int lastReported = -20;
            auto res = winpe::ExecuteInstallAndPatch(
                o,
                [](const std::string& l) { printf("%s\n", l.c_str()); },
                [&](int pct, const std::string& msg) {
                    if (pct >= lastReported + 20 || pct == 100) {
                        lastReported = pct;
                        printf("[%3d%%] %s\n", pct, msg.c_str());
                    }
                });
            printf("SUMMARY: %s\n", res.summary.c_str());
            if (argv) LocalFree(argv);
            return res.success ? 0 : 1;
        } else if (_wcsicmp(argv[i], L"--inspect") == 0 && i + 1 < argc) {
            AttachCliStdio();
            std::string p = WToUtf8(argv[++i]);
            auto info = winpe::ParseWimFile(p.c_str());
            auto prof = winpe::InspectWinPeTargetOrSource(p, 1);
            printf("%s\n", winpe::BuildSmallSizeExplanation(info.valid ? &info : nullptr, &prof).c_str());
            if (argv) LocalFree(argv);
            return info.valid ? 0 : 1;
        } else if (_wcsicmp(argv[i], L"--patch") == 0 && i + 1 < argc) {
            AttachCliStdio();
            winpe::PatchOptions o;
            o.targetMode = winpe::InstallTargetMode::PatchExistingDir;
            o.targetPath = WToUtf8(argv[++i]);
            auto res = winpe::ExecuteInstallAndPatch(o, [](const std::string& l) { printf("%s\n", l.c_str()); }, nullptr);
            if (argv) LocalFree(argv);
            return res.success ? 0 : 1;
        } else if (_wcsicmp(argv[i], L"--audit") == 0 && i + 1 < argc) {
            AttachCliStdio();
            auto items = winpe::AuditInstalledTarget(WToUtf8(argv[++i]), true);
            int fail = 0;
            for (const auto& it : items) {
                printf("[%s] %s - %s\n", it.passed ? "PASS" : "FAIL", it.name.c_str(), it.detail.c_str());
                if (!it.passed) fail++;
            }
            if (argv) LocalFree(argv);
            return fail == 0 ? 0 : 1;
        } else if (_wcsicmp(argv[i], L"--shot") == 0 && i + 1 < argc) {
            shotPath = argv[++i];
            if (i + 1 < argc && argv[i + 1][0] >= L'0' && argv[i + 1][0] <= L'4') shotTab = _wtoi(argv[++i]);
        } else if (_wcsicmp(argv[i], L"--shot-all") == 0 && i + 1 < argc) {
            shotAllDir = argv[++i];
        } else if (_wcsicmp(argv[i], L"--gui-smoke") == 0 && i + 1 < argc) {
            guiSmokePath = argv[++i];
        }
    }
    if (argv) LocalFree(argv);

    INITCOMMONCONTROLSEX icc = { sizeof(icc), ICC_WIN95_CLASSES | ICC_PROGRESS_CLASS };
    InitCommonControlsEx(&icc);
    CoInitializeEx(NULL, COINIT_APARTMENTTHREADED);

    Gdiplus::GdiplusStartupInput gsi;
    Gdiplus::GdiplusStartup(&g_app.gdipToken, &gsi, NULL);

    HICON hBigIcon = (HICON)LoadImageW(hInst, MAKEINTRESOURCEW(1), IMAGE_ICON, 48, 48, LR_DEFAULTCOLOR);
    HICON hSmlIcon = (HICON)LoadImageW(hInst, MAKEINTRESOURCEW(1), IMAGE_ICON, 16, 16, LR_DEFAULTCOLOR);
    g_app.hAppIcon = hBigIcon ? hBigIcon : LoadIconW(NULL, IDI_SHIELD);

    WNDCLASSEXW wc = {};
    wc.cbSize        = sizeof(wc);
    wc.style         = CS_HREDRAW | CS_VREDRAW;
    wc.lpfnWndProc   = MainWndProc;
    wc.hInstance     = hInst;
    wc.hCursor       = LoadCursorW(NULL, IDC_ARROW);
    wc.hIcon         = g_app.hAppIcon;
    wc.hIconSm       = hSmlIcon ? hSmlIcon : g_app.hAppIcon;
    wc.hbrBackground = (HBRUSH)(COLOR_WINDOW + 1);
    wc.lpszClassName = L"BootDeckMainWnd";
    RegisterClassExW(&wc);

    DWORD style = WS_OVERLAPPED | WS_CAPTION | WS_SYSMENU | WS_MINIMIZEBOX;
    RECT wr = { 0, 0, kWinW, kWinH };
    AdjustWindowRect(&wr, style, FALSE);

    HWND hwnd = CreateWindowExW(
        0, wc.lpszClassName, L"BootDeck", style,
        CW_USEDEFAULT, CW_USEDEFAULT,
        wr.right - wr.left, wr.bottom - wr.top,
        NULL, NULL, hInst, NULL);
    if (!hwnd) return 1;

    ShowWindow(hwnd, nCmdShow);
    UpdateWindow(hwnd);

    if (!guiSmokePath.empty()) {
        bool ok = RunLiveGuiSmokeTests(hwnd, guiSmokePath);
        DestroyWindow(hwnd);
        Gdiplus::GdiplusShutdown(g_app.gdipToken);
        CoUninitialize();
        return ok ? 0 : 1;
    }

    // Populate clean realistic demo state when taking automated showcase screenshots
    auto populateDemo = [&]() {
        SetDlgItemTextW(hwnd, IDC_EDIT_SRC, L"D:\\HBCD_PE_x64\\sources\\boot.wim");
        SetDlgItemTextW(hwnd, IDC_COMBO_TARGET, L"E:\\  [WinPEDisk | NTFS | 28.4 GB free / 32.0 GB]");
        g_app.peLights = { 2, "Ready", 2, "Ready", 2, "Ready" };
        SetDlgItemTextW(hwnd, IDC_WN_EDIT_SRC, L"D:\\Win11_24H2_x64\\sources\\install.wim");
        HWND hEd = GetDlgItem(hwnd, IDC_WN_COMBO_EDITION);
        SendMessageW(hEd, CB_RESETCONTENT, 0, 0);
        SendMessageW(hEd, CB_ADDSTRING, 0, (LPARAM)L"[1] Windows 11 Pro (x64, Build 26100)");
        SendMessageW(hEd, CB_SETCURSEL, 0, 0);
        SetDlgItemTextW(hwnd, IDC_WN_COMBO_BOOT,    L"W:\\  [ESP | FAT32 | 96.0 MB free / 100.0 MB]");
        SetDlgItemTextW(hwnd, IDC_WN_COMBO_INSTALL, L"E:\\  [Windows11 | NTFS | 118.4 GB free / 128.0 GB]");
        g_app.wnLights = { 2, "Ready", 2, "Ready", 2, "Ready" };

        HWND hEnt = GetDlgItem(hwnd, IDC_BCD_COMBO_ENTRIES);
        SendMessageW(hEnt, CB_RESETCONTENT, 0, 0);
        SendMessageW(hEnt, CB_ADDSTRING, 0, (LPARAM)L"[1] * Windows 11 Pro (x64)  [Windows]");
        SendMessageW(hEnt, CB_ADDSTRING, 0, (LPARAM)L"[2]   WinPE 11 Persistent Disk  [WinPE]");
        SendMessageW(hEnt, CB_ADDSTRING, 0, (LPARAM)L"[3]   Windows 11 To-Go  [VHDX]");
        SendMessageW(hEnt, CB_ADDSTRING, 0, (LPARAM)L"[4]   HBCD PE Rescue  [WIM RAMDisk]");
        SendMessageW(hEnt, CB_SETCURSEL, 0, 0);
        SendDlgItemMessageW(hwnd, IDC_BCD_CHK_LEGACYMENU, BM_SETCHECK, BST_CHECKED, 0);
        SendDlgItemMessageW(hwnd, IDC_BCD_CHK_DETECTHAL,  BM_SETCHECK, BST_CHECKED, 0);
        SetDlgItemTextW(hwnd, IDC_BCD_COMBO_ESP, L"W:\\  [ESP | FAT32 | 96.0 MB free]");
        SendDlgItemMessageW(hwnd, IDC_PROGRESS, PBM_SETPOS, 100, 0);
    };

    if (!shotAllDir.empty()) {
        CreateDirectoryW(shotAllDir.c_str(), NULL);
        populateDemo();
        const wchar_t* names[5] = {
            L"gui_tab1_winpe.png", L"gui_tab2_winntsetup.png", L"gui_tab3_bcd.png",
            L"gui_tab4_diskpart.png", L"gui_tab5_tools.png"
        };
        bool allOk = true;
        for (int t = 0; t < 5; ++t) {
            SwitchToTab(hwnd, t);
            MSG m;
            while (PeekMessageW(&m, NULL, 0, 0, PM_REMOVE)) { TranslateMessage(&m); DispatchMessageW(&m); }
            UpdateWindow(hwnd);
            Sleep(120);
            std::wstring out = shotAllDir + L"\\" + names[t];
            if (!CaptureWindowToPng(hwnd, out.c_str())) allOk = false;
        }
        DestroyWindow(hwnd);
        Gdiplus::GdiplusShutdown(g_app.gdipToken);
        CoUninitialize();
        return allOk ? 0 : 1;
    }

    if (!shotPath.empty()) {
        populateDemo();
        SwitchToTab(hwnd, shotTab);
        UpdateWindow(hwnd);
        Sleep(150);
        bool ok = CaptureWindowToPng(hwnd, shotPath.c_str());
        DestroyWindow(hwnd);
        Gdiplus::GdiplusShutdown(g_app.gdipToken);
        CoUninitialize();
        return ok ? 0 : 1;
    }

    MSG msg;
    while (GetMessageW(&msg, NULL, 0, 0) > 0) {
        TranslateMessage(&msg);
        DispatchMessageW(&msg);
    }
    Gdiplus::GdiplusShutdown(g_app.gdipToken);
    CoUninitialize();
    return 0;
}
#endif // _WIN32
