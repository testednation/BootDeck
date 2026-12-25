// gui_main.cpp - Zero-dependency Native Win32 C++17 GUI & CLI for WinPE 11 Disk Patcher
// Stock Windows DLLs only (kernel32, user32, gdi32, gdiplus, comctl32, comdlg32, advapi32, shell32, dwmapi).
#ifdef _WIN32

#define WIN32_LEAN_AND_MEAN
#include <windows.h>
#include <commctrl.h>
#include <commdlg.h>
#include <shellapi.h>
#include <shlobj.h>
#include <dwmapi.h>
#include <objidl.h>
#include <gdiplus.h>
#include <stdio.h>
#include <string.h>
#include <string>
#include <vector>
#include "patcher_core.h"
#include "embedded_persist_svc.h"
#include "gpt_mbr.h"
#include "fat32_fs.h"
#include "regf_hive.h"
#include "bcd_utils.h"
#include "win_diskpart.h"

#pragma comment(lib, "comctl32.lib")
#pragma comment(lib, "gdiplus.lib")

// Control IDs
enum {
    IDC_EDIT_SRC = 101,
    IDC_BTN_BROWSE_SRC,
    IDC_BTN_ANALYZE,
    IDC_COMBO_MODE,
    IDC_COMBO_TARGET,
    IDC_BTN_BROWSE_TGT,
    IDC_BTN_REFRESH_DRV,
    IDC_EDIT_INDEX,
    IDC_EDIT_VHDSZ,
    IDC_EDIT_ESP,

    IDC_CHK_FBWF = 201,
    IDC_CHK_PERSISTSVC,
    IDC_CHK_STORAGE,
    IDC_CHK_BCD,
    IDC_CHK_XMAP,
    IDC_CHK_NOPAGEFILE,
    IDC_CHK_COMPANIONS,
    IDC_CHK_COMPACT,

    IDC_BTN_RUN = 301,
    IDC_BTN_AUDIT,
    IDC_BTN_WHY255,
    IDC_PROGRESS,
    IDC_STATUS_LABEL,
    IDC_LOG_EDIT,
};

static const UINT WM_APP_LOG      = WM_APP + 10;
static const UINT WM_APP_PROGRESS = WM_APP + 11;
static const UINT WM_APP_DONE     = WM_APP + 12;

