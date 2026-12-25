// WinPEPersistSvc - Native Win32 C++ Persistence Daemon for Disk-Installed WinPE 11
// Zero-dependency (stock Windows system DLLs only).
// Handles:
//   1. Native Kernel R/W mode (WinPEMode=0): periodic + shutdown RegFlushKey & volume flush
//   2. MiniNT Compat mode (WinPEMode=1): atomic RegSaveKeyExW hive commit to \Windows\System32\config
//   3. Transparent X:\ -> %SystemDrive%\ DOS device mapping for hardcoded WinPE tools
//   4. Original WinPE shell chaining (winpeshl.orig.ini / PECMD / WinXShell / startnet.cmd)
//   5. Graceful persistent reboot/shutdown via WM_QUERYENDSESSION / WM_ENDSESSION / CTRL_SHUTDOWN_EVENT

#define WIN32_LEAN_AND_MEAN
#include <windows.h>
#include <shellapi.h>
#include <stdio.h>
#include <stdarg.h>
#include <wchar.h>
#include <string>
#include <vector>

#ifndef REG_LATEST_FORMAT
#define REG_LATEST_FORMAT 0x00000002
#endif

static const wchar_t* kAppName = L"WinPEPersistSvc";
static const wchar_t* kWndClass = L"WinPEPersistSvcHiddenWnd";
static const UINT kTimerId = 1001;
static const UINT kAutoSaveIntervalMs = 60000; // 60 seconds
static const UINT WM_TRAYICON = WM_APP + 1;
static const UINT ID_TRAY_SAVE = 2001;
static const UINT ID_TRAY_REBOOT = 2002;
static const UINT ID_TRAY_SHUTDOWN = 2003;
static const UINT ID_TRAY_STATUS = 2004;
static const UINT ID_TRAY_EXIT = 2005;

static bool g_isMiniNT = false;
static bool g_logToSerial = false;
static wchar_t g_sysDrive[8] = L"C:";
static wchar_t g_winDir[MAX_PATH] = L"C:\\Windows";
static wchar_t g_logPath[MAX_PATH] = L"C:\\WinPEPersist.log";
static DWORD g_saveCount = 0;
static SYSTEMTIME g_lastSaveTime = {};
static NOTIFYICONDATAW g_nid = {};
static bool g_trayAdded = false;

static void LogLine(const wchar_t* fmt, ...) {
    wchar_t msg[1024];
    va_list ap;
    va_start(ap, fmt);
    _vsnwprintf_s(msg, _countof(msg), _TRUNCATE, fmt, ap);
    va_end(ap);

    SYSTEMTIME st;
    GetLocalTime(&st);
    wchar_t line[1200];
    _snwprintf_s(line, _countof(line), _TRUNCATE,
        L"[%04u-%02u-%02u %02u:%02u:%02u] %s\r\n",
        st.wYear, st.wMonth, st.wDay, st.wHour, st.wMinute, st.wSecond, msg);

    // Append to UTF-8 log file on persistent system drive
    char utf8[2400];
    int n = WideCharToMultiByte(CP_UTF8, 0, line, -1, utf8, sizeof(utf8), NULL, NULL);
    if (n > 1) {
        HANDLE h = CreateFileW(g_logPath, FILE_APPEND_DATA, FILE_SHARE_READ | FILE_SHARE_WRITE,
                               NULL, OPEN_ALWAYS, FILE_ATTRIBUTE_NORMAL, NULL);
        if (h != INVALID_HANDLE_VALUE) {
            DWORD written = 0;
            WriteFile(h, utf8, (DWORD)(n - 1), &written, NULL);
            FlushFileBuffers(h);
            CloseHandle(h);
        }
        if (g_logToSerial) {
            HANDLE hs = CreateFileW(L"\\\\.\\COM1", GENERIC_WRITE, 0, NULL, OPEN_EXISTING, 0, NULL);
            if (hs != INVALID_HANDLE_VALUE) {
                DWORD written = 0;
                WriteFile(hs, utf8, (DWORD)(n - 1), &written, NULL);
                CloseHandle(hs);
            }
        }
    }
}

