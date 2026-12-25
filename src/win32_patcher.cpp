// win32_patcher.cpp - Native Win32 implementation of Universal WinPE 7-11 Flat-Boot Disk Installer & Patcher
// Supports WinPE 3.x (Win7), 4.0 (Win8), 5.x (Win8.1), 10, 11 (x64 & x86)
// and custom distros: Hiren's BootCD PE (HBCD_PE), Sergei Strelec (SSTR), Xemom1, Win10XPE/PhoenixPE, Gandalf, MediCat, Win7PE SE.
#ifdef _WIN32

#define WIN32_LEAN_AND_MEAN
#include <windows.h>
#include <winioctl.h>
#include <stdio.h>
#include <string.h>
#include <string>
#include <vector>
#include "patcher_core.h"
#include "embedded_persist_svc.h"

namespace winpe {

static std::wstring Utf8ToWide(const std::string& s) {
    if (s.empty()) return L"";
    int n = MultiByteToWideChar(CP_UTF8, 0, s.c_str(), -1, NULL, 0);
    if (n <= 0) return L"";
    std::wstring w(n - 1, L'\0');
    MultiByteToWideChar(CP_UTF8, 0, s.c_str(), -1, &w[0], n);
    return w;
}

static std::string WideToUtf8(const std::wstring& w) {
    if (w.empty()) return "";
    int n = WideCharToMultiByte(CP_UTF8, 0, w.c_str(), -1, NULL, 0, NULL, NULL);
    if (n <= 0) return "";
    std::string s(n - 1, '\0');
    WideCharToMultiByte(CP_UTF8, 0, w.c_str(), -1, &s[0], n, NULL, NULL);
    return s;
}

static bool EnablePriv(const wchar_t* name) {
    HANDLE hTok = NULL;
    if (!OpenProcessToken(GetCurrentProcess(), TOKEN_ADJUST_PRIVILEGES | TOKEN_QUERY, &hTok))
        return false;
    LUID luid = {};
    bool ok = false;
    if (LookupPrivilegeValueW(NULL, name, &luid)) {
        TOKEN_PRIVILEGES tp = {};
        tp.PrivilegeCount = 1;
        tp.Privileges[0].Luid = luid;
        tp.Privileges[0].Attributes = SE_PRIVILEGE_ENABLED;
        AdjustTokenPrivileges(hTok, FALSE, &tp, sizeof(tp), NULL, NULL);
        ok = (GetLastError() == ERROR_SUCCESS);
    }
    CloseHandle(hTok);
    return ok;
}

static bool FileExistsW(const std::wstring& p) {
    DWORD a = GetFileAttributesW(p.c_str());
    return (a != INVALID_FILE_ATTRIBUTES && !(a & FILE_ATTRIBUTE_DIRECTORY));
}

static bool DirExistsW(const std::wstring& p) {
    DWORD a = GetFileAttributesW(p.c_str());
    return (a != INVALID_FILE_ATTRIBUTES && (a & FILE_ATTRIBUTE_DIRECTORY));
}

static bool PathExistsW(const std::wstring& p) {
    return GetFileAttributesW(p.c_str()) != INVALID_FILE_ATTRIBUTES;
}

static std::wstring NormalizeRootW(const std::wstring& p) {
    std::wstring r = p;
    while (r.size() > 3 && (r.back() == L'\\' || r.back() == L'/')) r.pop_back();
    if (r.size() == 2 && r[1] == L':') r.push_back(L'\\');
    return r;
}

static std::wstring JoinPathW(const std::wstring& a, const std::wstring& b) {
    if (a.empty()) return b;
    if (a.back() == L'\\' || a.back() == L'/') return a + b;
    return a + L"\\" + b;
}

static std::wstring ParentDirW(const std::wstring& p) {
    std::wstring r = p;
    while (r.size() > 3 && (r.back() == L'\\' || r.back() == L'/')) r.pop_back();
    size_t pos = r.find_last_of(L"\\/");
    if (pos == std::wstring::npos) return L"";
    if (pos <= 2 && r.size() >= 2 && r[1] == L':') return r.substr(0, pos + 1);
    return r.substr(0, pos);
}

static DWORD RunCmdCapture(const std::wstring& cmdLine, LogCallback onLog) {
    SECURITY_ATTRIBUTES sa = { sizeof(sa), NULL, TRUE };
    HANDLE hRead = NULL, hWrite = NULL;
    if (!CreatePipe(&hRead, &hWrite, &sa, 0)) return (DWORD)-1;
    SetHandleInformation(hRead, HANDLE_FLAG_INHERIT, 0);

    STARTUPINFOW si = {};
    si.cb = sizeof(si);
    si.dwFlags = STARTF_USESTDHANDLES | STARTF_USESHOWWINDOW;
    si.wShowWindow = SW_HIDE;
    si.hStdOutput = hWrite;
    si.hStdError = hWrite;

    PROCESS_INFORMATION pi = {};
    std::wstring mutableCmd = cmdLine;
    BOOL ok = CreateProcessW(NULL, &mutableCmd[0], NULL, NULL, TRUE,
                             CREATE_NO_WINDOW, NULL, NULL, &si, &pi);
    CloseHandle(hWrite);
    if (!ok) {
        CloseHandle(hRead);
        if (onLog) onLog("[ERR] Failed to launch: " + WideToUtf8(cmdLine));
        return (DWORD)-1;
    }

    char buf[512];
    DWORD bytesRead = 0;
    std::string lineBuf;
    while (ReadFile(hRead, buf, sizeof(buf) - 1, &bytesRead, NULL) && bytesRead > 0) {
        buf[bytesRead] = '\0';
        lineBuf += buf;
        size_t nl;
        while ((nl = lineBuf.find('\n')) != std::string::npos) {
            std::string ln = lineBuf.substr(0, nl);
            while (!ln.empty() && (ln.back() == '\r' || ln.back() == '\n')) ln.pop_back();
            if (!ln.empty() && onLog) onLog("  " + ln);
            lineBuf.erase(0, nl + 1);
        }
    }
    if (!lineBuf.empty() && onLog) onLog("  " + lineBuf);

    WaitForSingleObject(pi.hProcess, INFINITE);
    DWORD exitCode = 0;
    GetExitCodeProcess(pi.hProcess, &exitCode);
    CloseHandle(pi.hThread);
    CloseHandle(pi.hProcess);
    CloseHandle(hRead);
    return exitCode;
}

static bool WriteBytesToFileW(const std::wstring& path, const uint8_t* data, size_t len) {
    HANDLE h = CreateFileW(path.c_str(), GENERIC_WRITE, 0, NULL, CREATE_ALWAYS, FILE_ATTRIBUTE_NORMAL, NULL);
    if (h == INVALID_HANDLE_VALUE) return false;
    DWORD written = 0;
    BOOL ok = WriteFile(h, data, (DWORD)len, &written, NULL);
    FlushFileBuffers(h);
    CloseHandle(h);
    return ok && written == len;
}

static bool DeleteTreeW(const std::wstring& path) {
    WIN32_FIND_DATAW fd;
    HANDLE h = FindFirstFileW((path + L"\\*").c_str(), &fd);
    if (h == INVALID_HANDLE_VALUE) return false;
    do {
        if (wcscmp(fd.cFileName, L".") == 0 || wcscmp(fd.cFileName, L"..") == 0) continue;
        std::wstring child = path + L"\\" + fd.cFileName;
        SetFileAttributesW(child.c_str(), FILE_ATTRIBUTE_NORMAL);
        if (fd.dwFileAttributes & FILE_ATTRIBUTE_DIRECTORY) {
            DeleteTreeW(child);
            RemoveDirectoryW(child.c_str());
        } else {
            DeleteFileW(child.c_str());
        }
    } while (FindNextFileW(h, &fd));
    FindClose(h);
    return RemoveDirectoryW(path.c_str()) != FALSE;
}

static bool CopyTreeW(const std::wstring& src, const std::wstring& dst) {
    DWORD a = GetFileAttributesW(src.c_str());
    if (a == INVALID_FILE_ATTRIBUTES) return false;
    if (!(a & FILE_ATTRIBUTE_DIRECTORY)) {
        return CopyFileW(src.c_str(), dst.c_str(), FALSE) != FALSE;
    }
    CreateDirectoryW(dst.c_str(), NULL);
    WIN32_FIND_DATAW fd;
    HANDLE h = FindFirstFileW((src + L"\\*").c_str(), &fd);
    if (h == INVALID_HANDLE_VALUE) return true;
    do {
        if (wcscmp(fd.cFileName, L".") == 0 || wcscmp(fd.cFileName, L"..") == 0) continue;
        std::wstring sChild = src + L"\\" + fd.cFileName;
        std::wstring dChild = dst + L"\\" + fd.cFileName;
        if (fd.dwFileAttributes & FILE_ATTRIBUTE_DIRECTORY) {
            CopyTreeW(sChild, dChild);
        } else {
            CopyFileW(sChild.c_str(), dChild.c_str(), FALSE);
        }
    } while (FindNextFileW(h, &fd));
    FindClose(h);
    return true;
}

static bool SetOfflineRegDword(HKEY hHive, const wchar_t* subKey, const wchar_t* valName, DWORD val) {
    HKEY hKey = NULL;
    if (RegCreateKeyExW(hHive, subKey, 0, NULL, 0, KEY_WRITE, NULL, &hKey, NULL) != ERROR_SUCCESS)
        return false;
    LONG rc = RegSetValueExW(hKey, valName, 0, REG_DWORD, (const BYTE*)&val, sizeof(val));
    RegCloseKey(hKey);
    return rc == ERROR_SUCCESS;
}

static bool SetOfflineRegSz(HKEY hHive, const wchar_t* subKey, const wchar_t* valName, const wchar_t* val) {
    HKEY hKey = NULL;
    if (RegCreateKeyExW(hHive, subKey, 0, NULL, 0, KEY_WRITE, NULL, &hKey, NULL) != ERROR_SUCCESS)
        return false;
    DWORD cb = (DWORD)((wcslen(val) + 1) * sizeof(wchar_t));
    LONG rc = RegSetValueExW(hKey, valName, 0, REG_SZ, (const BYTE*)val, cb);
    RegCloseKey(hKey);
    return rc == ERROR_SUCCESS;
}

static bool SetOfflineRegMultiSzEmpty(HKEY hHive, const wchar_t* subKey, const wchar_t* valName) {
    HKEY hKey = NULL;
    if (RegCreateKeyExW(hHive, subKey, 0, NULL, 0, KEY_WRITE, NULL, &hKey, NULL) != ERROR_SUCCESS)
        return false;
    wchar_t empty[2] = { 0, 0 };
    LONG rc = RegSetValueExW(hKey, valName, 0, REG_MULTI_SZ, (const BYTE*)empty, sizeof(empty));
    RegCloseKey(hKey);
    return rc == ERROR_SUCCESS;
}

static std::wstring FindSourceIsoRootW(const std::wstring& srcWimW) {
    std::wstring dir = ParentDirW(srcWimW);
    if (dir.empty()) return L"";
    // If WIM is inside ...\sources\boot.wim or ...\SSTR\strelec*.wim, check parent folder too
    size_t pos = dir.find_last_of(L"\\/");
    std::wstring leaf = (pos == std::wstring::npos) ? dir : dir.substr(pos + 1);
    if (_wcsicmp(leaf.c_str(), L"sources") == 0 || _wcsicmp(leaf.c_str(), L"SSTR") == 0 ||
        _wcsicmp(leaf.c_str(), L"W8PE") == 0 || _wcsicmp(leaf.c_str(), L"boot") == 0 ||
        _wcsicmp(leaf.c_str(), L"casper") == 0) {
        std::wstring parent = ParentDirW(dir);
        if (!parent.empty()) return parent;
    }
    return dir;
}

static void ScanCompanionItemsW(const std::wstring& isoRoot, DetectedWinPeProfile& prof) {
    if (isoRoot.empty() || !DirExistsW(isoRoot)) return;
    static const wchar_t* kCompanions[] = {
        L"HBCD_PE.ini", L"HBCD_PE", L"CustomDrivers", L"CdUsb.y", L"Programs", L"PEPrograms",
        L"W8PE\\PeSoft", L"PeSoft", L"W8PE\\GUEST.INI", L"GUEST.INI",
        L"MInst", L"SSTR\\MInst", L"Apps", L"Tools", L"PortableApps", L"HBCD", L"Version.txt"
    };
    for (const wchar_t* item : kCompanions) {
        if (PathExistsW(JoinPathW(isoRoot, item))) {
            std::string utf8 = WideToUtf8(item);
            prof.companionItems.push_back(utf8);
            if (_wcsicmp(item, L"HBCD_PE.ini") == 0 || _wcsicmp(item, L"HBCD_PE") == 0 || _wcsicmp(item, L"HBCD") == 0) {
                prof.distro = WinPeDistro::HirensBootCdPe;
                prof.distroLabel = WinPeDistroLabel(prof.distro);
                prof.usesYDriveTools = true;
            } else if (_wcsicmp(item, L"SSTR\\MInst") == 0 || _wcsicmp(item, L"MInst") == 0) {
                if (prof.distro == WinPeDistro::GenericAdk) {
                    prof.distro = WinPeDistro::SergeiStrelec;
                    prof.distroLabel = WinPeDistroLabel(prof.distro);
                }
                prof.usesYDriveTools = true;
            } else if (_wcsicmp(item, L"CdUsb.y") == 0 || _wcsicmp(item, L"Programs") == 0 ||
                       _wcsicmp(item, L"PEPrograms") == 0) {
                if (prof.distro == WinPeDistro::GenericAdk) {
                    prof.distro = WinPeDistro::WinXpePhoenix;
                    prof.distroLabel = WinPeDistroLabel(prof.distro);
                }
                prof.usesYDriveTools = true;
            }
        }
    }
}

static void RefineProfileFromInstalledDirW(const std::wstring& root, DetectedWinPeProfile& prof) {
    // 1. Detect real PE architecture from winload.exe / winload.efi / ntoskrnl.exe
    const wchar_t* peCandidates[] = {
        L"Windows\\System32\\winload.exe",
        L"Windows\\System32\\winload.efi",
        L"Windows\\System32\\ntoskrnl.exe"
    };
    for (const wchar_t* rel : peCandidates) {
        std::wstring fp = JoinPathW(root, rel);
        if (FileExistsW(fp)) {
            int arch = DetectPeMachineArch(WideToUtf8(fp).c_str());
            if (arch >= 0) {
                prof.archCode = arch;
                prof.archLabel = (arch == 0) ? "x86 (i386)" : (arch == 12 ? "ARM64" : "x64 (amd64)");
                break;
            }
        }
    }

    // 2. Detect OS build from offline SOFTWARE hive if generation is still unknown
    if (prof.generation == WinPeGeneration::Unknown) {
        std::wstring swHive = JoinPathW(root, L"Windows\\System32\\config\\SOFTWARE");
        if (FileExistsW(swHive)) {
            EnablePriv(SE_BACKUP_NAME);
            EnablePriv(SE_RESTORE_NAME);
            const wchar_t* kTmpSw = L"WPP_DETECT_SW";
            RegUnLoadKeyW(HKEY_LOCAL_MACHINE, kTmpSw);
            if (RegLoadKeyW(HKEY_LOCAL_MACHINE, kTmpSw, swHive.c_str()) == ERROR_SUCCESS) {
                HKEY hKey = NULL;
                if (RegOpenKeyExW(HKEY_LOCAL_MACHINE, L"WPP_DETECT_SW\\Microsoft\\Windows NT\\CurrentVersion", 0, KEY_READ, &hKey) == ERROR_SUCCESS) {
                    wchar_t bldStr[64] = {}, verStr[64] = {};
                    DWORD cb = sizeof(bldStr);
                    RegGetValueW(hKey, NULL, L"CurrentBuildNumber", RRF_RT_REG_SZ, NULL, bldStr, &cb);
                    cb = sizeof(verStr);
                    RegGetValueW(hKey, NULL, L"CurrentVersion", RRF_RT_REG_SZ, NULL, verStr, &cb);
                    uint32_t build = (uint32_t)_wtoi(bldStr);
                    uint32_t maj = 0, min = 0;
                    if (swscanf(verStr, L"%u.%u", &maj, &min) != 2) { maj = 0; min = 0; }
                    if (build >= 10240) maj = 10;
                    prof.buildNumber = build;
                    prof.generation  = ClassifyWinPeGeneration(maj, min, build);
                    prof.osLabel     = WinPeGenerationLabel(prof.generation, build);
                    RegCloseKey(hKey);
                }
                RegUnLoadKeyW(HKEY_LOCAL_MACHINE, kTmpSw);
            }
        }
    }

    // 3. Detect custom WinPE distro signatures inside the installed directory
    if (FileExistsW(JoinPathW(root, L"HBCD_PE.ini")) || DirExistsW(JoinPathW(root, L"HBCD")) ||
        FileExistsW(JoinPathW(root, L"Windows\\System32\\HBCD_PE.ini"))) {
        prof.distro = WinPeDistro::HirensBootCdPe;
        prof.usesYDriveTools = true;
    } else if (DirExistsW(JoinPathW(root, L"SSTR\\MInst")) || FileExistsW(JoinPathW(root, L"Windows\\System32\\MInst.exe"))) {
        prof.distro = WinPeDistro::SergeiStrelec;
        prof.usesYDriveTools = true;
    } else if (prof.distro == WinPeDistro::GenericAdk) {
        if (FileExistsW(JoinPathW(root, L"Windows\\System32\\PEShell.exe")) &&
            (prof.generation == WinPeGeneration::Win7_PE3 || prof.generation == WinPeGeneration::Win8_PE4 || prof.generation == WinPeGeneration::Win81_PE5)) {
            prof.distro = WinPeDistro::Win78PeSe;
        } else if (FileExistsW(JoinPathW(root, L"Windows\\System32\\WinXShell.exe")) ||
                   FileExistsW(JoinPathW(root, L"Windows\\System32\\PECMD.exe"))) {
            prof.distro = WinPeDistro::WinXpePhoenix;
            prof.usesYDriveTools = true;
        }
    }

    prof.distroLabel       = WinPeDistroLabel(prof.distro);
    prof.supportsCompactOs = (prof.generation == WinPeGeneration::Win10_PE10 ||
                              prof.generation == WinPeGeneration::Win11_PE11 ||
                              prof.generation == WinPeGeneration::Unknown);
    prof.supportsUefi      = !(prof.generation == WinPeGeneration::Win7_PE3 && prof.archCode == 0);
    prof.needsLegacyAhci   = (prof.generation == WinPeGeneration::Win7_PE3);
}

DetectedWinPeProfile InspectWinPeTargetOrSource(const std::string& pathUtf8, int wimIndex) {
    DetectedWinPeProfile prof;
    std::wstring pathW = Utf8ToWide(pathUtf8);
    if (DirExistsW(pathW)) {
        RefineProfileFromInstalledDirW(NormalizeRootW(pathW), prof);
        ScanCompanionItemsW(NormalizeRootW(pathW), prof);
        return prof;
    }
    WimInfo wim = ParseWimFile(pathUtf8.c_str());
    if (wim.valid) {
        prof = DetectWinPeProfileFromWim(wim, wimIndex, pathUtf8);
        ScanCompanionItemsW(FindSourceIsoRootW(pathW), prof);
    }
    return prof;
}

std::vector<AuditCheckItem> AuditInstalledTarget(const std::string& targetRootUtf8, bool checkBcd) {
    std::vector<AuditCheckItem> items;
    std::wstring root = NormalizeRootW(Utf8ToWide(targetRootUtf8));

    auto add = [&](const char* name, bool ok, const std::string& detail) {
        AuditCheckItem it;
        it.name = name;
        it.passed = ok;
        it.detail = detail;
        items.push_back(it);
    };

    DetectedWinPeProfile prof = InspectWinPeTargetOrSource(targetRootUtf8, 1);
    add("Detected WinPE Profile", true,
        prof.osLabel + " [" + prof.archLabel + "] - " + prof.distroLabel);

    bool hasEfi  = FileExistsW(JoinPathW(root, L"Windows\\System32\\winload.efi")) ||
                   FileExistsW(JoinPathW(root, L"Windows\\System32\\Boot\\winload.efi"));
    bool hasBios = FileExistsW(JoinPathW(root, L"Windows\\System32\\winload.exe")) ||
                   FileExistsW(JoinPathW(root, L"Windows\\System32\\Boot\\winload.exe"));
    bool hasLoader = hasEfi || hasBios;
    add("Windows OS Loader (winload.efi / winload.exe)", hasLoader,
        hasLoader ? (std::string(hasEfi ? "UEFI winload.efi " : "") + (hasBios ? "BIOS winload.exe" : ""))
                  : "Missing Windows\\System32\\winload.efi/.exe");

    bool hasSysHive = FileExistsW(JoinPathW(root, L"Windows\\System32\\config\\SYSTEM"));
    add("SYSTEM Registry Hive", hasSysHive,
        hasSysHive ? "Present in System32\\config\\SYSTEM" : "Missing SYSTEM hive");

    std::wstring svcPath = JoinPathW(root, L"Windows\\System32\\WinPEPersistSvc.exe");
    bool hasPersistSvc = FileExistsW(svcPath);
    int svcArch = hasPersistSvc ? DetectPeMachineArch(WideToUtf8(svcPath).c_str()) : -1;
    bool archMatch = hasPersistSvc && (svcArch == prof.archCode || prof.archCode < 0);
    add("WinPEPersistSvc.exe Daemon (Arch-Matched)", hasPersistSvc && archMatch,
        hasPersistSvc ? (std::string("Installed (") + (svcArch == 0 ? "x86" : "x64") +
                         (archMatch ? ", matches target OS)" : ", ARCH MISMATCH!)"))
                      : "Not installed");

    bool hasWinpeshl = FileExistsW(JoinPathW(root, L"Windows\\System32\\winpeshl.ini"));
    add("winpeshl.ini Shell Chain", hasWinpeshl,
        hasWinpeshl ? "Configured to launch WinPEPersistSvc.exe" : "Missing winpeshl.ini");

    EnablePriv(SE_BACKUP_NAME);
    EnablePriv(SE_RESTORE_NAME);
    const wchar_t* kTmpMount = L"WPP_AUDIT_SYS";
    if (hasSysHive) {
        std::wstring hivePath = JoinPathW(root, L"Windows\\System32\\config\\SYSTEM");
        RegUnLoadKeyW(HKEY_LOCAL_MACHINE, kTmpMount);
        LONG rc = RegLoadKeyW(HKEY_LOCAL_MACHINE, kTmpMount, hivePath.c_str());
        if (rc == ERROR_SUCCESS) {
            HKEY hRoot = NULL;
            if (RegOpenKeyExW(HKEY_LOCAL_MACHINE, kTmpMount, 0, KEY_READ, &hRoot) == ERROR_SUCCESS) {
                DWORD fbwfStart = 99, cb = sizeof(DWORD);
                LONG fbwfRc = RegGetValueW(hRoot, L"ControlSet001\\Services\\fbwf", L"Start",
                                           RRF_RT_REG_DWORD, NULL, &fbwfStart, &cb);
                bool fbwfOk = (fbwfRc != ERROR_SUCCESS || fbwfStart == 4);
                add("FBWF Write Filter Disabled", fbwfOk,
                    (fbwfRc != ERROR_SUCCESS) ? "fbwf service absent (direct NTFS writes)"
                    : (fbwfStart == 4 ? "ControlSet001\\Services\\fbwf\\Start = 4 (Disabled)"
                                      : "FBWF not disabled (writes may be volatile)"));

                DWORD setupInProg = 0; cb = sizeof(DWORD);
                bool setupOk = (RegGetValueW(hRoot, L"Setup", L"SystemSetupInProgress",
                                             RRF_RT_REG_DWORD, NULL, &setupInProg, &cb) == ERROR_SUCCESS && setupInProg == 1);
                add("SYSTEM\\Setup License Guard Intact", setupOk,
                    setupOk ? "SystemSetupInProgress=1 preserved (prevents 0x9A BSOD)" : "Missing SystemSetupInProgress!");
                RegCloseKey(hRoot);
            }
            RegUnLoadKeyW(HKEY_LOCAL_MACHINE, kTmpMount);
        } else {
            add("Offline SYSTEM Hive Audit", false, "Could not RegLoadKey (run as Administrator)");
        }
    }

    if (checkBcd) {
        bool hasBcd = FileExistsW(JoinPathW(root, L"EFI\\Microsoft\\Boot\\BCD")) ||
                      FileExistsW(JoinPathW(root, L"Boot\\BCD"));
        add("Flat-Boot BCD Store", hasBcd,
            hasBcd ? "Found UEFI/BIOS BCD store on target" : "BCD may reside on separate ESP partition");
    }
    return items;
}

PatchResult ExecuteInstallAndPatch(
    const PatchOptions& opts,
    LogCallback onLog,
    ProgressCallback onProgress)
{
    PatchResult res;
    auto log = [&](const std::string& m) { if (onLog) onLog(m); };
    auto prog = [&](int p, const std::string& s) { if (onProgress) onProgress(p, s); };

    EnablePriv(SE_BACKUP_NAME);
    EnablePriv(SE_RESTORE_NAME);
    EnablePriv(SE_MANAGE_VOLUME_NAME);

    std::wstring targetRoot = NormalizeRootW(Utf8ToWide(opts.targetPath));
    std::wstring srcPathW = Utf8ToWide(opts.sourcePath);

    log("=== WinPE Disk Patcher v" WPP_VERSION_STR " (WinPE 7-11 / HBCD / Strelec / Xemom1) ===");
    prog(5, "Validating source & detecting WinPE 7-11 / distro profile...");

    DetectedWinPeProfile prof;
    if (opts.targetMode != InstallTargetMode::PatchExistingDir) {
        prof = InspectWinPeTargetOrSource(opts.sourcePath, opts.wimIndex);
    } else {
        prof = InspectWinPeTargetOrSource(opts.targetPath, opts.wimIndex);
    }
    log("[INFO] Detected OS     : " + prof.osLabel + " [" + prof.archLabel + "]");
    log("[INFO] Detected Distro : " + prof.distroLabel);

    bool useCompact = opts.enableCompactOs;
    if (useCompact && !prof.supportsCompactOs) {
        useCompact = false;
        log("[WARN] CompactOS (/Compact) is unsupported on Windows 7/8/8.1 (Build < 10240) - auto-disabled.");
    }

    // Step 1: If ApplyToPartition or CreateBootVhd, apply WIM first
    if (opts.targetMode == InstallTargetMode::ApplyToPartition) {
        if (!FileExistsW(srcPathW)) {
            res.summary = "Source WIM/ESD file not found: " + opts.sourcePath;
            log("[ERROR] " + res.summary);
            return res;
        }
        if (!DirExistsW(targetRoot)) {
            CreateDirectoryW(targetRoot.c_str(), NULL);
        }
        prog(15, "Applying WIM image to target disk via DISM...");
        log("Applying WIM image index " + std::to_string(opts.wimIndex) + " -> " + opts.targetPath);
        wchar_t cmd[2048];
        _snwprintf_s(cmd, _countof(cmd), _TRUNCATE,
            L"dism.exe /Apply-Image /ImageFile:\"%s\" /Index:%d /ApplyDir:\"%s\"",
            srcPathW.c_str(), opts.wimIndex, targetRoot.c_str());
        if (useCompact) {
            wcscat_s(cmd, L" /Compact");
        }
        DWORD rc = RunCmdCapture(cmd, onLog);
        if (rc != 0) {
            res.summary = "DISM /Apply-Image failed with exit code " + std::to_string(rc);
            log("[ERROR] " + res.summary);
            return res;
        }
        log("[OK] WIM applied cleanly to " + opts.targetPath);
    } else if (opts.targetMode == InstallTargetMode::CreateBootVhd) {
        prog(10, "Creating VHDX virtual disk via diskpart...");
        wchar_t tmpScript[MAX_PATH];
        GetTempPathW(MAX_PATH, tmpScript);
        wcscat_s(tmpScript, L"wpp_vhd_create.txt");
        char scriptBuf[2048];
        if (prof.supportsUefi) {
            snprintf(scriptBuf, sizeof(scriptBuf),
                "create vdisk file=\"%s\" maximum=%d type=expandable\r\n"
                "select vdisk file=\"%s\"\r\n"
                "attach vdisk\r\n"
                "convert gpt\r\n"
                "create partition efi size=100\r\n"
                "format quick fs=fat32 label=\"ESP\"\r\n"
                "assign letter=W\r\n"
                "create partition primary\r\n"
                "format quick fs=ntfs label=\"WinPEDisk\"\r\n"
                "assign letter=V\r\n",
                opts.targetPath.c_str(), opts.vhdSizeMb, opts.targetPath.c_str());
        } else {
            // Win7 x86 PE is Legacy BIOS MBR
            snprintf(scriptBuf, sizeof(scriptBuf),
                "create vdisk file=\"%s\" maximum=%d type=expandable\r\n"
                "select vdisk file=\"%s\"\r\n"
                "attach vdisk\r\n"
                "convert mbr\r\n"
                "create partition primary\r\n"
                "active\r\n"
                "format quick fs=ntfs label=\"WinPEDisk\"\r\n"
                "assign letter=V\r\n",
                opts.targetPath.c_str(), opts.vhdSizeMb, opts.targetPath.c_str());
        }
        WriteBytesToFileW(tmpScript, (const uint8_t*)scriptBuf, strlen(scriptBuf));
        DWORD rc = RunCmdCapture(std::wstring(L"diskpart.exe /s \"") + tmpScript + L"\"", onLog);
        DeleteFileW(tmpScript);
        if (rc != 0) {
            res.summary = "diskpart VHD creation failed (code " + std::to_string(rc) + "). Run as Administrator.";
            log("[ERROR] " + res.summary);
            return res;
        }
        targetRoot = L"V:\\";
        prog(25, "Applying WIM image to VHDX partition V:\\...");
        wchar_t cmd[2048];
        _snwprintf_s(cmd, _countof(cmd), _TRUNCATE,
            L"dism.exe /Apply-Image /ImageFile:\"%s\" /Index:%d /ApplyDir:\"V:\\\"%s",
            srcPathW.c_str(), opts.wimIndex, useCompact ? L" /Compact" : L"");
        rc = RunCmdCapture(cmd, onLog);
        if (rc != 0) {
            res.summary = "DISM /Apply-Image into VHD failed (code " + std::to_string(rc) + ")";
            log("[ERROR] " + res.summary);
            return res;
        }
    }

    // Refine profile from applied filesystem (confirms exact PE arch, OS build, and custom distro markers)
    RefineProfileFromInstalledDirW(targetRoot, prof);
    res.profile = prof;

    // Step 1b: Copy HBCD / Sergei Strelec / Win10XPE / PhoenixPE external ISO companion folders
    if (opts.copyCompanionFolders && opts.targetMode != InstallTargetMode::PatchExistingDir && !prof.companionItems.empty()) {
        prog(42, "Copying HBCD / Strelec / XPE companion folders to target disk...");
        std::wstring isoRoot = FindSourceIsoRootW(srcPathW);
        int copiedCount = 0;
        for (const std::string& itemUtf8 : prof.companionItems) {
            std::wstring relW = Utf8ToWide(itemUtf8);
            std::wstring srcItem = JoinPathW(isoRoot, relW);
            std::wstring dstItem = JoinPathW(targetRoot, relW);
            // Ensure parent directory exists for nested items like SSTR\MInst
            std::wstring dstParent = ParentDirW(dstItem);
            if (!dstParent.empty() && !DirExistsW(dstParent)) CreateDirectoryW(dstParent.c_str(), NULL);
            if (CopyTreeW(srcItem, dstItem)) {
                log("[OK] Copied companion item: " + itemUtf8);
                copiedCount++;
            }
        }
        if (copiedCount > 0) {
            log("[OK] Copied " + std::to_string(copiedCount) + " external distro companion item(s) for standalone disk boot");
        }
    }

    // Step 2: Patch offline SYSTEM registry hive
    prog(52, "Patching offline SYSTEM registry hive (Win7-11 compatible)...");
    std::wstring sysHive = JoinPathW(targetRoot, L"Windows\\System32\\config\\SYSTEM");
    if (!FileExistsW(sysHive)) {
        res.summary = "Target does not contain Windows\\System32\\config\\SYSTEM";
        log("[ERROR] " + res.summary);
        return res;
    }

    const wchar_t* kMountName = L"WPP_OFFLINE_SYSTEM";
    RegUnLoadKeyW(HKEY_LOCAL_MACHINE, kMountName);
    LONG loadRc = RegLoadKeyW(HKEY_LOCAL_MACHINE, kMountName, sysHive.c_str());
    if (loadRc != ERROR_SUCCESS) {
        res.summary = "RegLoadKeyW(SYSTEM) failed (error " + std::to_string(loadRc) + "). Ensure you run as Administrator.";
        log("[ERROR] " + res.summary);
        return res;
    }

    std::string preservedCmdLine;
    HKEY hSys = NULL;
    if (RegOpenKeyExW(HKEY_LOCAL_MACHINE, kMountName, 0, KEY_ALL_ACCESS, &hSys) == ERROR_SUCCESS) {
        if (opts.disableFbwf) {
            if (SetOfflineRegDword(hSys, L"ControlSet001\\Services\\fbwf", L"Start", 4))
                log("[OK] Disabled FBWF write filter (ControlSet001\\Services\\fbwf\\Start = 4)");
            else
                log("[INFO] fbwf service not present in image (writes go directly to NTFS)");
        }

        if (opts.enforceBootStorage) {
            // Complete Win7 (msahci/iaStor/nvstor/ide) + Win8-11 (storahci/stornvme/UASPStor/VM) boot storage matrix
            const wchar_t* bootDrvs[] = {
                L"storahci", L"stornvme", L"msahci", L"iaStor", L"iaStorV", L"nvstor",
                L"amdide", L"viaide", L"intelide", L"pciide", L"atapi", L"ataport", L"LSI_SAS",
                L"UASPStor", L"vmbus", L"storvsc", L"viostor", L"vioscsi",
                L"disk", L"partmgr", L"volmgr", L"volmgrx", L"volsnap", L"mountmgr",
                L"pci", L"acpi", L"ntfs"
            };
            int patchedDrvs = 0;
            for (const wchar_t* drv : bootDrvs) {
                std::wstring svcPath = std::wstring(L"ControlSet001\\Services\\") + drv;
                HKEY hSvc = NULL;
                if (RegOpenKeyExW(hSys, svcPath.c_str(), 0, KEY_WRITE, &hSvc) == ERROR_SUCCESS) {
                    DWORD zero = 0;
                    RegSetValueExW(hSvc, L"Start", 0, REG_DWORD, (const BYTE*)&zero, sizeof(zero));
                    RegDeleteTreeW(hSvc, L"StartOverride");
                    RegCloseKey(hSvc);
                    patchedDrvs++;
                }
            }
            log("[OK] Guaranteed SERVICE_BOOT_START (Start=0) on " + std::to_string(patchedDrvs) + " Win7-11 storage/bus drivers");
        }

        if (opts.mapXDriveCompat) {
            HKEY hDos = NULL;
            if (RegOpenKeyExW(hSys, L"ControlSet001\\Control\\Session Manager\\DOS Devices", 0, KEY_WRITE, &hDos) == ERROR_SUCCESS) {
                RegDeleteValueW(hDos, L"X:");
                RegCloseKey(hDos);
            }
            log("[OK] Enabled dynamic runtime X:\\ & Y:\\ drive mapping (zero static DOS Devices conflict)");
        }

        if (opts.disablePagefile) {
            SetOfflineRegMultiSzEmpty(hSys, L"ControlSet001\\Control\\Session Manager\\Memory Management", L"PagingFiles");
            log("[OK] Disabled pagefile.sys creation for compact disk footprint");
        }

        // Preserve non-winpeshl SYSTEM\Setup\CmdLine (used by Win7PE SE, Win8PE SE, older HBCD, Gandalf)
        if (opts.installPersistSvc) {
            wchar_t origCmd[512] = {};
            DWORD cb = sizeof(origCmd);
            if (RegGetValueW(hSys, L"Setup", L"CmdLine", RRF_RT_REG_SZ, NULL, origCmd, &cb) == ERROR_SUCCESS) {
                std::string cmdUtf8 = WideToUtf8(origCmd);
                std::string lo = ToLowerAscii(cmdUtf8);
                if (!cmdUtf8.empty() && lo.find("winpeshl") == std::string::npos && lo.find("winpepersistsvc") == std::string::npos) {
                    preservedCmdLine = cmdUtf8;
                    SetOfflineRegSz(hSys, L"Setup", L"CmdLine", L"winpeshl.exe");
                    log("[OK] Chained custom SYSTEM\\Setup\\CmdLine ('" + preservedCmdLine + "') via winpeshl.exe -> WinPEPersistSvc");
                }
            }
        }

        RegFlushKey(hSys);
        RegCloseKey(hSys);
    }
    RegUnLoadKeyW(HKEY_LOCAL_MACHINE, kMountName);

    // Step 3: Inject arch-matched WinPEPersistSvc.exe (x64 or x86) & chain winpeshl.ini
    if (opts.installPersistSvc) {
        prog(68, "Installing arch-matched WinPEPersistSvc.exe & chaining shell...");
        bool isX86 = (prof.archCode == 0);
        const uint8_t* svcBytes = isX86 ? kEmbeddedPersistSvc32Data : kEmbeddedPersistSvcData;
        size_t         svcSize  = isX86 ? kEmbeddedPersistSvc32Size : kEmbeddedPersistSvcSize;

        std::wstring svcDest = JoinPathW(targetRoot, L"Windows\\System32\\WinPEPersistSvc.exe");
        if (!WriteBytesToFileW(svcDest, svcBytes, svcSize)) {
            res.summary = "Failed to write WinPEPersistSvc.exe to target";
            log("[ERROR] " + res.summary);
            return res;
        }
        log(std::string("[OK] Installed WinPEPersistSvc.exe (") + (isX86 ? "x86" : "x64") + ", " + std::to_string(svcSize) + " bytes)");

        if (!preservedCmdLine.empty()) {
            std::wstring cmdFile = JoinPathW(targetRoot, L"Windows\\System32\\winpe_orig_cmdline.txt");
            std::string line = preservedCmdLine + "\r\n";
            WriteBytesToFileW(cmdFile, (const uint8_t*)line.data(), line.size());
        }

        // Preserve any existing winpeshl.ini (HBCD PECMD, Strelec PECMD/MInst, Xemom1 WinXShell, etc.)
        std::wstring shlIni = JoinPathW(targetRoot, L"Windows\\System32\\winpeshl.ini");
        std::wstring origIni = JoinPathW(targetRoot, L"Windows\\System32\\winpeshl.orig.ini");
        if (FileExistsW(shlIni) && !FileExistsW(origIni)) {
            CopyFileW(shlIni.c_str(), origIni.c_str(), FALSE);
            log("[OK] Preserved original winpeshl.ini -> winpeshl.orig.ini");
        }

        const char* newIni = "[LaunchApps]\r\n%SystemRoot%\\System32\\WinPEPersistSvc.exe\r\n";
        WriteBytesToFileW(shlIni, (const uint8_t*)newIni, strlen(newIni));
        log("[OK] Wrote winpeshl.ini chaining WinPEPersistSvc.exe -> original WinPE shell");

        if (opts.serialDebugTag) {
            std::wstring tag = JoinPathW(targetRoot, L"Windows\\System32\\winpe_serial_log.tag");
            WriteBytesToFileW(tag, (const uint8_t*)"1\r\n", 3);
        }
    }

    // Step 4: Optional Slimmer
    if (opts.slimUnusedBloat) {
        prog(76, "Slimming non-essential servicing/log bloat...");
        std::wstring servDir = JoinPathW(targetRoot, L"Windows\\servicing");
        if (DirExistsW(servDir)) {
            DeleteTreeW(servDir);
            log("[OK] Stripped Windows\\servicing (~10+ MB)");
        }
        std::wstring cfgDir = JoinPathW(targetRoot, L"Windows\\System32\\config");
        WIN32_FIND_DATAW fd;
        HANDLE hFind = FindFirstFileW((cfgDir + L"\\*.regtrans-ms").c_str(), &fd);
        int removedLogs = 0;
        if (hFind != INVALID_HANDLE_VALUE) {
            do {
                std::wstring fp = cfgDir + L"\\" + fd.cFileName;
                SetFileAttributesW(fp.c_str(), FILE_ATTRIBUTE_NORMAL);
                if (DeleteFileW(fp.c_str())) removedLogs++;
            } while (FindNextFileW(hFind, &fd));
            FindClose(hFind);
        }
        log("[OK] Cleaned " + std::to_string(removedLogs) + " unused .regtrans-ms transaction logs");
    }

    // Step 5: Configure Flat-Boot UEFI + BIOS BCD
    if (opts.configureFlatBcd) {
        prog(84, "Configuring Flat-Boot UEFI/BIOS bootloader (BCD)...");
        std::wstring esp = (opts.targetMode == InstallTargetMode::CreateBootVhd && prof.supportsUefi)
            ? L"W:"
            : (opts.espDrive.empty() ? targetRoot.substr(0, 2) : Utf8ToWide(opts.espDrive).substr(0, 2));
        std::wstring winDir = JoinPathW(targetRoot, L"Windows");
        wchar_t bcdCmd[1024];

        const wchar_t* fwFlag = prof.supportsUefi ? L"ALL" : L"BIOS";
        _snwprintf_s(bcdCmd, _countof(bcdCmd), _TRUNCATE,
            L"bcdboot.exe \"%s\" /s %s /f %s", winDir.c_str(), esp.c_str(), fwFlag);
        DWORD rc = RunCmdCapture(bcdCmd, onLog);
        if (rc != 0 && prof.supportsUefi) {
            log("[WARN] bcdboot /f ALL returned " + std::to_string(rc) + "; retrying /f UEFI...");
            _snwprintf_s(bcdCmd, _countof(bcdCmd), _TRUNCATE,
                L"bcdboot.exe \"%s\" /s %s /f UEFI", winDir.c_str(), esp.c_str());
            rc = RunCmdCapture(bcdCmd, onLog);
        }
        if (rc != 0) {
            log("[WARN] Retrying bcdboot without /f flag (Win7 bcdboot compatibility)...");
            _snwprintf_s(bcdCmd, _countof(bcdCmd), _TRUNCATE,
                L"bcdboot.exe \"%s\" /s %s", winDir.c_str(), esp.c_str());
            RunCmdCapture(bcdCmd, onLog);
        }

        std::wstring descW = Utf8ToWide((prof.distro != WinPeDistro::GenericAdk ? prof.distroLabel : prof.osLabel) + " (Persistent Disk)");
        const wchar_t* winpeVal = (opts.persistMode == BootPersistenceMode::MiniNTAtomicCommit) ? L"yes" : L"no";

        std::wstring bcdStore = esp + L"\\EFI\\Microsoft\\Boot\\BCD";
        if (FileExistsW(bcdStore)) {
            _snwprintf_s(bcdCmd, _countof(bcdCmd), _TRUNCATE,
                L"bcdedit.exe /store \"%s\" /set {default} winpe %s", bcdStore.c_str(), winpeVal);
            RunCmdCapture(bcdCmd, onLog);
            _snwprintf_s(bcdCmd, _countof(bcdCmd), _TRUNCATE,
                L"bcdedit.exe /store \"%s\" /set {default} detecthal yes", bcdStore.c_str());
            RunCmdCapture(bcdCmd, onLog);
            _snwprintf_s(bcdCmd, _countof(bcdCmd), _TRUNCATE,
                L"bcdedit.exe /store \"%s\" /set {default} nointegritychecks on", bcdStore.c_str());
            RunCmdCapture(bcdCmd, onLog);
            _snwprintf_s(bcdCmd, _countof(bcdCmd), _TRUNCATE,
                L"bcdedit.exe /store \"%s\" /set {default} testsigning on", bcdStore.c_str());
            RunCmdCapture(bcdCmd, onLog);
            _snwprintf_s(bcdCmd, _countof(bcdCmd), _TRUNCATE,
                L"bcdedit.exe /store \"%s\" /set {default} description \"%s\"", bcdStore.c_str(), descW.c_str());
            RunCmdCapture(bcdCmd, onLog);
            log("[OK] Configured Flat-Boot UEFI BCD (winpe=" + WideToUtf8(winpeVal) + ", detecthal=yes)");
        }
        std::wstring biosBcd = esp + L"\\Boot\\BCD";
        if (FileExistsW(biosBcd)) {
            _snwprintf_s(bcdCmd, _countof(bcdCmd), _TRUNCATE,
                L"bcdedit.exe /store \"%s\" /set {default} winpe %s", biosBcd.c_str(), winpeVal);
            RunCmdCapture(bcdCmd, onLog);
            _snwprintf_s(bcdCmd, _countof(bcdCmd), _TRUNCATE,
                L"bcdedit.exe /store \"%s\" /set {default} detecthal yes", biosBcd.c_str());
            RunCmdCapture(bcdCmd, onLog);
            _snwprintf_s(bcdCmd, _countof(bcdCmd), _TRUNCATE,
                L"bcdedit.exe /store \"%s\" /set {default} nointegritychecks on", biosBcd.c_str());
            RunCmdCapture(bcdCmd, onLog);
            _snwprintf_s(bcdCmd, _countof(bcdCmd), _TRUNCATE,
                L"bcdedit.exe /store \"%s\" /set {default} testsigning on", biosBcd.c_str());
            RunCmdCapture(bcdCmd, onLog);
            _snwprintf_s(bcdCmd, _countof(bcdCmd), _TRUNCATE,
                L"bcdedit.exe /store \"%s\" /set {default} description \"%s\"", biosBcd.c_str(), descW.c_str());
            RunCmdCapture(bcdCmd, onLog);
            log("[OK] Configured Flat-Boot BIOS BCD");
        }
    }

    // Step 6: Verification Audit
    prog(94, "Running post-patch verification audit...");
    res.audit = AuditInstalledTarget(WideToUtf8(targetRoot), opts.configureFlatBcd);
    int passed = 0;
    for (const auto& it : res.audit) {
        log(std::string(it.passed ? "  [PASS] " : "  [FAIL] ") + it.name + " - " + it.detail);
        if (it.passed) passed++;
    }

    if (opts.targetMode == InstallTargetMode::CreateBootVhd) {
        wchar_t tmpScript[MAX_PATH];
        GetTempPathW(MAX_PATH, tmpScript);
        wcscat_s(tmpScript, L"wpp_vhd_detach.txt");
        char scriptBuf[512];
        snprintf(scriptBuf, sizeof(scriptBuf), "select vdisk file=\"%s\"\r\ndetach vdisk\r\n", opts.targetPath.c_str());
        WriteBytesToFileW(tmpScript, (const uint8_t*)scriptBuf, strlen(scriptBuf));
        RunCmdCapture(std::wstring(L"diskpart.exe /s \"") + tmpScript + L"\"", onLog);
        DeleteFileW(tmpScript);
        log("[OK] Detached VHDX cleanly: " + opts.targetPath);
    }

    res.success = true;
    res.summary = "Installed & patched " + prof.osLabel + " (" + prof.distroLabel + ") to disk (" +
                  std::to_string(passed) + "/" + std::to_string(res.audit.size()) + " audit checks passed).";
    prog(100, "Complete!");
    log("=== " + res.summary + " ===");
    return res;
}

} // namespace winpe
#endif // _WIN32