struct AppState {
    HWND hwnd = NULL;
    HFONT hFont = NULL;
    HFONT hFontBold = NULL;
    HFONT hFontTitle = NULL;
    HFONT hFontSub = NULL;
    HFONT hFontMono = NULL;
    HBRUSH hBgBrush = NULL;
    HBRUSH hCardBrush = NULL;
    HICON  hAppIcon = NULL;
    bool busy = false;
    winpe::WimInfo loadedWim;
    winpe::DetectedWinPeProfile loadedProfile;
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

static void PopulateDrives(HWND hwnd) {
    HWND hCombo = GetDlgItem(hwnd, IDC_COMBO_TARGET);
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
    if (!prev.empty()) {
        SetWindowTextW(hCombo, prev.c_str());
    } else if (SendMessageW(hCombo, CB_GETCOUNT, 0, 0) > 0) {
        SendMessageW(hCombo, CB_SETCURSEL, 0, 0);
    }
}

static std::string ExtractCleanTargetPath(const std::string& raw) {
    size_t sp = raw.find("  [");
    if (sp != std::string::npos) return raw.substr(0, sp);
    return raw;
}

static winpe::PatchOptions ReadOptionsFromUi(HWND hwnd) {
    winpe::PatchOptions o;
    o.sourcePath = GetCtrlTextUtf8(hwnd, IDC_EDIT_SRC);
    o.targetPath = ExtractCleanTargetPath(GetCtrlTextUtf8(hwnd, IDC_COMBO_TARGET));
    o.espDrive   = GetCtrlTextUtf8(hwnd, IDC_EDIT_ESP);
    if (_stricmp(o.espDrive.c_str(), "Auto") == 0) o.espDrive.clear();

    int modeIdx = (int)SendDlgItemMessageW(hwnd, IDC_COMBO_MODE, CB_GETCURSEL, 0, 0);
    if (modeIdx == 1) o.targetMode = winpe::InstallTargetMode::PatchExistingDir;
    else if (modeIdx == 2) o.targetMode = winpe::InstallTargetMode::CreateBootVhd;
    else o.targetMode = winpe::InstallTargetMode::ApplyToPartition;

    o.wimIndex = atoi(GetCtrlTextUtf8(hwnd, IDC_EDIT_INDEX).c_str());
    if (o.wimIndex < 1) o.wimIndex = 1;
    o.vhdSizeMb = atoi(GetCtrlTextUtf8(hwnd, IDC_EDIT_VHDSZ).c_str());
    if (o.vhdSizeMb < 1024) o.vhdSizeMb = 2048;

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

struct WorkerParam {
    HWND hwnd;
    winpe::PatchOptions opts;
};

static DWORD WINAPI InstallWorkerThread(LPVOID lp) {
    WorkerParam* wp = (WorkerParam*)lp;
    HWND hwnd = wp->hwnd;
    winpe::PatchOptions opts = wp->opts;
    delete wp;

    auto res = winpe::ExecuteInstallAndPatch(
        opts,
        [hwnd](const std::string& line) {
            std::wstring* s = new std::wstring(Utf8ToW(line));
            PostMessageW(hwnd, WM_APP_LOG, 0, (LPARAM)s);
        },
        [hwnd](int pct, const std::string& stage) {
            std::wstring* s = new std::wstring(Utf8ToW(stage));
            PostMessageW(hwnd, WM_APP_PROGRESS, (WPARAM)pct, (LPARAM)s);
        }
    );

    std::wstring* summary = new std::wstring(Utf8ToW(res.summary));
    PostMessageW(hwnd, WM_APP_DONE, res.success ? 1 : 0, (LPARAM)summary);
    return 0;
}

static void SetControlsEnabled(HWND hwnd, bool en) {
    int ids[] = { IDC_BTN_RUN, IDC_BTN_AUDIT, IDC_BTN_ANALYZE, IDC_BTN_BROWSE_SRC, IDC_BTN_BROWSE_TGT };
    for (int id : ids) EnableWindow(GetDlgItem(hwnd, id), en ? TRUE : FALSE);
}

static void DoAnalyzeSource(HWND hwnd) {
    std::string src = GetCtrlTextUtf8(hwnd, IDC_EDIT_SRC);
    int idx = atoi(GetCtrlTextUtf8(hwnd, IDC_EDIT_INDEX).c_str());
    if (idx < 1) idx = 1;
    if (src.empty()) {
        SetLogTextW(hwnd, Utf8ToW(winpe::BuildSmallSizeExplanation(nullptr, nullptr)));
        SetDlgItemTextW(hwnd, IDC_STATUS_LABEL, L"Showing WinPE 7-11 & Xemom1 (255.2 MB) universal compatibility overview.");
        return;
    }
    g_app.loadedWim = winpe::ParseWimFile(src.c_str());
    g_app.loadedProfile = winpe::InspectWinPeTargetOrSource(src, idx);
    if (!g_app.loadedWim.valid) {
        SetLogTextW(hwnd, Utf8ToW("Note: " + g_app.loadedWim.error + "\r\n\r\n" +
                                  winpe::BuildSmallSizeExplanation(nullptr, nullptr)));
        SetDlgItemTextW(hwnd, IDC_STATUS_LABEL, L"Select a .wim/.esd file (e.g. HBCD_PE\\sources\\boot.wim or SSTR\\strelec10x64Eng.wim).");
    } else {
        SetLogTextW(hwnd, Utf8ToW(winpe::BuildSmallSizeExplanation(&g_app.loadedWim, &g_app.loadedProfile)));
        std::string status = "Detected: " + g_app.loadedProfile.osLabel + " [" + g_app.loadedProfile.archLabel +
                             "]  |  " + g_app.loadedProfile.distroLabel;
        SetDlgItemTextW(hwnd, IDC_STATUS_LABEL, Utf8ToW(status).c_str());
        if (!g_app.loadedProfile.supportsCompactOs) {
            SendDlgItemMessageW(hwnd, IDC_CHK_COMPACT, BM_SETCHECK, BST_UNCHECKED, 0);
        }
    }
}

static void DoBrowseSource(HWND hwnd) {
    wchar_t file[MAX_PATH] = {};
    OPENFILENAMEW ofn = {};
    ofn.lStructSize = sizeof(ofn);
    ofn.hwndOwner = hwnd;
    ofn.lpstrFilter = L"Windows PE Images (*.wim;*.esd)\0*.wim;*.esd\0All Files (*.*)\0*.*\0";
    ofn.lpstrFile = file;
    ofn.nMaxFile = MAX_PATH;
    ofn.Flags = OFN_FILEMUSTEXIST | OFN_PATHMUSTEXIST;
    if (GetOpenFileNameW(&ofn)) {
        SetDlgItemTextW(hwnd, IDC_EDIT_SRC, file);
        DoAnalyzeSource(hwnd);
    }
}

static void DoBrowseTarget(HWND hwnd) {
    int modeIdx = (int)SendDlgItemMessageW(hwnd, IDC_COMBO_MODE, CB_GETCURSEL, 0, 0);
    if (modeIdx == 2) {
        wchar_t file[MAX_PATH] = L"WinPE11_Persistent.vhdx";
        OPENFILENAMEW ofn = {};
        ofn.lStructSize = sizeof(ofn);
        ofn.hwndOwner = hwnd;
        ofn.lpstrFilter = L"Virtual Hard Disk (*.vhdx;*.vhd)\0*.vhdx;*.vhd\0";
        ofn.lpstrFile = file;
        ofn.nMaxFile = MAX_PATH;
        ofn.lpstrDefExt = L"vhdx";
        ofn.Flags = OFN_OVERWRITEPROMPT;
        if (GetSaveFileNameW(&ofn)) {
            SetDlgItemTextW(hwnd, IDC_COMBO_TARGET, file);
        }
        return;
    }
    BROWSEINFOW bi = {};
    bi.hwndOwner = hwnd;
    bi.lpszTitle = L"Select Target NTFS Partition or Extracted WinPE Folder";
    bi.ulFlags = BIF_RETURNONLYFSDIRS | BIF_NEWDIALOGSTYLE;
    PIDLIST_ABSOLUTE pidl = SHBrowseForFolderW(&bi);
    if (pidl) {
        wchar_t path[MAX_PATH] = {};
        if (SHGetPathFromIDListW(pidl, path)) {
            SetDlgItemTextW(hwnd, IDC_COMBO_TARGET, path);
        }
        CoTaskMemFree(pidl);
    }
}

static void DoAuditTarget(HWND hwnd) {
    std::string tgt = ExtractCleanTargetPath(GetCtrlTextUtf8(hwnd, IDC_COMBO_TARGET));
    if (tgt.empty()) {
        MessageBoxW(hwnd, L"Select a target drive or folder first.", WPP_APP_TITLE, MB_OK | MB_ICONWARNING);
        return;
    }
    auto items = winpe::AuditInstalledTarget(tgt, true);
    std::string out = "=== POST-PATCH VERIFICATION AUDIT (" + tgt + ") ===\r\n";
    int pass = 0;
    for (const auto& it : items) {
        out += std::string(it.passed ? "  [PASS] " : "  [FAIL] ") + it.name + "\r\n         " + it.detail + "\r\n";
        if (it.passed) pass++;
    }
    out += "\r\nResult: " + std::to_string(pass) + " / " + std::to_string(items.size()) + " checks passed.\r\n";
    SetLogTextW(hwnd, Utf8ToW(out));
    SetDlgItemTextW(hwnd, IDC_STATUS_LABEL, L"Audit finished.");
}

static void CreateUiControls(HWND hwnd, HINSTANCE hInst) {
    wchar_t segoePath[MAX_PATH] = {};
    GetWindowsDirectoryW(segoePath, _countof(segoePath));
    wcscat_s(segoePath, L"\\Fonts\\segoeui.ttf");
    const wchar_t* uiFace = (GetFileAttributesW(segoePath) != INVALID_FILE_ATTRIBUTES)
        ? L"Segoe UI" : L"Tahoma";
    g_app.hFont      = CreateFontW(-13, 0, 0, 0, FW_NORMAL,   FALSE, FALSE, FALSE, DEFAULT_CHARSET, 0, 0, CLEARTYPE_QUALITY, 0, uiFace);
    g_app.hFontBold  = CreateFontW(-13, 0, 0, 0, FW_BOLD,     FALSE, FALSE, FALSE, DEFAULT_CHARSET, 0, 0, CLEARTYPE_QUALITY, 0, uiFace);
    g_app.hFontTitle = CreateFontW(-19, 0, 0, 0, FW_BOLD,     FALSE, FALSE, FALSE, DEFAULT_CHARSET, 0, 0, CLEARTYPE_QUALITY, 0, uiFace);
    g_app.hFontSub   = CreateFontW(-12, 0, 0, 0, FW_NORMAL,   FALSE, FALSE, FALSE, DEFAULT_CHARSET, 0, 0, CLEARTYPE_QUALITY, 0, uiFace);
    g_app.hFontMono  = CreateFontW(-13, 0, 0, 0, FW_NORMAL,   FALSE, FALSE, FALSE, DEFAULT_CHARSET, 0, 0, CLEARTYPE_QUALITY, FIXED_PITCH, L"Consolas");
    g_app.hBgBrush   = CreateSolidBrush(RGB(244, 246, 250));
    g_app.hCardBrush = CreateSolidBrush(RGB(255, 255, 255));

    auto setFont = [&](HWND h, HFONT f) { SendMessageW(h, WM_SETFONT, (WPARAM)f, TRUE); };
    auto mk = [&](const wchar_t* cls, const wchar_t* txt, DWORD style, DWORD exStyle,
                  int x, int y, int w, int h, int id, HFONT f = NULL) -> HWND {
        HWND ctrl = CreateWindowExW(exStyle, cls, txt, WS_CHILD | WS_VISIBLE | style,
                                    x, y, w, h, hwnd, (HMENU)(INT_PTR)id, hInst, NULL);
        setFont(ctrl, f ? f : g_app.hFont);
        return ctrl;
    };

    // Group 1: Source & Target (y = 76 .. 228)
    mk(L"BUTTON", L"1. Source WinPE 7-11 Image (HBCD / Strelec / Xemom1 / ADK) && Target Disk", BS_GROUPBOX, 0, 16, 76, 912, 152, 0, g_app.hFontBold);

    mk(L"STATIC", L"Source WIM/ESD:", 0, 0, 32, 104, 120, 22, 0);
    mk(L"EDIT", L"", ES_AUTOHSCROLL | WS_TABSTOP, WS_EX_CLIENTEDGE, 154, 100, 540, 26, IDC_EDIT_SRC);
    mk(L"BUTTON", L"Browse...", WS_TABSTOP, 0, 704, 100, 96, 26, IDC_BTN_BROWSE_SRC);
    mk(L"BUTTON", L"Analyze WIM", WS_TABSTOP, 0, 808, 100, 106, 26, IDC_BTN_ANALYZE);

    mk(L"STATIC", L"Install Mode:", 0, 0, 32, 140, 120, 22, 0);
    HWND hMode = mk(L"COMBOBOX", L"", CBS_DROPDOWNLIST | WS_TABSTOP, 0, 154, 136, 290, 160, IDC_COMBO_MODE);
    SendMessageW(hMode, CB_ADDSTRING, 0, (LPARAM)L"Apply WIM to NTFS Partition (Flat Boot)");
    SendMessageW(hMode, CB_ADDSTRING, 0, (LPARAM)L"Patch Existing WinPE Partition In-Place");
    SendMessageW(hMode, CB_ADDSTRING, 0, (LPARAM)L"Create Bootable VHDX Virtual Disk");
    SendMessageW(hMode, CB_SETCURSEL, 0, 0);

    mk(L"STATIC", L"WIM Index:", 0, 0, 464, 140, 78, 22, 0);
    mk(L"EDIT", L"1", ES_NUMBER | WS_TABSTOP, WS_EX_CLIENTEDGE, 546, 136, 48, 26, IDC_EDIT_INDEX);

    mk(L"STATIC", L"VHD (MB):", 0, 0, 610, 140, 72, 22, 0);
    mk(L"EDIT", L"2048", ES_NUMBER | WS_TABSTOP, WS_EX_CLIENTEDGE, 684, 136, 68, 26, IDC_EDIT_VHDSZ);

    mk(L"STATIC", L"ESP:", 0, 0, 768, 140, 36, 22, 0);
    mk(L"EDIT", L"Auto", ES_AUTOHSCROLL | WS_TABSTOP, WS_EX_CLIENTEDGE, 808, 136, 106, 26, IDC_EDIT_ESP);

    mk(L"STATIC", L"Target Disk/Path:", 0, 0, 32, 178, 120, 22, 0);
    mk(L"COMBOBOX", L"", CBS_DROPDOWN | CBS_AUTOHSCROLL | WS_TABSTOP, 0, 154, 174, 540, 200, IDC_COMBO_TARGET);
    mk(L"BUTTON", L"Browse...", WS_TABSTOP, 0, 704, 174, 96, 26, IDC_BTN_BROWSE_TGT);
    mk(L"BUTTON", L"Refresh", WS_TABSTOP, 0, 808, 174, 106, 26, IDC_BTN_REFRESH_DRV);

    // Group 2: Persistence Patches (y = 238 .. 384)
    mk(L"BUTTON", L"2. Permanent Disk && Registry Persistence Patches (WinPE 7-11)", BS_GROUPBOX, 0, 16, 238, 912, 144, 0, g_app.hFontBold);

    auto chk = [&](const wchar_t* label, int x, int y, int w, int id, bool checked) {
        HWND h = mk(L"BUTTON", label, BS_AUTOCHECKBOX | WS_TABSTOP, 0, x, y, w, 24, id);
        SendMessageW(h, BM_SETCHECK, checked ? BST_CHECKED : BST_UNCHECKED, 0);
    };

    chk(L"Disable FBWF Write Filter (direct permanent NTFS disk writes)",      32, 266, 430, IDC_CHK_FBWF,       true);
    chk(L"Install WinPEPersistSvc x64/x86 (SOFTWARE/SYSTEM/HKCU)",            474, 266, 444, IDC_CHK_PERSISTSVC, true);
    chk(L"Guarantee Win7-11 Storage Drivers (msahci/storahci/NVMe)",           32, 294, 430, IDC_CHK_STORAGE,    true);
    chk(L"Configure Flat-Boot UEFI + BIOS BCD (remove RAMDisk)",              474, 294, 444, IDC_CHK_BCD,        true);
    chk(L"Runtime X:\\ && Y:\\ Drive Mapping (HBCD / Strelec / XPE tools)",    32, 322, 430, IDC_CHK_XMAP,       true);
    chk(L"Disable pagefile.sys creation (saves ~183 MB on small disks)",      474, 322, 444, IDC_CHK_NOPAGEFILE, true);
    chk(L"Copy ISO Companion Folders (HBCD_PE.ini, Programs, MInst)",          32, 350, 430, IDC_CHK_COMPANIONS, true);
    chk(L"NTFS CompactOS LZX (/Compact, auto-disabled on Win7/8/8.1)",        474, 350, 444, IDC_CHK_COMPACT,    false);

    // Action Bar (y = 394 .. 436)
    mk(L"BUTTON", L"Install && Patch to Disk", BS_DEFPUSHBUTTON | WS_TABSTOP, 0, 16, 394, 210, 34, IDC_BTN_RUN, g_app.hFontBold);
    mk(L"BUTTON", L"Audit Target", WS_TABSTOP, 0, 236, 394, 126, 34, IDC_BTN_AUDIT);
    mk(L"BUTTON", L"WinPE 7-11 && 255 MB Info", WS_TABSTOP, 0, 372, 394, 190, 34, IDC_BTN_WHY255);

    HWND hProg = CreateWindowExW(0, PROGRESS_CLASSW, NULL, WS_CHILD | WS_VISIBLE | PBS_SMOOTH,
                                 574, 400, 354, 22, hwnd, (HMENU)(INT_PTR)IDC_PROGRESS, hInst, NULL);
    SendMessageW(hProg, PBM_SETRANGE, 0, MAKELPARAM(0, 100));

    mk(L"STATIC", L"Ready. Supports WinPE 7 / 8 / 8.1 / 10 / 11 (x64 && x86): HBCD_PE, Sergei Strelec, Xemom1, Win10XPE && ADK.",
       0, 0, 16, 436, 912, 20, IDC_STATUS_LABEL);

    // Console / Analyzer Output (y = 460 .. 648)
    mk(L"EDIT", L"",
       ES_MULTILINE | ES_READONLY | ES_AUTOVSCROLL | WS_VSCROLL | WS_HSCROLL | WS_TABSTOP,
       WS_EX_CLIENTEDGE, 16, 460, 912, 188, IDC_LOG_EDIT, g_app.hFontMono);

    PopulateDrives(hwnd);
    SetLogTextW(hwnd, Utf8ToW(winpe::BuildSmallSizeExplanation(nullptr, nullptr)));
}

static LRESULT CALLBACK MainWndProc(HWND hwnd, UINT msg, WPARAM wp, LPARAM lp) {
    switch (msg) {
        case WM_CREATE:
            CreateUiControls(hwnd, ((CREATESTRUCTW*)lp)->hInstance);
            return 0;

        case WM_PAINT: {
            PAINTSTRUCT ps;
            HDC hdc = BeginPaint(hwnd, &ps);
            RECT rc;
            GetClientRect(hwnd, &rc);

            FillRect(hdc, &rc, g_app.hBgBrush);

            // Top header banner (64px)
            RECT hdr = { 0, 0, rc.right, 64 };
            HBRUSH hBanner = CreateSolidBrush(RGB(18, 30, 50));
            FillRect(hdc, &hdr, hBanner);
            DeleteObject(hBanner);

            // Accent bottom stripe (3px)
            RECT stripe = { 0, 61, rc.right, 64 };
            HBRUSH hAccent = CreateSolidBrush(RGB(37, 99, 235));
            FillRect(hdc, &stripe, hAccent);
            DeleteObject(hAccent);

            SetBkMode(hdc, TRANSPARENT);
            if (g_app.hAppIcon) {
                DrawIconEx(hdc, 18, 11, g_app.hAppIcon, 40, 40, 0, NULL, DI_NORMAL);
            }
            int textX = g_app.hAppIcon ? 68 : 20;
            SetTextColor(hdc, RGB(255, 255, 255));
            HFONT oldF = (HFONT)SelectObject(hdc, g_app.hFontTitle);
            TextOutW(hdc, textX, 12, WPP_APP_TITLE, (int)wcslen(WPP_APP_TITLE));

            SetTextColor(hdc, RGB(176, 198, 228));
            SelectObject(hdc, g_app.hFontSub);
            const wchar_t* sub = L"WinPE 7 / 8 / 8.1 / 10 / 11 (x64 & x86)  |  HBCD_PE, Sergei Strelec, Xemom1, Win10XPE & ADK";
            TextOutW(hdc, textX, 38, sub, (int)wcslen(sub));

            // Right version pill
#ifdef _WIN64
            const wchar_t* badge = L"v" WPP_VERSION_WSTR L"  x64";
#else
            const wchar_t* badge = L"v" WPP_VERSION_WSTR L"  x86";
#endif
            RECT pill = { rc.right - 122, 18, rc.right - 18, 44 };
            HBRUSH hPill = CreateSolidBrush(RGB(37, 99, 235));
            FillRect(hdc, &pill, hPill);
            DeleteObject(hPill);
            SetTextColor(hdc, RGB(255, 255, 255));
            SelectObject(hdc, g_app.hFontBold);
            DrawTextW(hdc, badge, -1, &pill, DT_CENTER | DT_VCENTER | DT_SINGLELINE);

            SelectObject(hdc, oldF);
            EndPaint(hwnd, &ps);
            return 0;
        }

        case WM_CTLCOLORSTATIC: {
            HDC hdc = (HDC)wp;
            HWND hCtrl = (HWND)lp;
            if (GetDlgCtrlID(hCtrl) == IDC_LOG_EDIT) {
                SetTextColor(hdc, RGB(220, 232, 248));
                SetBkColor(hdc, RGB(16, 22, 34));
                static HBRUSH hTermBrush = CreateSolidBrush(RGB(16, 22, 34));
                return (LRESULT)hTermBrush;
            }
            SetBkColor(hdc, RGB(244, 246, 250));
            SetTextColor(hdc, RGB(22, 32, 48));
            return (LRESULT)g_app.hBgBrush;
        }

        case WM_COMMAND:
            switch (LOWORD(wp)) {
                case IDC_BTN_BROWSE_SRC:  DoBrowseSource(hwnd); break;
                case IDC_BTN_BROWSE_TGT:  DoBrowseTarget(hwnd); break;
                case IDC_BTN_REFRESH_DRV: PopulateDrives(hwnd); break;
                case IDC_BTN_ANALYZE:     DoAnalyzeSource(hwnd); break;
                case IDC_BTN_AUDIT:       DoAuditTarget(hwnd); break;
                case IDC_BTN_WHY255:
                    SetLogTextW(hwnd, Utf8ToW(winpe::BuildSmallSizeExplanation(
                        g_app.loadedWim.valid ? &g_app.loadedWim : nullptr,
                        g_app.loadedWim.valid ? &g_app.loadedProfile : nullptr)));
                    SetDlgItemTextW(hwnd, IDC_STATUS_LABEL, L"Displayed WinPE 7-11 compatibility & 255.2 MB size architecture breakdown.");
                    break;
                case IDC_BTN_RUN: {
                    if (g_app.busy) break;
                    winpe::PatchOptions opts = ReadOptionsFromUi(hwnd);
                    if (opts.targetPath.empty()) {
                        MessageBoxW(hwnd, L"Please select a target NTFS drive or VHDX path.", WPP_APP_TITLE, MB_OK | MB_ICONWARNING);
                        break;
                    }
                    if (opts.targetMode != winpe::InstallTargetMode::PatchExistingDir && opts.sourcePath.empty()) {
                        MessageBoxW(hwnd, L"Please select a source WinPE 7-11 .wim/.esd file.", WPP_APP_TITLE, MB_OK | MB_ICONWARNING);
                        break;
                    }
                    g_app.busy = true;
                    SetControlsEnabled(hwnd, false);
                    SetLogTextW(hwnd, L"Starting WinPE 7-11 Disk Patcher...\r\n");
                    SendDlgItemMessageW(hwnd, IDC_PROGRESS, PBM_SETPOS, 0, 0);

                    WorkerParam* param = new WorkerParam{ hwnd, opts };
                    HANDLE ht = CreateThread(NULL, 0, InstallWorkerThread, param, 0, NULL);
                    if (ht) CloseHandle(ht);
                    break;
                }
            }
            return 0;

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
            SetControlsEnabled(hwnd, true);
            std::wstring* s = (std::wstring*)lp;
            if (s) {
                SetDlgItemTextW(hwnd, IDC_STATUS_LABEL, s->c_str());
                MessageBoxW(hwnd, s->c_str(), WPP_APP_TITLE,
                            MB_OK | (wp ? MB_ICONINFORMATION : MB_ICONERROR));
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

static int GetPngEncoderClsid(CLSID* pClsid) {
    UINT num = 0, size = 0;
    Gdiplus::GetImageEncodersSize(&num, &size);
    if (size == 0) return -1;
    std::vector<uint8_t> buf(size);
    Gdiplus::ImageCodecInfo* pInfo = (Gdiplus::ImageCodecInfo*)buf.data();
    Gdiplus::GetImageEncoders(num, size, pInfo);
    for (UINT i = 0; i < num; i++) {
        if (wcscmp(pInfo[i].MimeType, L"image/png") == 0) {
            *pClsid = pInfo[i].Clsid;
            return (int)i;
        }
    }
    return -1;
}

static bool CaptureWindowToPng(HWND hwnd, const wchar_t* outPng) {
    Gdiplus::GdiplusStartupInput gsi;
    ULONG_PTR token = 0;
    if (Gdiplus::GdiplusStartup(&token, &gsi, NULL) != Gdiplus::Ok) return false;

    RECT rc;
    GetWindowRect(hwnd, &rc);
    int w = rc.right - rc.left;
    int h = rc.bottom - rc.top;
    HDC hScr = GetDC(NULL);
    HDC hMem = CreateCompatibleDC(hScr);
    HBITMAP hBmp = CreateCompatibleBitmap(hScr, w, h);
    HGDIOBJ old = SelectObject(hMem, hBmp);
    PrintWindow(hwnd, hMem, 2 /*PW_RENDERFULLCONTENT*/);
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
    Gdiplus::GdiplusShutdown(token);
    return ok;
}

static int RunSelfTest() {
    printf("WinPE11DiskPatcher v%s self-test (WinPE 7-11 + Distro Profiles)\n", WPP_VERSION_STR);
    // 1. Verify BOTH x64 and x86 embedded WinPEPersistSvc.exe PE headers
    if (kEmbeddedPersistSvcSize < 1024 ||
        kEmbeddedPersistSvcData[0] != 'M' || kEmbeddedPersistSvcData[1] != 'Z') {
        printf("[FAIL] Embedded WinPEPersistSvc-x64.exe invalid MZ header\n");
        return 1;
    }
    if (kEmbeddedPersistSvc32Size < 1024 ||
        kEmbeddedPersistSvc32Data[0] != 'M' || kEmbeddedPersistSvc32Data[1] != 'Z') {
        printf("[FAIL] Embedded WinPEPersistSvc-x86.exe invalid MZ header\n");
        return 1;
    }
    printf("[PASS] Embedded WinPEPersistSvc payloads: x64=%zu B, x86=%zu B\n",
           kEmbeddedPersistSvcSize, kEmbeddedPersistSvc32Size);

    // 2. Verify WinPE 7 / 8 / 8.1 / 10 / 11 classification
    if (winpe::ClassifyWinPeGeneration(6, 1, 7601) != winpe::WinPeGeneration::Win7_PE3 ||
        winpe::ClassifyWinPeGeneration(6, 2, 9200) != winpe::WinPeGeneration::Win8_PE4 ||
        winpe::ClassifyWinPeGeneration(6, 3, 9600) != winpe::WinPeGeneration::Win81_PE5 ||
        winpe::ClassifyWinPeGeneration(10, 0, 19041) != winpe::WinPeGeneration::Win10_PE10 ||
        winpe::ClassifyWinPeGeneration(10, 0, 22000) != winpe::WinPeGeneration::Win11_PE11) {
        printf("[FAIL] WinPE 7-11 generation classification mismatch\n");
        return 1;
    }
    printf("[PASS] WinPE 7 / 8 / 8.1 / 10 / 11 generation classifier verified\n");

    // 3. Verify custom WinPE distro detectors (HBCD, Strelec, Xemom1, Win10XPE, Gandalf, MediCat, Win7PE SE)
    if (winpe::DetectDistroFromStrings("HBCD_PE_x64 boot.wim", winpe::WinPeGeneration::Win10_PE10) != winpe::WinPeDistro::HirensBootCdPe ||
        winpe::DetectDistroFromStrings("SSTR\\strelec10x64Eng.wim", winpe::WinPeGeneration::Win10_PE10) != winpe::WinPeDistro::SergeiStrelec ||
        winpe::DetectDistroFromStrings("11WPEx64 Xemom1", winpe::WinPeGeneration::Win11_PE11) != winpe::WinPeDistro::Xemom1WinPE11 ||
        winpe::DetectDistroFromStrings("Win10XPE_x64", winpe::WinPeGeneration::Win10_PE10) != winpe::WinPeDistro::WinXpePhoenix ||
        winpe::DetectDistroFromStrings("Gandalf's Win10PE", winpe::WinPeGeneration::Win10_PE10) != winpe::WinPeDistro::GandalfWinPe ||
        winpe::DetectDistroFromStrings("MediCat WinPE", winpe::WinPeGeneration::Win10_PE10) != winpe::WinPeDistro::MediCatBobOmb ||
        winpe::DetectDistroFromStrings("Win7PE_SE_x86", winpe::WinPeGeneration::Win7_PE3) != winpe::WinPeDistro::Win78PeSe) {
        printf("[FAIL] Custom WinPE distro detector mismatch\n");
        return 1;
    }
    printf("[PASS] Distro detectors verified (HBCD_PE, Strelec, Xemom1, XPE, Gandalf, MediCat, Win7PE SE)\n");

    // 4. Verify size breakdown explanation generator
    std::string why = winpe::BuildSmallSizeExplanation(nullptr, nullptr);
    if (why.find("255.2 MB") == std::string::npos || why.find("HBCD_PE") == std::string::npos) {
        printf("[FAIL] Size breakdown explanation missing key markers\n");
        return 1;
    }
    printf("[PASS] Size & compatibility analyzer ready (%zu chars)\n", why.size());

    // 5. Verify pure C++ boot/disk utility modules (GPT CRC32, FAT32 VFAT LFN, regf BCD hive, BCD device encoding)
    {
        auto bcdBytes = winpe::bootutil::BuildEmptyBcdHiveBytes();
        if (bcdBytes.size() != 8192 || memcmp(bcdBytes.data(), "regf", 4) != 0 || memcmp(bcdBytes.data() + 4096, "hbin", 4) != 0) {
            printf("[FAIL] Pure C++ regf BCD hive builder header mismatch\n");
            return 1;
        }
        auto gptDev = winpe::bootutil::BuildGptBcdDevice("11223344-5566-7788-99aa-bbccddeeff01", "22334455-6677-8899-aabb-ccddeeff0001");
        auto mbrDev = winpe::bootutil::BuildMbrBcdDevice(0x12345678u, 1048576ULL);
        if (gptDev.size() != 88 || mbrDev.size() != 88 ||
            winpe::bootutil::DescribeBcdDeviceBytes(gptDev.data(), gptDev.size()).find("11223344") == std::string::npos ||
            winpe::bootutil::DescribeBcdDeviceBytes(mbrDev.data(), mbrDev.size()).find("12345678") == std::string::npos) {
            printf("[FAIL] BCD GPT/MBR device binary encoder mismatch\n");
            return 1;
        }
        wchar_t tmpDirW[MAX_PATH] = {};
        GetTempPathW(MAX_PATH, tmpDirW);
        std::string tmpBase = WToUtf8(tmpDirW) + "wpp_win_selftest_";
        std::string gptFile = tmpBase + "gpt.img";
        std::vector<winpe::bootutil::GptPartSpec> parts = {
            { winpe::bootutil::kGuidTypeEfiSystem, "22334455-6677-8899-aabb-ccddeeff0001", 2048, 84047, 0, "ESP" },
            { winpe::bootutil::kGuidTypeBasicData, "33445566-7788-99aa-bbcc-ddeeff000002", 84048, 120000, 0, "WinPEDisk" }
        };
        bool gptOk = winpe::bootutil::WriteGptToFile(gptFile, 131072, "11223344-5566-7788-99aa-bbccddeeff01", parts);
        auto lay = winpe::bootutil::ReadDiskLayoutFromFile(gptFile);
        DeleteFileA(gptFile.c_str());
        if (!gptOk || !lay.valid || !lay.isGpt || lay.partitions.size() != 2 || lay.partitions[0].name != "ESP") {
            printf("[FAIL] Pure C++ GPT + CRC32 round-trip failed on Windows\n");
            return 1;
        }
        std::string fatFile = tmpBase + "esp.fat32";
        winpe::bootutil::Fat32Volume fat;
        const std::string payload = "MZ_WIN32_FAT32_LFN_TEST";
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
            printf("[FAIL] Pure C++ FAT32 + VFAT LFN round-trip failed on Windows\n");
            return 1;
        }
        printf("[PASS] Pure C++ boot/disk utils verified (GPT/MBR, FAT32 LFN, regf BCD, BCD device encoders)\n");
    }

    printf("ALL SELF-TESTS PASSED.\n");
    return 0;
}

int WINAPI wWinMain(HINSTANCE hInst, HINSTANCE, LPWSTR, int nCmdShow) {
    int argc = 0;
    LPWSTR* argv = CommandLineToArgvW(GetCommandLineW(), &argc);

    std::wstring shotPath;
    for (int i = 1; i < argc; i++) {
        if (_wcsicmp(argv[i], L"--version") == 0) {
            AttachConsole(ATTACH_PARENT_PROCESS);
            freopen("CONOUT$", "w", stdout);
            printf("WinPE11DiskPatcher %s\n", WPP_VERSION_STR);
            if (argv) LocalFree(argv);
            return 0;
        } else if (_wcsicmp(argv[i], L"--self-test") == 0) {
            AttachConsole(ATTACH_PARENT_PROCESS);
            freopen("CONOUT$", "w", stdout);
            int rc = RunSelfTest();
            if (argv) LocalFree(argv);
            return rc;
        } else if (_wcsicmp(argv[i], L"--bcdedit") == 0) {
            AttachConsole(ATTACH_PARENT_PROCESS);
            freopen("CONOUT$", "w", stdout);
            std::vector<std::string> sub;
            for (int j = i + 1; j < argc; ++j) sub.push_back(WToUtf8(argv[j]));
            int rc = winpe::bootutil::RunNativeBcdEdit(sub, [](const std::string& l) { printf("%s\n", l.c_str()); });
            if (argv) LocalFree(argv);
            return rc;
        } else if (_wcsicmp(argv[i], L"--bcdboot") == 0 && i + 1 < argc) {
            AttachConsole(ATTACH_PARENT_PROCESS);
            freopen("CONOUT$", "w", stdout);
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
        } else if (_wcsicmp(argv[i], L"--diskpart") == 0) {
            AttachConsole(ATTACH_PARENT_PROCESS);
            freopen("CONOUT$", "w", stdout);
            std::vector<std::string> lines;
            for (int j = i + 1; j < argc; ++j) {
                if ((_wcsicmp(argv[j], L"/s") == 0 || _wcsicmp(argv[j], L"-s") == 0) && j + 1 < argc) {
                    FILE* sf = _wfopen(argv[++j], L"r");
                    if (sf) {
                        char buf[512];
                        while (fgets(buf, sizeof(buf), sf)) lines.push_back(buf);
                        fclose(sf);
                    }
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
            AttachConsole(ATTACH_PARENT_PROCESS);
            freopen("CONOUT$", "w", stdout);
            std::string target;
            bool mbr = false;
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
            AttachConsole(ATTACH_PARENT_PROCESS);
            freopen("CONOUT$", "w", stdout);
            std::string outImg = WToUtf8(argv[i + 1]);
            uint64_t mb = (uint64_t)std::max(34, _wtoi(argv[i + 2]));
            std::string lab = (i + 3 < argc) ? WToUtf8(argv[i + 3]) : "ESP";
            winpe::bootutil::Fat32Volume fat;
            bool ok = fat.FormatImageFile(outImg, mb * 2048ULL, lab);
            printf("%s\n", ok ? "[OK] Formatted FAT32 image" : "[ERR] FAT32 format failed");
            if (argv) LocalFree(argv);
            return ok ? 0 : 1;
        } else if (_wcsicmp(argv[i], L"--apply-wim") == 0 && i + 3 < argc) {
            AttachConsole(ATTACH_PARENT_PROCESS);
            freopen("CONOUT$", "w", stdout);
            bool ok = winpe::bootutil::ApplyWimNativeWin32(
                argv[i + 1], _wtoi(argv[i + 2]), argv[i + 3],
                [](const std::string& l) { printf("%s\n", l.c_str()); }, nullptr);
            if (argv) LocalFree(argv);
            return ok ? 0 : 1;
        } else if (_wcsicmp(argv[i], L"--inspect") == 0 && i + 1 < argc) {
            AttachConsole(ATTACH_PARENT_PROCESS);
            freopen("CONOUT$", "w", stdout);
            std::string p = WToUtf8(argv[++i]);
            auto info = winpe::ParseWimFile(p.c_str());
            auto prof = winpe::InspectWinPeTargetOrSource(p, 1);
            printf("%s\n", winpe::BuildSmallSizeExplanation(info.valid ? &info : nullptr, &prof).c_str());
            if (argv) LocalFree(argv);
            return info.valid ? 0 : 1;
        } else if (_wcsicmp(argv[i], L"--patch") == 0 && i + 1 < argc) {
            AttachConsole(ATTACH_PARENT_PROCESS);
            freopen("CONOUT$", "w", stdout);
            winpe::PatchOptions o;
            o.targetMode = winpe::InstallTargetMode::PatchExistingDir;
            o.targetPath = WToUtf8(argv[++i]);
            auto res = winpe::ExecuteInstallAndPatch(o,
                [](const std::string& l) { printf("%s\n", l.c_str()); }, nullptr);
            if (argv) LocalFree(argv);
            return res.success ? 0 : 1;
        } else if (_wcsicmp(argv[i], L"--audit") == 0 && i + 1 < argc) {
            AttachConsole(ATTACH_PARENT_PROCESS);
            freopen("CONOUT$", "w", stdout);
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
        }
    }
    if (argv) LocalFree(argv);

    INITCOMMONCONTROLSEX icc = { sizeof(icc), ICC_WIN95_CLASSES | ICC_PROGRESS_CLASS };
    InitCommonControlsEx(&icc);
    CoInitializeEx(NULL, COINIT_APARTMENTTHREADED);

    HICON hBigIcon = (HICON)LoadImageW(hInst, MAKEINTRESOURCEW(1), IMAGE_ICON, 48, 48, LR_DEFAULTCOLOR);
    HICON hSmlIcon = (HICON)LoadImageW(hInst, MAKEINTRESOURCEW(1), IMAGE_ICON, 16, 16, LR_DEFAULTCOLOR);
    g_app.hAppIcon = hBigIcon ? hBigIcon : LoadIconW(NULL, IDI_SHIELD);

    WNDCLASSEXW wc = {};
    wc.cbSize = sizeof(wc);
    wc.style = CS_HREDRAW | CS_VREDRAW;
    wc.lpfnWndProc = MainWndProc;
    wc.hInstance = hInst;
    wc.hCursor = LoadCursorW(NULL, IDC_ARROW);
    wc.hIcon = g_app.hAppIcon;
    wc.hIconSm = hSmlIcon ? hSmlIcon : g_app.hAppIcon;
    wc.hbrBackground = (HBRUSH)(COLOR_WINDOW + 1);
    wc.lpszClassName = L"WinPE11DiskPatcherWnd";
    RegisterClassExW(&wc);

    DWORD style = WS_OVERLAPPED | WS_CAPTION | WS_SYSMENU | WS_MINIMIZEBOX;
    RECT wr = { 0, 0, 944, 664 };
    AdjustWindowRect(&wr, style, FALSE);

    HWND hwnd = CreateWindowExW(
        0, wc.lpszClassName, WPP_APP_TITLE, style,
        CW_USEDEFAULT, CW_USEDEFAULT,
        wr.right - wr.left, wr.bottom - wr.top,
        NULL, NULL, hInst, NULL);
    if (!hwnd) return 1;
    g_app.hwnd = hwnd;

    ShowWindow(hwnd, nCmdShow);
    UpdateWindow(hwnd);

    if (!shotPath.empty()) {
        SetDlgItemTextW(hwnd, IDC_EDIT_SRC, L"D:\\HBCD_PE_x64\\sources\\boot.wim");
        SetDlgItemTextW(hwnd, IDC_COMBO_TARGET, L"E:\\  [WinPEDisk | NTFS | 28.4 GB free / 32.0 GB]");
        SetDlgItemTextW(hwnd, IDC_STATUS_LABEL,
            L"Detected: Windows 10/11 PE [x64 (amd64)]  |  Hiren's BootCD PE (HBCD_PE) + Companion Programs");
        UpdateWindow(hwnd);
        Sleep(150);
        bool ok = CaptureWindowToPng(hwnd, shotPath.c_str());
        DestroyWindow(hwnd);
        CoUninitialize();
        return ok ? 0 : 1;
    }

    MSG msg;
    while (GetMessageW(&msg, NULL, 0, 0) > 0) {
        TranslateMessage(&msg);
        DispatchMessageW(&msg);
    }
    CoUninitialize();
    return 0;
}
#endif // _WIN32