static bool EnablePrivilege(const wchar_t* privName) {
    HANDLE hTok = NULL;
    if (!OpenProcessToken(GetCurrentProcess(), TOKEN_ADJUST_PRIVILEGES | TOKEN_QUERY, &hTok))
        return false;
    LUID luid = {};
    bool ok = false;
    if (LookupPrivilegeValueW(NULL, privName, &luid)) {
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

static void InitEnvironment() {
    DWORD n = GetEnvironmentVariableW(L"SystemDrive", g_sysDrive, _countof(g_sysDrive));
    if (n == 0 || n >= _countof(g_sysDrive)) wcscpy_s(g_sysDrive, L"C:");
    n = GetWindowsDirectoryW(g_winDir, _countof(g_winDir));
    if (n == 0 || n >= _countof(g_winDir)) _snwprintf_s(g_winDir, _countof(g_winDir), _TRUNCATE, L"%s\\Windows", g_sysDrive);
    _snwprintf_s(g_logPath, _countof(g_logPath), _TRUNCATE, L"%s\\WinPEPersist.log", g_sysDrive);

    // Detect MiniNT (volatile WinPE registry mode) vs Native Kernel R/W mode
    HKEY hKey = NULL;
    if (RegOpenKeyExW(HKEY_LOCAL_MACHINE, L"SYSTEM\\CurrentControlSet\\Control\\MiniNT", 0, KEY_READ, &hKey) == ERROR_SUCCESS) {
        g_isMiniNT = true;
        RegCloseKey(hKey);
    } else {
        g_isMiniNT = false;
    }

    // Check if serial debug logging requested via marker file
    wchar_t dbgMarker[MAX_PATH];
    _snwprintf_s(dbgMarker, _countof(dbgMarker), _TRUNCATE, L"%s\\Windows\\System32\\winpe_serial_log.tag", g_sysDrive);
    if (GetFileAttributesW(dbgMarker) != INVALID_FILE_ATTRIBUTES) {
        g_logToSerial = true;
    }
}

static void EnsureExternalDriveMappings() {
    wchar_t target[16];
    _snwprintf_s(target, _countof(target), _TRUNCATE, L"%s\\", g_sysDrive);

    // 1. Dynamic X:\ compatibility when booted on C:\ (never shadows native X:\ flat-boot volume)
    if (_wcsicmp(g_sysDrive, L"X:") != 0) {
        if (GetFileAttributesW(L"X:\\Windows") == INVALID_FILE_ATTRIBUTES) {
            if (DefineDosDeviceW(0, L"X:", target)) {
                LogLine(L"Mapped X:\\ -> %s transparently for legacy WinPE apps.", target);
            }
        }
    }

    // 2. Dynamic Y:\ compatibility for HBCD_PE, Sergei Strelec, Xemom1, Win10XPE/Win11XPE, PhoenixPE, Gandalf, MediCat
    if (_wcsicmp(g_sysDrive, L"Y:") != 0 && GetDriveTypeW(L"Y:\\") == DRIVE_NO_ROOT_DIR) {
        const wchar_t* markers[] = {
            L"HBCD_PE.ini", L"HBCD_PE", L"CdUsb.y", L"SSTR\\MInst", L"W8PE\\PeSoft", L"PeSoft",
            L"Programs", L"PEPrograms", L"MInst", L"HBCD"
        };
        bool hasCompanion = false;
        for (const wchar_t* m : markers) {
            wchar_t p[MAX_PATH];
            _snwprintf_s(p, _countof(p), _TRUNCATE, L"%s\\%s", g_sysDrive, m);
            if (GetFileAttributesW(p) != INVALID_FILE_ATTRIBUTES) {
                hasCompanion = true;
                break;
            }
        }
        if (hasCompanion) {
            if (DefineDosDeviceW(0, L"Y:", target)) {
                LogLine(L"Mapped Y:\\ -> %s transparently for HBCD/Strelec/XPE tools.", target);
            }
        }
    }
}

static bool QueueBootRename(const wchar_t* srcPath, const wchar_t* dstPath) {
    // MoveFileExW with MOVEFILE_DELAY_UNTIL_REBOOT appends to
    // HKLM\SYSTEM\CurrentControlSet\Control\Session Manager\PendingFileRenameOperations
    // which smss.exe executes BEFORE NtInitializeRegistry loads SOFTWARE/DEFAULT/SAM/SECURITY!
    if (dstPath == NULL) {
        return MoveFileExW(srcPath, NULL, MOVEFILE_DELAY_UNTIL_REBOOT) != FALSE;
    }
    return MoveFileExW(srcPath, dstPath, MOVEFILE_DELAY_UNTIL_REBOOT | MOVEFILE_REPLACE_EXISTING) != FALSE;
}

static bool SaveAndCommitHive(HKEY hRoot, const wchar_t* subKey, const wchar_t* destHivePath, bool allowDeferred) {
    HKEY hKey = hRoot;
    bool opened = false;
    if (subKey && subKey[0]) {
        LONG rc = RegOpenKeyExW(hRoot, subKey, 0, KEY_READ, &hKey);
        if (rc != ERROR_SUCCESS) {
            LogLine(L"SaveAndCommitHive: RegOpenKeyEx(%s) failed (%ld)", subKey, rc);
            return false;
        }
        opened = true;
    }

    wchar_t tmpPath[MAX_PATH];
    _snwprintf_s(tmpPath, _countof(tmpPath), _TRUNCATE, L"%s.persist.new", destHivePath);
    DeleteFileW(tmpPath);

    LONG rc = RegSaveKeyExW(hKey, tmpPath, NULL, REG_LATEST_FORMAT);
    if (rc != ERROR_SUCCESS) {
        DeleteFileW(tmpPath);
        rc = RegSaveKeyExW(hKey, tmpPath, NULL, 1 /*REG_STANDARD_FORMAT for Win7 fallback*/);
    }
    if (rc != ERROR_SUCCESS) {
        DeleteFileW(tmpPath);
        rc = RegSaveKeyW(hKey, tmpPath, NULL);
    }
    if (opened) RegCloseKey(hKey);

    if (rc != ERROR_SUCCESS) {
        LogLine(L"SaveAndCommitHive: RegSaveKeyEx(%s) failed (%ld)", destHivePath, rc);
        DeleteFileW(tmpPath);
        return false;
    }

    // Flush the staged hive file to NTFS disk before swap
    HANDLE hf = CreateFileW(tmpPath, GENERIC_READ | GENERIC_WRITE, 0, NULL, OPEN_EXISTING, 0, NULL);
    if (hf != INVALID_HANDLE_VALUE) {
        FlushFileBuffers(hf);
        CloseHandle(hf);
    }

    wchar_t log1[MAX_PATH], log2[MAX_PATH], bakPath[MAX_PATH];
    _snwprintf_s(log1, _countof(log1), _TRUNCATE, L"%s.LOG1", destHivePath);
    _snwprintf_s(log2, _countof(log2), _TRUNCATE, L"%s.LOG2", destHivePath);
    _snwprintf_s(bakPath, _countof(bakPath), _TRUNCATE, L"%s.persist.bak", destHivePath);

    // 1. Try direct live atomic replace (succeeds immediately for SYSTEM & NTUSER.DAT in MiniNT!)
    DeleteFileW(log1);
    DeleteFileW(log2);
    if (MoveFileExW(tmpPath, destHivePath, MOVEFILE_REPLACE_EXISTING | MOVEFILE_WRITE_THROUGH)) {
        LogLine(L"Committed hive LIVE -> %s OK", destHivePath);
        return true;
    }
    DWORD moveErr = GetLastError();

    // 2. If kernel holds a handle (SOFTWARE, DEFAULT, SAM, SECURITY): try official RegReplaceKeyW first
    if (allowDeferred && subKey && subKey[0]) {
        DeleteFileW(bakPath);
        LONG repRc = RegReplaceKeyW(hRoot, subKey, tmpPath, bakPath);
        if (repRc == ERROR_SUCCESS) {
            LogLine(L"Committed hive via RegReplaceKeyW -> %s OK", destHivePath);
            return true;
        }
        LogLine(L"RegReplaceKeyW(%s) returned %ld (MoveFileEx=%lu); staging via smss PendingFileRenameOperations",
                subKey, repRc, moveErr);

        // 3. Bulletproof fallback: queue smss.exe pre-hive-load rename in SYSTEM\CurrentControlSet\Control\Session Manager!
        // Because SYSTEM is committed LIVE right after this, smss.exe will atomically swap this hive
        // on the very next boot BEFORE ntoskrnl opens SOFTWARE/DEFAULT/SAM/SECURITY!
        QueueBootRename(log1, NULL);
        QueueBootRename(log2, NULL);
        if (QueueBootRename(tmpPath, destHivePath)) {
            LogLine(L"Staged hive for smss boot-swap -> %s OK", destHivePath);
            return true;
        }
        LogLine(L"QueueBootRename(%s) failed (%lu)", destHivePath, GetLastError());
    }

    DeleteFileW(tmpPath);
    return false;
}

static void FlushSystemVolume() {
    wchar_t volPath[16];
    _snwprintf_s(volPath, _countof(volPath), _TRUNCATE, L"\\\\.\\%s", g_sysDrive);
    HANDLE hVol = CreateFileW(volPath, GENERIC_WRITE, FILE_SHARE_READ | FILE_SHARE_WRITE,
                              NULL, OPEN_EXISTING, 0, NULL);
    if (hVol != INVALID_HANDLE_VALUE) {
        FlushFileBuffers(hVol);
        CloseHandle(hVol);
    }
}

static bool IsNt6Os() {
    // Check CurrentMajorVersionNumber in SOFTWARE (absent on Win7/8/8.1, >= 10 on Win10/11)
    HKEY hVer = NULL;
    if (RegOpenKeyExW(HKEY_LOCAL_MACHINE, L"SOFTWARE\\Microsoft\\Windows NT\\CurrentVersion", 0, KEY_READ, &hVer) == ERROR_SUCCESS) {
        DWORD maj = 0, cb = sizeof(maj);
        LONG rc = RegGetValueW(hVer, NULL, L"CurrentMajorVersionNumber", RRF_RT_REG_DWORD, NULL, &maj, &cb);
        RegCloseKey(hVer);
        if (rc == ERROR_SUCCESS && maj >= 10) return false;
        return true;
    }
    return false;
}

static void EnsureSystemBootKeysForNextBoot() {
    // Winlogon resets HKLM\SYSTEM\Setup\SetupType from 1 to 0 in memory after launching winpeshl.exe,
    // and PECMD.INI / wpeinit may set SystemSetupInProgress=0 or Respecialize=1!
    HKEY hSetup = NULL;
    if (RegOpenKeyExW(HKEY_LOCAL_MACHINE, L"SYSTEM\\Setup", 0, KEY_WRITE, &hSetup) == ERROR_SUCCESS) {
        DWORD one = 1;
        RegSetValueExW(hSetup, L"SetupType", 0, REG_DWORD, (const BYTE*)&one, sizeof(one));
        RegSetValueExW(hSetup, L"SystemSetupInProgress", 0, REG_DWORD, (const BYTE*)&one, sizeof(one));
        RegDeleteValueW(hSetup, L"Respecialize");
        RegCloseKey(hSetup);
    }
    // Strip volatile LSA PID written at boot by lsass.exe
    HKEY hLsa = NULL;
    if (RegOpenKeyExW(HKEY_LOCAL_MACHINE, L"SYSTEM\\ControlSet001\\Control\\Lsa", 0, KEY_WRITE, &hLsa) == ERROR_SUCCESS) {
        RegDeleteValueW(hLsa, L"LsaPid");
        RegCloseKey(hLsa);
    }
    // Disable volatile/unsigned RAMDisk boot-start drivers (fbwf, firadisk, winvblk, svbus)
    // that PECMD.INI / Xemom1 scripts install at runtime and would block winload.efi on next UEFI reboot!
    const wchar_t* disableDrvs[] = { L"fbwf", L"firadisk", L"winvblk", L"svbus" };
    for (const wchar_t* drv : disableDrvs) {
        wchar_t svcKey[128];
        _snwprintf_s(svcKey, _countof(svcKey), _TRUNCATE, L"SYSTEM\\ControlSet001\\Services\\%s", drv);
        HKEY hDrv = NULL;
        if (RegOpenKeyExW(HKEY_LOCAL_MACHINE, svcKey, 0, KEY_WRITE, &hDrv) == ERROR_SUCCESS) {
            DWORD four = 4;
            RegSetValueExW(hDrv, L"Start", 0, REG_DWORD, (const BYTE*)&four, sizeof(four));
            RegCloseKey(hDrv);
        }
    }
    // Remove static DOS Devices\X: if present (shadows real flat-boot X: volume and causes 0xc000021a!)
    HKEY hDos = NULL;
    if (RegOpenKeyExW(HKEY_LOCAL_MACHINE, L"SYSTEM\\ControlSet001\\Control\\Session Manager\\DOS Devices",
                      0, KEY_WRITE, &hDos) == ERROR_SUCCESS) {
        RegDeleteValueW(hDos, L"X:");
        RegCloseKey(hDos);
    }
    // Clear MountedDevices so mountmgr cleanly binds X: to the boot partition even if moved to another PC/port
    RegDeleteTreeW(HKEY_LOCAL_MACHINE, L"SYSTEM\\MountedDevices");
}

static void CleanupOldPendingRenames() {
    // Clear stale PendingFileRenameOperations from previous boot before queueing fresh hive swaps
    HKEY hSm = NULL;
    if (RegOpenKeyExW(HKEY_LOCAL_MACHINE, L"SYSTEM\\CurrentControlSet\\Control\\Session Manager",
                      0, KEY_WRITE, &hSm) == ERROR_SUCCESS) {
        RegDeleteValueW(hSm, L"PendingFileRenameOperations");
        RegCloseKey(hSm);
    }
}

static bool CommitAllChanges(const wchar_t* reason) {
    LogLine(L"CommitAllChanges triggered (%s) [mode=%s]",
            reason, g_isMiniNT ? L"MiniNT-AtomicCommit" : L"NativeKernel-RW");

    RegFlushKey(HKEY_LOCAL_MACHINE);
    RegFlushKey(HKEY_USERS);
    RegFlushKey(HKEY_CURRENT_USER);

    bool ok = true;
    if (g_isMiniNT) {
        wchar_t cfgDir[MAX_PATH];
        _snwprintf_s(cfgDir, _countof(cfgDir), _TRUNCATE, L"%s\\System32\\config", g_winDir);

        CleanupOldPendingRenames();

        wchar_t path[MAX_PATH];
        _snwprintf_s(path, _countof(path), _TRUNCATE, L"%s\\SOFTWARE", cfgDir);
        if (!SaveAndCommitHive(HKEY_LOCAL_MACHINE, L"SOFTWARE", path, true)) ok = false;

        _snwprintf_s(path, _countof(path), _TRUNCATE, L"%s\\DEFAULT", cfgDir);
        SaveAndCommitHive(HKEY_USERS, L".DEFAULT", path, true);

        // NOTE: Do NOT replace SAM or SECURITY in WinPE!
        // WinPE runs under NT AUTHORITY\SYSTEM and regenerates ephemeral LSA secrets in SECURITY at boot;
        // replacing SECURITY with a runtime snapshot causes lsass.exe to exit with 0xc000021a on reboot.

        // Save default user profile NTUSER.DAT
        wchar_t ntuser[MAX_PATH];
        _snwprintf_s(ntuser, _countof(ntuser), _TRUNCATE, L"%s\\Users\\Default\\NTUSER.DAT", g_sysDrive);
        if (GetFileAttributesW(ntuser) != INVALID_FILE_ATTRIBUTES) {
            SaveAndCommitHive(HKEY_CURRENT_USER, NULL, ntuser, false);
        }

        // On Windows 10/11 (NT 10.0+): commit SYSTEM live after restoring SetupType=1 + SystemSetupInProgress=1.
        // On Windows 7/8/8.1 (NT 6.x): RegSaveKeyExW(SYSTEM) captures volatile PnP/HAL/LSA runtime keys that stall
        // NT 6.x cold reboots, so preserve the clean patched SYSTEM hive while persisting SOFTWARE, DEFAULT & HKCU!
        if (!IsNt6Os()) {
            EnsureSystemBootKeysForNextBoot();
            _snwprintf_s(path, _countof(path), _TRUNCATE, L"%s\\SYSTEM", cfgDir);
            if (!SaveAndCommitHive(HKEY_LOCAL_MACHINE, L"SYSTEM", path, false)) ok = false;
        } else {
            LogLine(L"NT 6.x (Win7/8/8.1 PE) detected: preserved clean SYSTEM hive; SOFTWARE/DEFAULT/HKCU committed OK");
        }
    }

    FlushSystemVolume();
    g_saveCount++;
    GetLocalTime(&g_lastSaveTime);
    LogLine(L"CommitAllChanges finished (#%lu, ok=%d)", g_saveCount, ok ? 1 : 0);
    return ok;
}

static bool LaunchWinpeshlOrigIni() {
    bool launchedAny = false;
    wchar_t origIni[MAX_PATH];
    _snwprintf_s(origIni, _countof(origIni), _TRUNCATE, L"%s\\System32\\winpeshl.orig.ini", g_winDir);
    if (GetFileAttributesW(origIni) != INVALID_FILE_ATTRIBUTES) {
        wchar_t appPath[MAX_PATH] = {};
        if (GetPrivateProfileStringW(L"LaunchApp", L"AppPath", L"", appPath, _countof(appPath), origIni) > 0) {
            wchar_t exp[MAX_PATH];
            ExpandEnvironmentStringsW(appPath, exp, _countof(exp));
            STARTUPINFOW si = { sizeof(si) };
            PROCESS_INFORMATION pi = {};
            if (CreateProcessW(NULL, exp, NULL, NULL, FALSE, 0, NULL, NULL, &si, &pi)) {
                CloseHandle(pi.hThread);
                CloseHandle(pi.hProcess);
                LogLine(L"Launched original [LaunchApp]: %s", exp);
                launchedAny = true;
            }
        }
        wchar_t sectionBuf[8192] = {};
        DWORD len = GetPrivateProfileSectionW(L"LaunchApps", sectionBuf, _countof(sectionBuf), origIni);
        if (len > 0) {
            for (const wchar_t* p = sectionBuf; *p; p += wcslen(p) + 1) {
                std::wstring line(p);
                std::wstring cmd;
                size_t comma = line.find(L',');
                if (comma != std::wstring::npos) {
                    std::wstring exe = line.substr(0, comma);
                    std::wstring args = line.substr(comma + 1);
                    for (wchar_t& ch : args) if (ch == L',') ch = L' ';
                    cmd = L"\"" + exe + L"\" " + args;
                } else {
                    cmd = line;
                }
                wchar_t exp[1024];
                ExpandEnvironmentStringsW(cmd.c_str(), exp, _countof(exp));
                STARTUPINFOW si = { sizeof(si) };
                PROCESS_INFORMATION pi = {};
                if (CreateProcessW(NULL, exp, NULL, NULL, FALSE, 0, NULL, NULL, &si, &pi)) {
                    CloseHandle(pi.hThread);
                    CloseHandle(pi.hProcess);
                    LogLine(L"Launched original [LaunchApps]: %s", exp);
                    launchedAny = true;
                }
            }
        }
    }
    return launchedAny;
}

static void LaunchOriginalShell() {
    bool launchedAny = false;

    // 1. Check preserved original SYSTEM\Setup\CmdLine (used by Xemom1 PECMD, Win7PE SE, Win8PE SE, Gandalf)
    wchar_t origCmdFile[MAX_PATH];
    _snwprintf_s(origCmdFile, _countof(origCmdFile), _TRUNCATE, L"%s\\System32\\winpe_orig_cmdline.txt", g_winDir);
    if (GetFileAttributesW(origCmdFile) != INVALID_FILE_ATTRIBUTES) {
        HANDLE hf = CreateFileW(origCmdFile, GENERIC_READ, FILE_SHARE_READ, NULL, OPEN_EXISTING, 0, NULL);
        if (hf != INVALID_HANDLE_VALUE) {
            char buf[1024] = {};
            DWORD rd = 0;
            if (ReadFile(hf, buf, sizeof(buf) - 1, &rd, NULL) && rd > 0) {
                buf[rd] = '\0';
                while (rd > 0 && (buf[rd - 1] == '\r' || buf[rd - 1] == '\n' || buf[rd - 1] == ' ')) buf[--rd] = '\0';
                if (rd > 0) {
                    wchar_t wcmd[1024] = {}, exp[1024] = {};
                    MultiByteToWideChar(CP_UTF8, 0, buf, -1, wcmd, _countof(wcmd));
                    ExpandEnvironmentStringsW(wcmd, exp, _countof(exp));
                    STARTUPINFOW si = { sizeof(si) };
                    PROCESS_INFORMATION pi = {};
                    if (CreateProcessW(NULL, exp, NULL, NULL, FALSE, 0, NULL, NULL, &si, &pi)) {
                        CloseHandle(pi.hThread);
                        CloseHandle(pi.hProcess);
                        LogLine(L"Launched preserved SYSTEM\\Setup\\CmdLine: %s", exp);
                        launchedAny = true;
                    }
                }
            }
            CloseHandle(hf);
        }
    }

    // 2. Check preserved winpeshl.orig.ini (used by HBCD_PE, Sergei Strelec, Win10XPE/PhoenixPE, ADK)
    if (!launchedAny) {
        launchedAny = LaunchWinpeshlOrigIni();
    }

    if (!launchedAny) {
        // Fallback: launch cmd.exe /k startnet.cmd
        wchar_t cmdLine[512];
        _snwprintf_s(cmdLine, _countof(cmdLine), _TRUNCATE, L"\"%s\\System32\\cmd.exe\" /k \"%s\\System32\\startnet.cmd\"", g_winDir, g_winDir);
        STARTUPINFOW si = { sizeof(si) };
        PROCESS_INFORMATION pi = {};
        if (CreateProcessW(NULL, cmdLine, NULL, NULL, FALSE, CREATE_NEW_CONSOLE, NULL, NULL, &si, &pi)) {
            CloseHandle(pi.hThread);
            CloseHandle(pi.hProcess);
            LogLine(L"Launched fallback shell: %s", cmdLine);
        }
    }
}

static void DoPersistentPowerAction(bool reboot) {
    CommitAllChanges(reboot ? L"UserReboot" : L"UserShutdown");
    EnablePrivilege(SE_SHUTDOWN_NAME);
    UINT flags = (reboot ? EWX_REBOOT : EWX_POWEROFF) | EWX_FORCEIFHUNG;
    if (!ExitWindowsEx(flags, SHTDN_REASON_MAJOR_OPERATINGSYSTEM | SHTDN_REASON_MINOR_MAINTENANCE)) {
        InitiateSystemShutdownExW(NULL, NULL, 0, TRUE, reboot ? TRUE : FALSE,
                                  SHTDN_REASON_MAJOR_OPERATINGSYSTEM);
    }
}

static BOOL WINAPI ConsoleCtrlHandler(DWORD ctrlType) {
    if (ctrlType == CTRL_SHUTDOWN_EVENT || ctrlType == CTRL_LOGOFF_EVENT || ctrlType == CTRL_CLOSE_EVENT) {
        CommitAllChanges(L"ConsoleShutdownEvent");
        return FALSE;
    }
    return FALSE;
}

static LRESULT CALLBACK HiddenWndProc(HWND hwnd, UINT msg, WPARAM wp, LPARAM lp) {
    switch (msg) {
        case WM_TIMER:
            if (wp == kTimerId) {
                CommitAllChanges(L"PeriodicAutoSave");
            }
            return 0;

        case WM_QUERYENDSESSION:
            CommitAllChanges(L"WM_QUERYENDSESSION");
            return TRUE;

        case WM_ENDSESSION:
            if (wp) CommitAllChanges(L"WM_ENDSESSION");
            return 0;

        case WM_TRAYICON:
            if (lp == WM_RBUTTONUP || lp == WM_LBUTTONUP) {
                HMENU hMenu = CreatePopupMenu();
                AppendMenuW(hMenu, MF_STRING, ID_TRAY_SAVE, L"Save All Changes Now");
                AppendMenuW(hMenu, MF_STRING, ID_TRAY_STATUS, L"Persistence Status...");
                AppendMenuW(hMenu, MF_SEPARATOR, 0, NULL);
                AppendMenuW(hMenu, MF_STRING, ID_TRAY_REBOOT, L"Persistent Reboot");
                AppendMenuW(hMenu, MF_STRING, ID_TRAY_SHUTDOWN, L"Persistent Shutdown");
                AppendMenuW(hMenu, MF_SEPARATOR, 0, NULL);
                AppendMenuW(hMenu, MF_STRING, ID_TRAY_EXIT, L"Stop Persistence Monitor");
                POINT pt;
                GetCursorPos(&pt);
                SetForegroundWindow(hwnd);
                TrackPopupMenu(hMenu, TPM_BOTTOMALIGN | TPM_LEFTALIGN, pt.x, pt.y, 0, hwnd, NULL);
                DestroyMenu(hMenu);
            }
            return 0;

        case WM_COMMAND:
            switch (LOWORD(wp)) {
                case ID_TRAY_SAVE:
                    CommitAllChanges(L"ManualTrayClick");
                    break;
                case ID_TRAY_STATUS: {
                    wchar_t info[512];
                    _snwprintf_s(info, _countof(info), _TRUNCATE,
                        L"WinPE 7-11 Persistent Disk Service\n\n"
                        L"Mode: %s\n"
                        L"System Drive: %s\n"
                        L"Commits Performed: %lu\n"
                        L"Last Commit: %02u:%02u:%02u\n"
                        L"Log: %s",
                        g_isMiniNT ? L"MiniNT Flat-Boot (Atomic Hive Commit)" : L"Native Kernel R/W (Direct NTFS + Registry)",
                        g_sysDrive, g_saveCount,
                        g_lastSaveTime.wHour, g_lastSaveTime.wMinute, g_lastSaveTime.wSecond,
                        g_logPath);
                    MessageBoxW(hwnd, info, kAppName, MB_OK | MB_ICONINFORMATION);
                    break;
                }
                case ID_TRAY_REBOOT:
                    DoPersistentPowerAction(true);
                    break;
                case ID_TRAY_SHUTDOWN:
                    DoPersistentPowerAction(false);
                    break;
                case ID_TRAY_EXIT:
                    CommitAllChanges(L"UserExit");
                    PostQuitMessage(0);
                    break;
            }
            return 0;

        case WM_DESTROY:
            if (g_trayAdded) Shell_NotifyIconW(NIM_DELETE, &g_nid);
            PostQuitMessage(0);
            return 0;
    }
    return DefWindowProcW(hwnd, msg, wp, lp);
}

int WINAPI wWinMain(HINSTANCE hInst, HINSTANCE, LPWSTR, int) {
    InitEnvironment();
    EnablePrivilege(SE_BACKUP_NAME);
    EnablePrivilege(SE_RESTORE_NAME);
    EnablePrivilege(SE_SHUTDOWN_NAME);

    int argc = 0;
    LPWSTR* argv = CommandLineToArgvW(GetCommandLineW(), &argc);
    bool modeSave = false, modeStatus = false, modeReboot = false, modeShutdown = false, noShell = false;
    for (int i = 1; i < argc; i++) {
        if (_wcsicmp(argv[i], L"--save") == 0) modeSave = true;
        else if (_wcsicmp(argv[i], L"--status") == 0) modeStatus = true;
        else if (_wcsicmp(argv[i], L"--reboot") == 0) modeReboot = true;
        else if (_wcsicmp(argv[i], L"--shutdown") == 0) modeShutdown = true;
        else if (_wcsicmp(argv[i], L"--no-shell") == 0) noShell = true;
    }
    if (argv) LocalFree(argv);

    if (modeSave) {
        return CommitAllChanges(L"CLI--save") ? 0 : 1;
    }
    if (modeReboot) {
        DoPersistentPowerAction(true);
        return 0;
    }
    if (modeShutdown) {
        DoPersistentPowerAction(false);
        return 0;
    }
    if (modeStatus) {
        wchar_t info[512];
        _snwprintf_s(info, _countof(info), _TRUNCATE,
            L"WinPEPersistSvc Status: Mode=%s Drive=%s Log=%s",
            g_isMiniNT ? L"MiniNT-AtomicCommit" : L"NativeKernel-RW", g_sysDrive, g_logPath);
        LogLine(L"%s", info);
        return 0;
    }

    // Single-instance guard: if PECMD.INI calls winpeshl.exe while we are already running,
    // pass through directly to winpeshl.orig.ini (e.g. wpeinit.exe) and exit cleanly without recursion!
    HANDLE hSingle = CreateMutexW(NULL, FALSE, L"Global\\WinPEPersistSvc_Daemon_Singleton");
    if (hSingle && GetLastError() == ERROR_ALREADY_EXISTS) {
        LogLine(L"Secondary winpeshl invocation detected (e.g. PECMD.INI); delegating to winpeshl.orig.ini");
        LaunchWinpeshlOrigIni();
        CloseHandle(hSingle);
        return 0;
    }

    // Daemon mode (launched at boot by winpeshl.ini)
    SetProcessShutdownParameters(0x3FF, SHUTDOWN_NORETRY);
    SetConsoleCtrlHandler(ConsoleCtrlHandler, TRUE);

    LogLine(L"WinPEPersistSvc started. Mode=%s SystemDrive=%s",
            g_isMiniNT ? L"MiniNT-AtomicCommit" : L"NativeKernel-RW", g_sysDrive);

    EnsureExternalDriveMappings();
    if (!noShell) {
        LaunchOriginalShell();
    }

    WNDCLASSEXW wc = { sizeof(wc) };
    wc.lpfnWndProc = HiddenWndProc;
    wc.hInstance = hInst;
    wc.lpszClassName = kWndClass;
    RegisterClassExW(&wc);

    HWND hwnd = CreateWindowExW(0, kWndClass, kAppName, 0, 0, 0, 0, 0, NULL, NULL, hInst, NULL);
    if (!hwnd) return 1;

    // Try adding tray icon (succeeds when Explorer/WinXShell taskbar is present)
    g_nid.cbSize = sizeof(g_nid);
    g_nid.hWnd = hwnd;
    g_nid.uID = 1;
    g_nid.uFlags = NIF_MESSAGE | NIF_ICON | NIF_TIP;
    g_nid.uCallbackMessage = WM_TRAYICON;
    HICON hTrayIcon = (HICON)LoadImageW(hInst, MAKEINTRESOURCEW(1), IMAGE_ICON, 16, 16, LR_DEFAULTCOLOR);
    g_nid.hIcon = hTrayIcon ? hTrayIcon : LoadIconW(NULL, IDI_SHIELD);
    wcscpy_s(g_nid.szTip, g_isMiniNT
        ? L"WinPE 7-11 Persistent Disk (Atomic Hive Sync Active)"
        : L"WinPE 7-11 Persistent Disk (Native Kernel R/W Active)");
    g_trayAdded = (Shell_NotifyIconW(NIM_ADD, &g_nid) != FALSE);

    SetTimer(hwnd, kTimerId, kAutoSaveIntervalMs, NULL);

    MSG msg;
    while (GetMessageW(&msg, NULL, 0, 0) > 0) {
        TranslateMessage(&msg);
        DispatchMessageW(&msg);
    }
    return 0;
}
