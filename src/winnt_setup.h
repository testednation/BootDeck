// winnt_setup.h - Native C++17 WinNTSetup-Style Windows 7/8/8.1/10/11 OS Installer Engine
// Features:
//   - Full Windows install.wim / install.esd deployment via native wimgapi.dll (with CompactOS modes)
//   - Optional 1-click VHD/VHDX OS creation & mounting via native virtdisk.dll + IOCTL_DISK + fmifs.dll
//   - Built-in Beginner Unattend.xml generator (skip OOBE, local admin account, computer name) + custom unattend.xml
//   - Windows 11 Hardware Bypass offline registry patching (TPM 2.0, Secure Boot, RAM, CPU, Storage, BypassNRO/MSA)
//   - WinNTSetup Offline Tweaks (Disable BitLocker auto-encryption, Classic Win11 Context Menu, Show Extensions, Telemetry Off)
//   - $OEM$ folder deployment ($$ -> \Windows, $1 -> target root) & offline driver integration
//   - Native C++ bcdboot + bcdedit + bootsect bootloader setup (zero external bcdboot.exe/bcdedit.exe!)
#pragma once

#include <stdint.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <string>
#include <vector>
#include <algorithm>
#include "patcher_core.h"
#include "bcd_utils.h"
#include "win_diskpart.h"

#ifdef _WIN32
#ifndef WIN32_LEAN_AND_MEAN
#define WIN32_LEAN_AND_MEAN
#endif
#include <windows.h>
#endif

namespace winpe {
namespace winnt {

enum class CompactMode {
    None     = 0, // Standard uncompressed NTFS install
    Xpress4K = 1, // Fast, good balance (~25% smaller)
    Xpress8K = 2, // Balanced (~30% smaller)
    Xpress16K = 3,// Higher compression (~34% smaller)
    Lzx      = 4, // Maximum CompactOS compression (~40% smaller, ideal for SSDs)
};

static inline const char* CompactModeLabel(CompactMode m) {
    switch (m) {
        case CompactMode::Xpress4K:  return "Compact:XPRESS4K";
        case CompactMode::Xpress8K:  return "Compact:XPRESS8K";
        case CompactMode::Xpress16K: return "Compact:XPRESS16K";
        case CompactMode::Lzx:       return "Compact:LZX";
        default:                     return "None (Standard)";
    }
}

struct WinNtSetupOptions {
    std::string sourceWim;                // install.wim, install.esd, or boot.wim
    int         imageIndex      = 1;      // 1-based WIM edition index
    std::string bootDrive;                // Boot/ESP partition drive (e.g. "W:" or "E:")
    std::string installDrive;             // Target OS drive (e.g. "E:\\") or VHDX path if installToVhd
    bool        installToVhd    = false;  // Create & install directly into a VHD/VHDX
    bool        bootOnly        = false;  // Install/repair ONLY UEFI/BIOS bootloader for existing \Windows (skip WIM apply!)
    bool        applyTweaksOnBootOnly = false; // Optional: also apply checked offline registry tweaks in Boot-Only mode
    int         vhdSizeMb       = 30720;  // Default 30 GB expandable VHDX for full Windows
    CompactMode compactMode     = CompactMode::None;
    std::string firmwareMode    = "ALL";  // "ALL", "UEFI", "BIOS"
    std::string bootMenuTitle;            // Auto-filled from selected WIM edition if empty

    // WinNTSetup Unattended Setup
    bool        useUnattend           = true;
    std::string customUnattendPath;       // If non-empty, copies this XML instead of generating
    std::string localUsername         = "Admin";
    std::string localPassword         = "";
    std::string computerName          = "WIN-BOOTDECK";
    std::string locale                = "en-US";

    // Win11 Hardware & OOBE Bypasses (offline registry)
    bool        bypassWin11HwChecks   = true; // Bypass TPM 2.0, Secure Boot, RAM, CPU, Storage
    bool        bypassMsaNro          = true; // Bypass Microsoft Account requirement (BypassNRO)

    // WinNTSetup Offline Tweaks
    bool        disableBitLocker      = true; // Prevent automatic BitLocker device encryption
    bool        classicContextMenu    = true; // Restore classic right-click menu on Win11
    bool        showFileExtensions    = true; // Show file extensions in Explorer
    bool        disableTelemetry      = false;// Set AllowTelemetry = 0
    bool        disableHibernation    = false;// Disable hiberfil.sys

    // Optional Drivers & $OEM$ folders
    std::string driversDir;               // Folder containing .inf drivers to inject
    std::string oemDir;                   // $OEM$ folder ($$ -> \Windows, $1 -> target root)

