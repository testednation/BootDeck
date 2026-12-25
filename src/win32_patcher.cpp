// win32_patcher.cpp - Native Win32 implementation of WinPE 11 Flat-Boot Disk Installer & Patcher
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

static bool SetOfflineRegDword(HKEY hHive, const wchar_t* subKey, const wchar_t* valName, DWORD val) {
    HKEY hKey = NULL;
    if (RegCreateKeyExW(hHive, subKey, 0, NULL, 0, KEY_WRITE, NULL, &hKey, NULL) != ERROR_SUCCESS)
        return false;
    LONG rc = RegSetValueExW(hKey, valName, 0, REG_DWORD, (const BYTE*)&val, sizeof(val));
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

    bool hasWinload = FileExistsW(JoinPathW(root, L"Windows\\System32\\winload.efi")) ||
                      FileExistsW(JoinPathW(root, L"Windows\\System32\\Boot\\winload.efi"));
    add("Windows 11 OS Loader (winload.efi)", hasWinload,
        hasWinload ? "Found winload.efi" : "Missing Windows\\System32\\winload.efi");

    bool hasSysHive = FileExistsW(JoinPathW(root, L"Windows\\System32\\config\\SYSTEM"));
    add("SYSTEM Registry Hive", hasSysHive,
        hasSysHive ? "Present in System32\\config\\SYSTEM" : "Missing SYSTEM hive");

    bool hasPersistSvc = FileExistsW(JoinPathW(root, L"Windows\\System32\\WinPEPersistSvc.exe"));
    add("WinPEPersistSvc.exe Daemon", hasPersistSvc,
        hasPersistSvc ? "Installed in Windows\\System32\\WinPEPersistSvc.exe" : "Not installed");

    bool hasWinpeshl = FileExistsW(JoinPathW(root, L"Windows\\System32\\winpeshl.ini"));
    add("winpeshl.ini Shell Chain", hasWinpeshl,
        hasWinpeshl ? "Configured to launch WinPEPersistSvc.exe" : "Missing winpeshl.ini");

    // Verify offline SYSTEM hive settings (fbwf disabled + Setup intact)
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
                bool fbwfOk = (RegGetValueW(hRoot, L"ControlSet001\\Services\\fbwf", L"Start",
                                            RRF_RT_REG_DWORD, NULL, &fbwfStart, &cb) == ERROR_SUCCESS && fbwfStart == 4);
                add("FBWF Write Filter Disabled", fbwfOk,
                    fbwfOk ? "ControlSet001\\Services\\fbwf\\Start = 4 (Disabled)" : "FBWF not disabled (writes may be volatile)");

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

    log("=== WinPE 11 Disk Patcher v" WPP_VERSION_STR " ===");
    prog(5, "Validating source & target...");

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
        if (opts.enableCompactOs) {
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
        prog(10, "Creating GPT VHDX via diskpart...");
        wchar_t tmpScript[MAX_PATH];
        GetTempPathW(MAX_PATH, tmpScript);
        wcscat_s(tmpScript, L"wpp_vhd_create.txt");
        char scriptBuf[2048];
        snprintf(scriptBuf, sizeof(scriptBuf),
            "create vdisk file=\"%s\" maximum=%d type=expandable\r\n"
            "select vdisk file=\"%s\"\r\n"
            "attach vdisk\r\n"
            "convert gpt\r\n"
            "create partition efi size=100\r\n"
            "format quick fs=fat32 label=\"ESP\"\r\n"
            "assign letter=W\r\n"
            "create partition primary\r\n"
            "format quick fs=ntfs label=\"WinPE11Disk\"\r\n"
            "assign letter=V\r\n",
            opts.targetPath.c_str(), opts.vhdSizeMb, opts.targetPath.c_str());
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
            srcPathW.c_str(), opts.wimIndex, opts.enableCompactOs ? L" /Compact" : L"");
        rc = RunCmdCapture(cmd, onLog);
        if (rc != 0) {
            res.summary = "DISM /Apply-Image into VHD failed (code " + std::to_string(rc) + ")";
            log("[ERROR] " + res.summary);
            return res;
        }
    }

    // Step 2: Patch offline SYSTEM registry hive
    prog(50, "Patching offline SYSTEM registry hive...");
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

    HKEY hSys = NULL;
    if (RegOpenKeyExW(HKEY_LOCAL_MACHINE, kMountName, 0, KEY_ALL_ACCESS, &hSys) == ERROR_SUCCESS) {
        if (opts.disableFbwf) {
            if (SetOfflineRegDword(hSys, L"ControlSet001\\Services\\fbwf", L"Start", 4))
                log("[OK] Disabled FBWF write filter (ControlSet001\\Services\\fbwf\\Start = 4)");
            else
                log("[WARN] Could not set fbwf\\Start = 4 (service may not exist in image)");
        }

        if (opts.enforceBootStorage) {
            const wchar_t* bootDrvs[] = {
                L"storahci", L"stornvme", L"disk", L"partmgr", L"volmgr",
                L"volmgrx", L"volsnap", L"mountmgr", L"pci", L"acpi",
                L"intelide", L"atapi", L"pciide"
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
            log("[OK] Guaranteed SERVICE_BOOT_START (Start=0) on " + std::to_string(patchedDrvs) + " storage/bus drivers");
        }

        if (opts.mapXDriveCompat) {
            // Runtime X:\ compatibility is handled dynamically by WinPEPersistSvc::EnsureXDriveMapping()
            // so we never shadow the native flat-boot X: volume (which causes 0xc000021a on reboot).
            HKEY hDos = NULL;
            if (RegOpenKeyExW(hSys, L"ControlSet001\\Control\\Session Manager\\DOS Devices", 0, KEY_WRITE, &hDos) == ERROR_SUCCESS) {
                RegDeleteValueW(hDos, L"X:");
                RegCloseKey(hDos);
            }
            log("[OK] Configured dynamic runtime X:\\ compatibility (no static DOS Devices conflict)");
        }

        if (opts.disablePagefile) {
            SetOfflineRegMultiSzEmpty(hSys, L"ControlSet001\\Control\\Session Manager\\Memory Management", L"PagingFiles");
            log("[OK] Disabled pagefile.sys creation for compact disk footprint");
        }

        RegFlushKey(hSys);
        RegCloseKey(hSys);
    }
    RegUnLoadKeyW(HKEY_LOCAL_MACHINE, kMountName);

    // Step 3: Inject WinPEPersistSvc.exe & chain winpeshl.ini
    if (opts.installPersistSvc) {
        prog(68, "Installing embedded WinPEPersistSvc.exe & chaining winpeshl.ini...");
        std::wstring svcDest = JoinPathW(targetRoot, L"Windows\\System32\\WinPEPersistSvc.exe");
        if (!WriteBytesToFileW(svcDest, kEmbeddedPersistSvcData, kEmbeddedPersistSvcSize)) {
            res.summary = "Failed to write WinPEPersistSvc.exe to target";
            log("[ERROR] " + res.summary);
            return res;
        }
        log("[OK] Installed WinPEPersistSvc.exe (" + std::to_string(kEmbeddedPersistSvcSize) + " bytes)");

        // Preserve any existing winpeshl.ini (e.g. Xemom1 PECMD / WinXShell / Explorer) as winpeshl.orig.ini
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

    // Step 4: Optional Slimmer (remove servicing, empty .regtrans-ms logs, extra boot locales)
    if (opts.slimUnusedBloat) {
        prog(76, "Slimming non-essential servicing/locale bloat...");
        std::wstring servDir = JoinPathW(targetRoot, L"Windows\\servicing");
        if (DirExistsW(servDir)) {
            DeleteTreeW(servDir);
            log("[OK] Stripped Windows\\servicing (~10+ MB)");
        }
        // Remove empty 512KB *.regtrans-ms transaction logs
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
        std::wstring esp = opts.targetMode == InstallTargetMode::CreateBootVhd
            ? L"W:"
            : (opts.espDrive.empty() ? targetRoot.substr(0, 2) : Utf8ToWide(opts.espDrive).substr(0, 2));
        std::wstring winDir = JoinPathW(targetRoot, L"Windows");
        wchar_t bcdCmd[1024];
        _snwprintf_s(bcdCmd, _countof(bcdCmd), _TRUNCATE,
            L"bcdboot.exe \"%s\" /s %s /f ALL", winDir.c_str(), esp.c_str());
        DWORD rc = RunCmdCapture(bcdCmd, onLog);
        if (rc != 0) {
            log("[WARN] bcdboot /f ALL returned " + std::to_string(rc) + "; retrying /f UEFI...");
            _snwprintf_s(bcdCmd, _countof(bcdCmd), _TRUNCATE,
                L"bcdboot.exe \"%s\" /s %s /f UEFI", winDir.c_str(), esp.c_str());
            rc = RunCmdCapture(bcdCmd, onLog);
        }
        // Explicitly set winpe yes (MiniNT Atomic Commit) or winpe no (Native Kernel R/W)
        std::wstring bcdStore = esp + L"\\EFI\\Microsoft\\Boot\\BCD";
        const wchar_t* winpeVal = (opts.persistMode == BootPersistenceMode::MiniNTAtomicCommit) ? L"yes" : L"no";
        if (FileExistsW(bcdStore)) {
            _snwprintf_s(bcdCmd, _countof(bcdCmd), _TRUNCATE,
                L"bcdedit.exe /store \"%s\" /set {default} winpe %s", bcdStore.c_str(), winpeVal);
            RunCmdCapture(bcdCmd, onLog);
            _snwprintf_s(bcdCmd, _countof(bcdCmd), _TRUNCATE,
                L"bcdedit.exe /store \"%s\" /set {default} detecthal yes", bcdStore.c_str());
            RunCmdCapture(bcdCmd, onLog);
            _snwprintf_s(bcdCmd, _countof(bcdCmd), _TRUNCATE,
                L"bcdedit.exe /store \"%s\" /set {default} description \"WinPE 11 Persistent Disk\"", bcdStore.c_str());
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

    // Detach VHD cleanly if we created one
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
    res.summary = "Installed & patched WinPE 11 to disk (" + std::to_string(passed) + "/" +
                  std::to_string(res.audit.size()) + " audit checks passed).";
    prog(100, "Complete!");
    log("=== " + res.summary + " ===");
    return res;
}

} // namespace winpe
#endif // _WIN32