    // Bootloader & Kernel BCD Flags (Test Mode, Integrity Checks, Legacy F8, Hypervisor, Debug, SOS, Boot Log)
    bool        configureBoot         = true;
    bool        bcdTestSigning        = false;
    bool        bcdNoIntegrityChecks  = false;
    bool        bcdLegacyBootMenu     = false;
    bool        bcdDetectHal          = true;
    bool        bcdDisableHypervisor  = false;
    bool        bcdKernelDebug        = false;
    bool        bcdVerboseSos         = false;
    bool        bcdBootLog            = false;
};

// Traffic-light readiness indicator (WinNTSetup-style visual feedback for beginners)
// 0 = Red (Missing/Invalid), 1 = Amber (Warning/Info), 2 = Green (Ready)
struct ReadinessLights {
    int         sourceLight  = 0;
    std::string sourceHint   = "Pick an install.wim, install.esd, or boot.wim";
    int         bootLight    = 0;
    std::string bootHint     = "Select Boot / ESP drive (FAT32 for UEFI or active NTFS for BIOS)";
    int         installLight = 0;
    std::string installHint  = "Select Target NTFS installation drive (or VHDX file)";
};

static inline std::string XmlEscape(const std::string& s) {
    std::string out;
    for (char c : s) {
        if (c == '&')      out += "&amp;";
        else if (c == '<') out += "&lt;";
        else if (c == '>') out += "&gt;";
        else if (c == '"') out += "&quot;";
        else if (c == '\'') out += "&apos;";
        else               out.push_back(c);
    }
    return out;
}

// Generate a clean, valid Windows 7-11 OOBE unattend.xml (skips EULA/network/MSA, creates local Admin)
static inline std::string BuildBeginnerUnattendXml(const WinNtSetupOptions& opt, bool isX86) {
    const char* arch = isX86 ? "x86" : "amd64";
    std::string user = opt.localUsername.empty() ? "Admin" : XmlEscape(opt.localUsername);
    std::string pass = XmlEscape(opt.localPassword);
    std::string comp = opt.computerName.empty() ? "WIN-BOOTDECK" : XmlEscape(opt.computerName);
    std::string loc  = opt.locale.empty() ? "en-US" : XmlEscape(opt.locale);

    std::string xml;
    xml += "<?xml version=\"1.0\" encoding=\"utf-8\"?>\r\n";
    xml += "<unattend xmlns=\"urn:schemas-microsoft-com:unattend\">\r\n";
    xml += "  <settings pass=\"specialize\">\r\n";
    xml += "    <component name=\"Microsoft-Windows-Shell-Setup\" processorArchitecture=\"" + std::string(arch) +
           "\" publicKeyToken=\"31bf3856ad364e35\" language=\"neutral\" versionScope=\"nonSxS\">\r\n";
    xml += "      <ComputerName>" + comp + "</ComputerName>\r\n";
    xml += "    </component>\r\n";
    xml += "  </settings>\r\n";
    xml += "  <settings pass=\"oobeSystem\">\r\n";
    xml += "    <component name=\"Microsoft-Windows-International-Core\" processorArchitecture=\"" + std::string(arch) +
           "\" publicKeyToken=\"31bf3856ad364e35\" language=\"neutral\" versionScope=\"nonSxS\">\r\n";
    xml += "      <InputLocale>" + loc + "</InputLocale>\r\n";
    xml += "      <SystemLocale>" + loc + "</SystemLocale>\r\n";
    xml += "      <UILanguage>" + loc + "</UILanguage>\r\n";
    xml += "      <UserLocale>" + loc + "</UserLocale>\r\n";
    xml += "    </component>\r\n";
    xml += "    <component name=\"Microsoft-Windows-Shell-Setup\" processorArchitecture=\"" + std::string(arch) +
           "\" publicKeyToken=\"31bf3856ad364e35\" language=\"neutral\" versionScope=\"nonSxS\">\r\n";
    xml += "      <OOBE>\r\n";
    xml += "        <HideEULAPage>true</HideEULAPage>\r\n";
    xml += "        <HideLocalAccountScreen>false</HideLocalAccountScreen>\r\n";
    xml += "        <HideOEMRegistrationScreen>true</HideOEMRegistrationScreen>\r\n";
    xml += "        <HideOnlineAccountScreens>true</HideOnlineAccountScreens>\r\n";
    xml += "        <HideWirelessSetupInOOBE>true</HideWirelessSetupInOOBE>\r\n";
    xml += "        <ProtectYourPC>3</ProtectYourPC>\r\n";
    xml += "      </OOBE>\r\n";
    xml += "      <UserAccounts>\r\n";
    xml += "        <LocalAccounts>\r\n";
    xml += "          <LocalAccount wcm:action=\"add\" xmlns:wcm=\"http://schemas.microsoft.com/WMIConfig/2002/State\">\r\n";
    xml += "            <Name>" + user + "</Name>\r\n";
    xml += "            <Group>Administrators</Group>\r\n";
    xml += "            <Password><Value>" + pass + "</Value><PlainText>true</PlainText></Password>\r\n";
    xml += "          </LocalAccount>\r\n";
    xml += "        </LocalAccounts>\r\n";
    xml += "      </UserAccounts>\r\n";
    xml += "    </component>\r\n";
    xml += "  </settings>\r\n";
    xml += "</unattend>\r\n";
    return xml;
}

#ifdef _WIN32

static inline std::wstring WnUtf8ToW(const std::string& s) {
    if (s.empty()) return L"";
    int n = MultiByteToWideChar(CP_UTF8, 0, s.c_str(), -1, NULL, 0);
    if (n <= 0) return L"";
    std::wstring w(n - 1, L'\0');
    MultiByteToWideChar(CP_UTF8, 0, s.c_str(), -1, &w[0], n);
    return w;
}

static inline void WnEnablePriv(const wchar_t* name) {
    HANDLE hTok = NULL;
    if (!OpenProcessToken(GetCurrentProcess(), TOKEN_ADJUST_PRIVILEGES | TOKEN_QUERY, &hTok)) return;
    LUID luid = {};
    if (LookupPrivilegeValueW(NULL, name, &luid)) {
        TOKEN_PRIVILEGES tp = {};
        tp.PrivilegeCount = 1;
        tp.Privileges[0].Luid = luid;
        tp.Privileges[0].Attributes = SE_PRIVILEGE_ENABLED;
        AdjustTokenPrivileges(hTok, FALSE, &tp, sizeof(tp), NULL, NULL);
    }
    CloseHandle(hTok);
}

static inline bool WnSetDword(HKEY hHive, const wchar_t* sub, const wchar_t* name, DWORD val) {
    HKEY h = NULL;
    if (RegCreateKeyExW(hHive, sub, 0, NULL, 0, KEY_WRITE, NULL, &h, NULL) != ERROR_SUCCESS) return false;
    LONG rc = RegSetValueExW(h, name, 0, REG_DWORD, (const BYTE*)&val, sizeof(val));
    RegCloseKey(h);
    return rc == ERROR_SUCCESS;
}

static inline bool WnSetSz(HKEY hHive, const wchar_t* sub, const wchar_t* name, const wchar_t* val) {
    HKEY h = NULL;
    if (RegCreateKeyExW(hHive, sub, 0, NULL, 0, KEY_WRITE, NULL, &h, NULL) != ERROR_SUCCESS) return false;
    LONG rc = RegSetValueExW(h, name, 0, REG_SZ, (const BYTE*)val, (DWORD)((wcslen(val) + 1) * sizeof(wchar_t)));
    RegCloseKey(h);
    return rc == ERROR_SUCCESS;
}

static inline void WnCopyTree(const std::wstring& src, const std::wstring& dst) {
    DWORD a = GetFileAttributesW(src.c_str());
    if (a == INVALID_FILE_ATTRIBUTES) return;
    if (!(a & FILE_ATTRIBUTE_DIRECTORY)) {
        CopyFileW(src.c_str(), dst.c_str(), FALSE);
        return;
    }
    bootutil::EnsureDirRecursiveW(dst);
    WIN32_FIND_DATAW fd;
    HANDLE h = FindFirstFileW((src + L"\\*").c_str(), &fd);
    if (h == INVALID_HANDLE_VALUE) return;
    do {
        if (wcscmp(fd.cFileName, L".") == 0 || wcscmp(fd.cFileName, L"..") == 0) continue;
        std::wstring sC = src + L"\\" + fd.cFileName;
        std::wstring dC = dst + L"\\" + fd.cFileName;
        if (fd.dwFileAttributes & FILE_ATTRIBUTE_DIRECTORY) WnCopyTree(sC, dC);
        else CopyFileW(sC.c_str(), dC.c_str(), FALSE);
    } while (FindNextFileW(h, &fd));
    FindClose(h);
}

static inline DWORD WnRunProcessCapture(const std::wstring& cmdLine, LogCallback onLog) {
    SECURITY_ATTRIBUTES sa = { sizeof(sa), NULL, TRUE };
    HANDLE hR = NULL, hW = NULL;
    if (!CreatePipe(&hR, &hW, &sa, 0)) return (DWORD)-1;
    SetHandleInformation(hR, HANDLE_FLAG_INHERIT, 0);
    STARTUPINFOW si = {};
    si.cb = sizeof(si);
    si.dwFlags = STARTF_USESTDHANDLES | STARTF_USESHOWWINDOW;
    si.wShowWindow = SW_HIDE;
    si.hStdOutput = hW;
    si.hStdError  = hW;
    PROCESS_INFORMATION pi = {};
    std::wstring m = cmdLine;
    BOOL ok = CreateProcessW(NULL, &m[0], NULL, NULL, TRUE, CREATE_NO_WINDOW, NULL, NULL, &si, &pi);
    CloseHandle(hW);
    if (!ok) { CloseHandle(hR); return (DWORD)-1; }
    char buf[512]; DWORD br = 0; std::string acc;
    while (ReadFile(hR, buf, sizeof(buf) - 1, &br, NULL) && br > 0) {
        buf[br] = '\0'; acc += buf;
        size_t nl;
        while ((nl = acc.find('\n')) != std::string::npos) {
            std::string ln = acc.substr(0, nl);
            while (!ln.empty() && (ln.back() == '\r' || ln.back() == '\n')) ln.pop_back();
            if (!ln.empty() && onLog) onLog("  " + ln);
            acc.erase(0, nl + 1);
        }
    }
    WaitForSingleObject(pi.hProcess, INFINITE);
    DWORD rc = 0;
    GetExitCodeProcess(pi.hProcess, &rc);
    CloseHandle(pi.hThread);
    CloseHandle(pi.hProcess);
    CloseHandle(hR);
    return rc;
}

static inline ReadinessLights EvaluateWinNtReadinessWin32(
    const std::string& srcPath,
    const std::string& bootDrive,
    const std::string& installDrive,
    bool isVhdMode,
    bool isBootOnly = false)
{
    ReadinessLights r;
    // 1. Source WIM/ESD
    if (isBootOnly) {
        r.sourceLight = 2;
        r.sourceHint  = "Skipped — Boot-Only mode (uses existing \\Windows on Install Drive)";
    } else if (!srcPath.empty()) {
        std::wstring ws = WnUtf8ToW(srcPath);
        DWORD a = GetFileAttributesW(ws.c_str());
        if (a != INVALID_FILE_ATTRIBUTES && !(a & FILE_ATTRIBUTE_DIRECTORY)) {
            WimInfo wi = ParseWimFile(srcPath.c_str());
            if (wi.valid) {
                r.sourceLight = 2;
                r.sourceHint  = "Ready (" + std::to_string(wi.imageCount) + " edition(s), " + wi.compressionName + ")";
            } else {
                r.sourceLight = 1;
                r.sourceHint  = "File found, could not read WIM header";
            }
        } else {
            r.sourceLight = 0;
            r.sourceHint  = "Source WIM/ESD file not found";
        }
    }

    // 2. Boot Drive
    if (!bootDrive.empty() && bootDrive.size() >= 2 && bootDrive[1] == ':') {
        std::wstring br = WnUtf8ToW(bootDrive.substr(0, 2) + "\\");
        wchar_t fs[32] = {};
        if (GetVolumeInformationW(br.c_str(), NULL, 0, NULL, NULL, NULL, fs, 32)) {
            std::string fsU = bootutil::DpWToUtf8(fs);
            if (_stricmp(fsU.c_str(), "FAT32") == 0) {
                r.bootLight = 2;
                r.bootHint  = "Ready (" + bootDrive.substr(0, 2) + " FAT32 — UEFI + BIOS compatible)";
            } else if (_stricmp(fsU.c_str(), "NTFS") == 0) {
                r.bootLight = 2;
                r.bootHint  = "Ready (" + bootDrive.substr(0, 2) + " NTFS — BIOS/UEFI NTFS boot)";
            } else {
                r.bootLight = 1;
                r.bootHint  = "Warning: " + bootDrive.substr(0, 2) + " is " + fsU + " (FAT32/NTFS recommended)";
            }
        } else {
            r.bootLight = 0;
            r.bootHint  = "Boot drive " + bootDrive.substr(0, 2) + " is not accessible";
        }
    } else if (isVhdMode) {
        r.bootLight = 2;
        r.bootHint  = "Auto-created inside VHD/VHDX (100 MB FAT32 ESP)";
    }

    // 3. Install Drive / VHDX
    if (isVhdMode && !isBootOnly) {
        if (!installDrive.empty()) {
            r.installLight = 2;
            r.installHint  = "Ready (will create new VHD/VHDX at target path)";
        }
    } else if (!installDrive.empty() && installDrive.size() >= 2 && installDrive[1] == ':') {
        std::wstring ir = WnUtf8ToW(installDrive.substr(0, 2) + "\\");
        wchar_t fs[32] = {};
        ULARGE_INTEGER freeB = {}, totB = {};
        if (GetVolumeInformationW(ir.c_str(), NULL, 0, NULL, NULL, NULL, fs, 32)) {
            GetDiskFreeSpaceExW(ir.c_str(), &freeB, &totB, NULL);
            double freeGb = (double)freeB.QuadPart / (1024.0 * 1024.0 * 1024.0);
            std::string fsU = bootutil::DpWToUtf8(fs);
            char fb[96];
            snprintf(fb, sizeof(fb), "%s (%s, %.1f GB free)", installDrive.substr(0, 2).c_str(), fsU.c_str(), freeGb);
            if (isBootOnly) {
                bool hasWin = (GetFileAttributesW((ir + L"Windows\\System32\\winload.efi").c_str()) != INVALID_FILE_ATTRIBUTES ||
                               GetFileAttributesW((ir + L"Windows\\System32\\Boot\\winload.efi").c_str()) != INVALID_FILE_ATTRIBUTES ||
                               GetFileAttributesW((ir + L"Windows\\System32\\winload.exe").c_str()) != INVALID_FILE_ATTRIBUTES);
                r.installLight = hasWin ? 2 : 0;
                r.installHint  = hasWin ? (std::string("Ready (Existing \\Windows detected on ") + installDrive.substr(0, 2) + ")")
                                        : (std::string("No \\Windows installation found on ") + installDrive.substr(0, 2));
            } else if (_stricmp(fsU.c_str(), "NTFS") != 0) {
                r.installLight = 0;
                r.installHint  = std::string(fb) + " — Windows requires NTFS!";
            } else if (freeGb < 12.0) {
                r.installLight = 1;
                r.installHint  = std::string(fb) + " — Low space for full OS (use CompactOS or WinPE)";
            } else {
                r.installLight = 2;
                r.installHint  = std::string("Ready: ") + fb;
            }
        }
    }
    return r;
}

// Execute complete WinNTSetup-style Windows 7-11 OS Deployment (or Boot-Only Repair/Install!)
static inline PatchResult ExecuteWinNtSetupWin32(
    const WinNtSetupOptions& opt,
    LogCallback onLog,
    ProgressCallback onProgress)
{
    PatchResult res;
    auto log  = [&](const std::string& m) { if (onLog) onLog(m); };
    auto prog = [&](int p, const std::string& s) { if (onProgress) onProgress(p, s); };

    WnEnablePriv(SE_BACKUP_NAME);
    WnEnablePriv(SE_RESTORE_NAME);
    WnEnablePriv(SE_MANAGE_VOLUME_NAME);

    if (opt.bootOnly) {
        log("=== WinNTSetup Boot-Only Mode (Native C++17 bcdboot + bootsect) ===");
        prog(10, "Inspecting existing Windows installation on " + opt.installDrive + "...");
        std::wstring targetRoot = WnUtf8ToW(opt.installDrive);
        if (targetRoot.size() == 2 && targetRoot[1] == L':') targetRoot += L"\\";
        std::wstring winDir = targetRoot + L"Windows";
        if (GetFileAttributesW(winDir.c_str()) == INVALID_FILE_ATTRIBUTES) {
            res.summary = "Boot-Only failed: no \\Windows directory found on " + opt.installDrive;
            log("[ERROR] " + res.summary);
            return res;
        }
        DetectedWinPeProfile prof = InspectWinPeTargetOrSource(bootutil::DpWToUtf8(targetRoot), 1);
        res.profile = prof;
        bool isWinPeTarget = (GetFileAttributesW((winDir + L"\\System32\\winpeshl.ini").c_str()) != INVALID_FILE_ATTRIBUTES ||
                              GetFileAttributesW((winDir + L"\\System32\\WinPEPersistSvc.exe").c_str()) != INVALID_FILE_ATTRIBUTES);
        std::string edName = opt.bootMenuTitle.empty()
            ? (isWinPeTarget ? (prof.distroLabel + " (Persistent Disk)") : ("Windows (" + prof.osLabel + ")"))
            : opt.bootMenuTitle;
        log("[INFO] Existing OS  : " + prof.osLabel + " [" + prof.archLabel + "]" + (isWinPeTarget ? " (WinPE)" : " (Full Windows)"));
        log("[INFO] Boot Target  : " + (opt.bootDrive.empty() ? opt.installDrive : opt.bootDrive) + " (Firmware=" + opt.firmwareMode + ")");

        std::wstring espDriveW = opt.bootDrive.empty() ? targetRoot.substr(0, 2) : WnUtf8ToW(opt.bootDrive).substr(0, 2);
        prog(55, "Installing UEFI/BIOS bootloader & BCD natively (zero external EXEs)...");
        bootutil::NativeBcdBootOptions bopt;
        bopt.winDir       = winDir;
        bopt.espDrive     = espDriveW;
        bopt.firmwareMode = opt.firmwareMode;
        bopt.description  = edName;
        bopt.locale       = opt.locale;
        bopt.winpeMode    = isWinPeTarget;
        bopt.archCode     = prof.archCode;
        bool ok = bootutil::RunNativeBcdBootWin32(bopt, onLog);
        res.success = ok;
        res.summary = ok ? ("Installed bootloader only for " + opt.installDrive + " -> " + bootutil::DpWToUtf8(espDriveW))
                         : "Boot-Only installation failed (check target \\Windows & ESP drive).";
        prog(100, ok ? "Boot-Only Complete!" : "Boot-Only Failed.");
        log("=== " + res.summary + " ===");
        return res;
    }

    log("=== WinNTSetup Mode (Native C++17 Studio v" WPP_VERSION_STR ") ===");
    prog(5, "Inspecting source Windows WIM/ESD metadata...");

    WimInfo wim = ParseWimFile(opt.sourceWim.c_str());
    DetectedWinPeProfile prof = DetectWinPeProfileFromWim(wim, opt.imageIndex, opt.sourceWim);
    res.profile = prof;

    std::string edName = prof.osLabel;
    for (const auto& img : wim.images) {
        if (img.index == opt.imageIndex && !img.name.empty()) { edName = img.name; break; }
    }
    log("[INFO] Selected Edition : [" + std::to_string(opt.imageIndex) + "] " + edName + " (" + prof.archLabel + ")");
    log("[INFO] CompactOS Mode   : " + std::string(CompactModeLabel(opt.compactMode)));

    std::wstring targetRoot;
    std::wstring espDriveW;
    bool mountedVhd = false;

    if (opt.installToVhd) {
        prog(12, "Creating & partitioning VHD/VHDX natively (virtdisk.dll + IOCTL_DISK)...");
        auto vr = bootutil::CreateAndMountBootVhdNativeWin32(
            WnUtf8ToW(opt.installDrive), opt.vhdSizeMb, prof.supportsUefi, onLog);
        if (!vr.success) {
            res.summary = "VHD/VHDX creation failed: " + vr.error;
            log("[ERROR] " + res.summary);
            return res;
        }
        targetRoot = vr.osDrive;
        espDriveW  = vr.espDrive.empty() ? vr.osDrive.substr(0, 2) : vr.espDrive.substr(0, 2);
        mountedVhd = true;
    } else {
        targetRoot = WnUtf8ToW(opt.installDrive);
        if (targetRoot.size() == 2 && targetRoot[1] == L':') targetRoot += L"\\";
        espDriveW = opt.bootDrive.empty() ? targetRoot.substr(0, 2) : WnUtf8ToW(opt.bootDrive).substr(0, 2);
    }

    // 1. Apply Windows WIM/ESD Image
    prog(20, "Applying Windows image to " + bootutil::DpWToUtf8(targetRoot) + "...");
    bool applied = false;
    if (opt.compactMode == CompactMode::None) {
        applied = bootutil::ApplyWimNativeWin32(WnUtf8ToW(opt.sourceWim), opt.imageIndex, targetRoot, onLog, onProgress, 20, 62);
    }
    if (!applied) {
        wchar_t cmd[2048];
        _snwprintf_s(cmd, _countof(cmd), _TRUNCATE,
            L"dism.exe /Apply-Image /ImageFile:\"%s\" /Index:%d /ApplyDir:\"%s\"%s",
            WnUtf8ToW(opt.sourceWim).c_str(), opt.imageIndex, targetRoot.c_str(),
            (opt.compactMode != CompactMode::None) ? L" /Compact" : L"");
        log("[INFO] Applying image via DISM" + std::string(opt.compactMode != CompactMode::None ? " (/Compact)" : "") + "...");
        DWORD rc = WnRunProcessCapture(cmd, onLog);
        if (rc != 0) {
            res.summary = "Image apply failed (exit code " + std::to_string(rc) + ")";
            log("[ERROR] " + res.summary);
            if (mountedVhd) bootutil::DetachVhdNativeWin32(WnUtf8ToW(opt.installDrive), onLog);
            return res;
        }
    }
    log("[OK] Windows OS image applied to " + bootutil::DpWToUtf8(targetRoot));

    // 2. Apply WinNTSetup Offline Registry Tweaks & Win11 Hardware Bypasses
    prog(68, "Applying WinNTSetup offline registry tweaks & hardware bypasses...");
    std::wstring sysHive = targetRoot + L"Windows\\System32\\config\\SYSTEM";
    std::wstring swHive  = targetRoot + L"Windows\\System32\\config\\SOFTWARE";
    std::wstring usrHive = targetRoot + L"Users\\Default\\NTUSER.DAT";

    if (opt.bypassWin11HwChecks || opt.disableBitLocker || opt.disableHibernation) {
        const wchar_t* kSysMnt = L"WPP_WINNT_SYS";
        RegUnLoadKeyW(HKEY_LOCAL_MACHINE, kSysMnt);
        if (RegLoadKeyW(HKEY_LOCAL_MACHINE, kSysMnt, sysHive.c_str()) == ERROR_SUCCESS) {
            HKEY hSys = NULL;
            if (RegOpenKeyExW(HKEY_LOCAL_MACHINE, kSysMnt, 0, KEY_ALL_ACCESS, &hSys) == ERROR_SUCCESS) {
                if (opt.bypassWin11HwChecks) {
                    WnSetDword(hSys, L"Setup\\LabConfig", L"BypassTPMCheck", 1);
                    WnSetDword(hSys, L"Setup\\LabConfig", L"BypassSecureBootCheck", 1);
                    WnSetDword(hSys, L"Setup\\LabConfig", L"BypassRAMCheck", 1);
                    WnSetDword(hSys, L"Setup\\LabConfig", L"BypassCPUCheck", 1);
                    WnSetDword(hSys, L"Setup\\LabConfig", L"BypassStorageCheck", 1);
                    WnSetDword(hSys, L"Setup\\MoSetup",   L"AllowUpgradesWithUnsupportedTPMOrCPU", 1);
                    log("[OK] Patched Win11 LabConfig hardware bypasses (TPM 2.0 / SecureBoot / RAM / CPU)");
                }
                if (opt.disableBitLocker) {
                    WnSetDword(hSys, L"ControlSet001\\Control\\BitLocker", L"PreventDeviceEncryption", 1);
                    log("[OK] Disabled automatic BitLocker device encryption (PreventDeviceEncryption=1)");
                }
                if (opt.disableHibernation) {
                    WnSetDword(hSys, L"ControlSet001\\Control\\Power", L"HibernateEnabled", 0);
                    log("[OK] Disabled hibernation (HibernateEnabled=0)");
                }
                RegFlushKey(hSys);
                RegCloseKey(hSys);
            }
            RegUnLoadKeyW(HKEY_LOCAL_MACHINE, kSysMnt);
        }
    }

    if (opt.bypassMsaNro || opt.disableTelemetry) {
        const wchar_t* kSwMnt = L"WPP_WINNT_SW";
        RegUnLoadKeyW(HKEY_LOCAL_MACHINE, kSwMnt);
        if (RegLoadKeyW(HKEY_LOCAL_MACHINE, kSwMnt, swHive.c_str()) == ERROR_SUCCESS) {
            HKEY hSw = NULL;
            if (RegOpenKeyExW(HKEY_LOCAL_MACHINE, kSwMnt, 0, KEY_ALL_ACCESS, &hSw) == ERROR_SUCCESS) {
                if (opt.bypassMsaNro) {
                    WnSetDword(hSw, L"Microsoft\\Windows\\CurrentVersion\\OOBE", L"BypassNRO", 1);
                    log("[OK] Enabled OOBE BypassNRO (local account allowed without internet/MSA)");
                }
                if (opt.disableTelemetry) {
                    WnSetDword(hSw, L"Policies\\Microsoft\\Windows\\DataCollection", L"AllowTelemetry", 0);
                    log("[OK] Set AllowTelemetry=0 policy");
                }
                RegFlushKey(hSw);
                RegCloseKey(hSw);
            }
            RegUnLoadKeyW(HKEY_LOCAL_MACHINE, kSwMnt);
        }
    }

    if (opt.classicContextMenu || opt.showFileExtensions) {
        const wchar_t* kUsrMnt = L"WPP_WINNT_USR";
        RegUnLoadKeyW(HKEY_LOCAL_MACHINE, kUsrMnt);
        if (RegLoadKeyW(HKEY_LOCAL_MACHINE, kUsrMnt, usrHive.c_str()) == ERROR_SUCCESS) {
            HKEY hUsr = NULL;
            if (RegOpenKeyExW(HKEY_LOCAL_MACHINE, kUsrMnt, 0, KEY_ALL_ACCESS, &hUsr) == ERROR_SUCCESS) {
                if (opt.classicContextMenu) {
                    WnSetSz(hUsr, L"Software\\Classes\\CLSID\\{86ca1aa0-34aa-4e8b-a509-50c905bae2a2}\\InprocServer32", L"", L"");
                    log("[OK] Enabled Win11 Classic Right-Click Context Menu for default user");
                }
                if (opt.showFileExtensions) {
                    WnSetDword(hUsr, L"Software\\Microsoft\\Windows\\CurrentVersion\\Explorer\\Advanced", L"HideFileExt", 0);
                    log("[OK] Enabled Show File Extensions in Explorer");
                }
                RegFlushKey(hUsr);
                RegCloseKey(hUsr);
            }
            RegUnLoadKeyW(HKEY_LOCAL_MACHINE, kUsrMnt);
        }
    }

    // 3. Deploy Unattend.xml (custom or beginner auto-generated)
    if (opt.useUnattend) {
        prog(76, "Installing Unattend.xml into \\Windows\\Panther\\...");
        std::wstring panther = targetRoot + L"Windows\\Panther";
        bootutil::EnsureDirRecursiveW(panther);
        std::wstring dstXml = panther + L"\\unattend.xml";
        if (!opt.customUnattendPath.empty()) {
            if (CopyFileW(WnUtf8ToW(opt.customUnattendPath).c_str(), dstXml.c_str(), FALSE)) {
                log("[OK] Copied custom unattend.xml -> " + bootutil::DpWToUtf8(dstXml));
            }
        } else {
            std::string xml = BuildBeginnerUnattendXml(opt, prof.archCode == 0);
            HANDLE hf = CreateFileW(dstXml.c_str(), GENERIC_WRITE, 0, NULL, CREATE_ALWAYS, FILE_ATTRIBUTE_NORMAL, NULL);
            if (hf != INVALID_HANDLE_VALUE) {
                DWORD bw = 0;
                WriteFile(hf, xml.data(), (DWORD)xml.size(), &bw, NULL);
                CloseHandle(hf);
                log("[OK] Generated Beginner Local-Account unattend.xml (User=" + opt.localUsername + ", PC=" + opt.computerName + ")");
            }
        }
    }

    // 4. Optional $OEM$ folder deployment ($$ -> \Windows, $1 -> target root)
    if (!opt.oemDir.empty()) {
        prog(80, "Copying $OEM$ customization folder...");
        std::wstring oemW = WnUtf8ToW(opt.oemDir);
        WnCopyTree(oemW + L"\\$$", targetRoot + L"Windows");
        WnCopyTree(oemW + L"\\$1", targetRoot);
        log("[OK] Deployed $OEM$ customizations from " + opt.oemDir);
    }

    // 5. Optional Offline Driver Injection
    if (!opt.driversDir.empty()) {
        prog(84, "Injecting offline drivers...");
        wchar_t dcmd[2048];
        _snwprintf_s(dcmd, _countof(dcmd), _TRUNCATE,
            L"dism.exe /Image:\"%s\" /Add-Driver /Driver:\"%s\" /Recurse /ForceUnsigned",
            targetRoot.c_str(), WnUtf8ToW(opt.driversDir).c_str());
        DWORD rc = WnRunProcessCapture(dcmd, onLog);
        log(rc == 0 ? "[OK] Injected offline drivers cleanly" : "[WARN] Driver injection returned code " + std::to_string(rc));
    }

    // 6. Native C++ bcdboot + bcdedit + bootsect Bootloader Installation (winpeMode = false for full Windows!)
    if (opt.configureBoot) {
        prog(90, "Installing UEFI/BIOS bootloader natively (C++ bcdboot + bootsect)...");
        bootutil::NativeBcdBootOptions bopt;
        bopt.winDir            = targetRoot + L"Windows";
        bopt.espDrive          = espDriveW;
        bopt.firmwareMode      = opt.firmwareMode;
        bopt.description       = opt.bootMenuTitle.empty() ? edName : opt.bootMenuTitle;
        bopt.locale            = opt.locale;
        bopt.winpeMode         = false; // Full Windows OS boot!
        bopt.archCode          = prof.archCode;
        bopt.testSigning       = opt.bcdTestSigning;
        bopt.noIntegrityChecks = opt.bcdNoIntegrityChecks;
        bopt.legacyBootMenu    = opt.bcdLegacyBootMenu;
        bopt.detectHal         = opt.bcdDetectHal;
        bopt.disableHypervisor = opt.bcdDisableHypervisor;
        bopt.kernelDebug       = opt.bcdKernelDebug;
        bopt.verboseSos        = opt.bcdVerboseSos;
        bopt.bootLog           = opt.bcdBootLog;
        bootutil::RunNativeBcdBootWin32(bopt, onLog);
    }

    if (mountedVhd) {
        if (!espDriveW.empty() && espDriveW != targetRoot.substr(0, 2)) {
            std::wstring m = espDriveW + L"\\";
            DeleteVolumeMountPointW(m.c_str());
        }
        DeleteVolumeMountPointW(targetRoot.c_str());
        bootutil::DetachVhdNativeWin32(WnUtf8ToW(opt.installDrive), onLog);
    }

    res.success = true;
    res.summary = "WinNTSetup deployment complete: " + edName + " -> " + opt.installDrive;
    prog(100, "Complete!");
    log("=== " + res.summary + " ===");
    return res;
}

#endif // _WIN32

} // namespace winnt
} // namespace winpe
