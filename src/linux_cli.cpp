// linux_cli.cpp - Native Linux C++17 CLI companion for Universal WinPE 7-11 Disk Patcher
// Supports WinPE 3.x (Win7), 4.0 (Win8), 5.x (Win8.1), 10, 11 (x64 & x86)
// and custom distros: HBCD_PE, Sergei Strelec, Xemom1, Win10XPE/PhoenixPE, Gandalf, MediCat, Win7PE SE.
// Uses libhivex + wimapply + ntfscp + mkfs.ntfs + mkfs.vfat + mtools + sgdisk (zero root required).
#ifndef _WIN32

#include <hivex.h>
#include <stdio.h>
#include <stdlib.h>
#include <stdint.h>
#include <string.h>
#include <sys/stat.h>
#include <unistd.h>
#include <string>
#include <vector>
#include "patcher_core.h"
#include "embedded_persist_svc.h"
#include "gpt_mbr.h"
#include "fat32_fs.h"
#include "regf_hive.h"
#include "bcd_utils.h"
#include "win_diskpart.h"
#include "iso_wim_auto.h"

namespace winpe {

static bool FileExists(const std::string& p) {
    struct stat st;
    return stat(p.c_str(), &st) == 0 && S_ISREG(st.st_mode);
}

static bool DirExists(const std::string& p) {
    struct stat st;
    return stat(p.c_str(), &st) == 0 && S_ISDIR(st.st_mode);
}

static bool PathExists(const std::string& p) {
    struct stat st;
    return stat(p.c_str(), &st) == 0;
}

static std::string ParentDir(const std::string& p) {
    std::string r = p;
    while (r.size() > 1 && r.back() == '/') r.pop_back();
    size_t pos = r.find_last_of('/');
    if (pos == std::string::npos) return ".";
    if (pos == 0) return "/";
    return r.substr(0, pos);
}

static std::string FindSourceIsoRoot(const std::string& srcWim) {
    std::string dir = ParentDir(srcWim);
    size_t pos = dir.find_last_of('/');
    std::string leaf = ToLowerAscii(pos == std::string::npos ? dir : dir.substr(pos + 1));
    if (leaf == "sources" || leaf == "sstr" || leaf == "w8pe" || leaf == "boot" || leaf == "casper") {
        return ParentDir(dir);
    }
    return dir;
}

static int RunSh(const std::string& cmd, LogCallback onLog) {
    if (onLog) onLog("  $ " + cmd);
    int rc = system(cmd.c_str());
    return WIFEXITED(rc) ? WEXITSTATUS(rc) : -1;
}

static bool PatchHiveValue(const std::string& hivePath, const std::string& keyPath,
                           const std::string& valName, hive_type type,
                           const uint8_t* data, size_t len) {
    hive_h* h = hivex_open(hivePath.c_str(), HIVEX_OPEN_WRITE);
    if (!h) return false;
    hive_node_h node = hivex_root(h);
    std::string copy = keyPath;
    char* saveptr = nullptr;
    char* tok = strtok_r(&copy[0], "\\/", &saveptr);
    while (tok) {
        hive_node_h next = hivex_node_get_child(h, node, tok);
        if (!next) {
            next = hivex_node_add_child(h, node, tok);
            if (!next) { hivex_close(h); return false; }
        }
        node = next;
        tok = strtok_r(nullptr, "\\/", &saveptr);
    }
    hive_set_value v;
    v.key = (char*)valName.c_str();
    v.t = type;
    v.len = len;
    v.value = (char*)data;
    bool ok = (hivex_node_set_value(h, node, &v, 0) == 0 && hivex_commit(h, nullptr, 0) == 0);
    hivex_close(h);
    return ok;
}

static bool PatchHiveDwordIfKeyExists(const std::string& hivePath, const std::string& keyPath,
                                      const std::string& valName, uint32_t d) {
    hive_h* h = hivex_open(hivePath.c_str(), HIVEX_OPEN_WRITE);
    if (!h) return false;
    hive_node_h node = hivex_root(h);
    std::string copy = keyPath;
    char* saveptr = nullptr;
    char* tok = strtok_r(&copy[0], "\\/", &saveptr);
    while (tok) {
        node = hivex_node_get_child(h, node, tok);
        if (!node) { hivex_close(h); return false; }
        tok = strtok_r(nullptr, "\\/", &saveptr);
    }
    hive_set_value v;
    v.key = (char*)valName.c_str();
    v.t = hive_t_REG_DWORD;
    v.len = 4;
    v.value = (char*)&d;
    bool ok = (hivex_node_set_value(h, node, &v, 0) == 0 && hivex_commit(h, nullptr, 0) == 0);
    hivex_close(h);
    return ok;
}

static std::string ReadHiveSz(const std::string& hivePath, const std::string& keyPath, const std::string& valName) {
    hive_h* h = hivex_open(hivePath.c_str(), 0);
    if (!h) return "";
    hive_node_h node = hivex_root(h);
    std::string copy = keyPath;
    char* saveptr = nullptr;
    char* tok = strtok_r(&copy[0], "\\/", &saveptr);
    while (tok) {
        node = hivex_node_get_child(h, node, tok);
        if (!node) { hivex_close(h); return ""; }
        tok = strtok_r(nullptr, "\\/", &saveptr);
    }
    hive_value_h v = hivex_node_get_value(h, node, valName.c_str());
    std::string res;
    if (v) {
        char* s = hivex_value_string(h, v);
        if (s) { res = s; free(s); }
    }
    hivex_close(h);
    return res;
}

static bool PatchHiveSz(const std::string& hivePath, const std::string& keyPath,
                        const std::string& valName, const std::string& s) {
    std::vector<uint8_t> u16((s.size() + 1) * 2, 0);
    for (size_t i = 0; i < s.size(); i++) u16[i * 2] = (uint8_t)s[i];
    return PatchHiveValue(hivePath, keyPath, valName, hive_t_REG_SZ, u16.data(), u16.size());
}

static void ScanCompanionItemsPosix(const std::string& isoRoot, DetectedWinPeProfile& prof) {
    if (!DirExists(isoRoot)) return;
    static const char* kCompanions[] = {
        "HBCD_PE.ini", "HBCD_PE", "CustomDrivers", "CdUsb.y", "Programs", "PEPrograms",
        "W8PE/PeSoft", "PeSoft", "W8PE/GUEST.INI", "GUEST.INI",
        "MInst", "SSTR/MInst", "Apps", "Tools", "PortableApps", "HBCD", "Version.txt"
    };
    for (const char* item : kCompanions) {
        if (PathExists(isoRoot + "/" + item)) {
            prof.companionItems.push_back(item);
            std::string lo = ToLowerAscii(item);
            if (lo == "hbcd_pe.ini" || lo == "hbcd_pe" || lo == "hbcd") {
                prof.distro = WinPeDistro::HirensBootCdPe;
                prof.usesYDriveTools = true;
            } else if (lo == "sstr/minst" || lo == "minst") {
                if (prof.distro == WinPeDistro::GenericAdk) prof.distro = WinPeDistro::SergeiStrelec;
                prof.usesYDriveTools = true;
            } else if (lo == "cdusb.y" || lo == "programs" || lo == "peprograms") {
                if (prof.distro == WinPeDistro::GenericAdk) prof.distro = WinPeDistro::WinXpePhoenix;
                prof.usesYDriveTools = true;
            }
            prof.distroLabel = WinPeDistroLabel(prof.distro);
        }
    }
}

DetectedWinPeProfile InspectWinPeTargetOrSource(const std::string& path, int wimIndex) {
    DetectedWinPeProfile prof;
    if (DirExists(path)) {
        const char* peCandidates[] = {
            "/Windows/System32/winload.exe",
            "/Windows/System32/winload.efi",
            "/Windows/System32/ntoskrnl.exe"
        };
        for (const char* rel : peCandidates) {
            int arch = DetectPeMachineArch((path + rel).c_str());
            if (arch >= 0) {
                prof.archCode = arch;
                prof.archLabel = (arch == 0) ? "x86 (i386)" : (arch == 12 ? "ARM64" : "x64 (amd64)");
                break;
            }
        }
        std::string swHive = path + "/Windows/System32/config/SOFTWARE";
        if (FileExists(swHive)) {
            std::string bld = ReadHiveSz(swHive, "Microsoft\\Windows NT\\CurrentVersion", "CurrentBuildNumber");
            std::string ver = ReadHiveSz(swHive, "Microsoft\\Windows NT\\CurrentVersion", "CurrentVersion");
            uint32_t build = (uint32_t)atoi(bld.c_str());
            unsigned maj = 0, min = 0;
            if (sscanf(ver.c_str(), "%u.%u", &maj, &min) != 2) { maj = 0; min = 0; }
            if (build >= 10240) maj = 10;
            prof.buildNumber = build;
            prof.generation  = ClassifyWinPeGeneration(maj, min, build);
            prof.osLabel     = WinPeGenerationLabel(prof.generation, build);
        }
        ScanCompanionItemsPosix(path, prof);
        if (FileExists(path + "/Windows/System32/PEShell.exe") && prof.distro == WinPeDistro::GenericAdk) {
            prof.distro = WinPeDistro::Win78PeSe;
        } else if ((FileExists(path + "/Windows/System32/WinXShell.exe") ||
                    FileExists(path + "/Windows/System32/PECMD.exe")) &&
                   prof.distro == WinPeDistro::GenericAdk) {
            prof.distro = WinPeDistro::WinXpePhoenix;
            prof.usesYDriveTools = true;
        }
        prof.distroLabel       = WinPeDistroLabel(prof.distro);
        prof.supportsCompactOs = (prof.generation == WinPeGeneration::Win10_PE10 ||
                                  prof.generation == WinPeGeneration::Win11_PE11 ||
                                  prof.generation == WinPeGeneration::Unknown);
        prof.supportsUefi      = !(prof.generation == WinPeGeneration::Win7_PE3 && prof.archCode == 0);
        prof.needsLegacyAhci   = (prof.generation == WinPeGeneration::Win7_PE3);
        return prof;
    }

    WimInfo wim = ParseWimFile(path.c_str());
    if (wim.valid) {
        prof = DetectWinPeProfileFromWim(wim, wimIndex, path);
        ScanCompanionItemsPosix(FindSourceIsoRoot(path), prof);
    }
    return prof;
}

static int PatchWin7To11BootStorageHive(const std::string& sysHive) {
    static const char* kBootDrvs[] = {
        "storahci", "stornvme", "msahci", "iaStor", "iaStorV", "nvstor",
        "amdide", "viaide", "intelide", "pciide", "atapi", "ataport", "LSI_SAS",
        "UASPStor", "vmbus", "storvsc", "viostor", "vioscsi",
        "disk", "partmgr", "volmgr", "volmgrx", "volsnap", "mountmgr",
        "pci", "acpi", "ntfs"
    };
    int count = 0;
    for (const char* drv : kBootDrvs) {
        if (PatchHiveDwordIfKeyExists(sysHive, std::string("ControlSet001\\Services\\") + drv, "Start", 0)) {
            count++;
        }
    }
    return count;
}

std::vector<AuditCheckItem> AuditInstalledTarget(const std::string& targetRoot, bool /*checkBcd*/, const std::string& /*espRoot*/) {
    std::vector<AuditCheckItem> items;
    auto add = [&](const char* name, bool ok, const std::string& detail) {
        items.push_back({ name, ok, detail });
    };

    DetectedWinPeProfile prof = InspectWinPeTargetOrSource(targetRoot, 1);
    add("Detected WinPE Profile", true,
        prof.osLabel + " [" + prof.archLabel + "] - " + prof.distroLabel);

    bool hasEfi  = FileExists(targetRoot + "/Windows/System32/winload.efi") ||
                   FileExists(targetRoot + "/Windows/System32/Boot/winload.efi");
    bool hasBios = FileExists(targetRoot + "/Windows/System32/winload.exe") ||
                   FileExists(targetRoot + "/Windows/System32/Boot/winload.exe");
    add("Windows OS Loader (winload.efi / winload.exe)", hasEfi || hasBios,
        (hasEfi || hasBios) ? (std::string(hasEfi ? "UEFI winload.efi " : "") + (hasBios ? "BIOS winload.exe" : ""))
                            : "Missing");

    std::string sysHive = targetRoot + "/Windows/System32/config/SYSTEM";
    bool hasSys = FileExists(sysHive);
    add("SYSTEM Registry Hive", hasSys, hasSys ? "Present" : "Missing");

    std::string svcPath = targetRoot + "/Windows/System32/WinPEPersistSvc.exe";
    bool hasSvc = FileExists(svcPath);
    int svcArch = hasSvc ? DetectPeMachineArch(svcPath.c_str()) : -1;
    bool archMatch = hasSvc && (svcArch == prof.archCode || prof.archCode < 0);
    add("WinPEPersistSvc.exe Daemon (Arch-Matched)", hasSvc && archMatch,
        hasSvc ? (std::string("Installed (") + (svcArch == 0 ? "x86" : "x64") + ")") : "Missing");

    bool hasIni = FileExists(targetRoot + "/Windows/System32/winpeshl.ini");
    add("winpeshl.ini Shell Chain", hasIni, hasIni ? "Configured" : "Missing");

    if (hasSys) {
        hive_h* h = hivex_open(sysHive.c_str(), 0);
        if (h) {
            hive_node_h n = hivex_root(h);
            hive_node_h c = hivex_node_get_child(h, n, "ControlSet001");
            if (c) c = hivex_node_get_child(h, c, "Services");
            if (c) c = hivex_node_get_child(h, c, "fbwf");
            bool fbwfOff = true;
            if (c) {
                hive_value_h v = hivex_node_get_value(h, c, "Start");
                if (v) fbwfOff = (hivex_value_dword(h, v) == 4);
            }
            add("FBWF Write Filter Disabled", fbwfOff,
                !c ? "fbwf service absent (direct NTFS)" : (fbwfOff ? "Start=4 (Disabled)" : "Not disabled"));

            hive_node_h s = hivex_node_get_child(h, n, "Setup");
            bool setupOk = false;
            if (s) {
                hive_value_h v1 = hivex_node_get_value(h, s, "SystemSetupInProgress");
                hive_value_h v2 = hivex_node_get_value(h, s, "SetupType");
                setupOk = (v1 && v2 && hivex_value_dword(h, v1) == 1 && hivex_value_dword(h, v2) == 1);
            }
            add("SYSTEM\\Setup License Guard Intact", setupOk,
                setupOk ? "SystemSetupInProgress=1, SetupType=1" : "Setup keys missing/altered");
            hivex_close(h);
        }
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

    log("=== BootDeck Linux CLI v" WPP_VERSION_STR " (WinPE 7-11 / HBCD / Strelec / Xemom1) ===");

    if (opts.targetMode == InstallTargetMode::PatchExistingDir) {
        std::string root = opts.targetPath;
        DetectedWinPeProfile prof = InspectWinPeTargetOrSource(root, 1);
        res.profile = prof;
        log("[INFO] Detected OS     : " + prof.osLabel + " [" + prof.archLabel + "]");
        log("[INFO] Detected Distro : " + prof.distroLabel);

        std::string sysHive = root + "/Windows/System32/config/SYSTEM";
        if (!FileExists(sysHive)) {
            res.summary = "SYSTEM hive not found at " + sysHive;
            return res;
        }
        prog(30, "Patching offline SYSTEM hive (Win7-11)...");
        if (opts.disableFbwf) {
            if (PatchHiveDwordIfKeyExists(sysHive, "ControlSet001\\Services\\fbwf", "Start", 4))
                log("[OK] Disabled FBWF (Start=4)");
            else
                log("[INFO] fbwf service not present (direct NTFS writes)");
        }
        if (opts.enforceBootStorage) {
            int nDrvs = PatchWin7To11BootStorageHive(sysHive);
            log("[OK] Guaranteed SERVICE_BOOT_START (Start=0) on " + std::to_string(nDrvs) + " Win7-11 storage/bus drivers");
        }
        if (opts.disablePagefile) {
            uint8_t emptyMulti[4] = {0, 0, 0, 0};
            PatchHiveValue(sysHive, "ControlSet001\\Control\\Session Manager\\Memory Management",
                           "PagingFiles", hive_t_REG_MULTI_SZ, emptyMulti, 4);
        }
        if (opts.installPersistSvc) {
            // Preserve non-winpeshl SYSTEM\Setup\CmdLine (Win7PE SE / HBCD / Gandalf)
            std::string origCmd = ReadHiveSz(sysHive, "Setup", "CmdLine");
            std::string loCmd = ToLowerAscii(origCmd);
            if (!origCmd.empty() && loCmd.find("winpeshl") == std::string::npos && loCmd.find("winpepersistsvc") == std::string::npos) {
                PatchHiveSz(sysHive, "Setup", "CmdLine", "winpeshl.exe");
                FILE* fc = fopen((root + "/Windows/System32/winpe_orig_cmdline.txt").c_str(), "wb");
                if (fc) { fprintf(fc, "%s\r\n", origCmd.c_str()); fclose(fc); }
                log("[OK] Preserved custom SYSTEM\\Setup\\CmdLine ('" + origCmd + "') -> winpe_orig_cmdline.txt");
            }

            prog(60, "Installing arch-matched WinPEPersistSvc.exe...");
            bool isX86 = (prof.archCode == 0);
            const uint8_t* svcData = isX86 ? kEmbeddedPersistSvc32Data : kEmbeddedPersistSvcData;
            size_t         svcSize = isX86 ? kEmbeddedPersistSvc32Size : kEmbeddedPersistSvcSize;

            std::string svcPath = root + "/Windows/System32/WinPEPersistSvc.exe";
            FILE* f = fopen(svcPath.c_str(), "wb");
            if (f) { fwrite(svcData, 1, svcSize, f); fclose(f); }

            std::string iniPath = root + "/Windows/System32/winpeshl.ini";
            std::string origPath = root + "/Windows/System32/winpeshl.orig.ini";
            if (FileExists(iniPath) && !FileExists(origPath)) {
                RunSh("cp '" + iniPath + "' '" + origPath + "'", onLog);
            }
            FILE* fi = fopen(iniPath.c_str(), "wb");
            if (fi) {
                const char* ini = "[LaunchApps]\r\n%SystemRoot%\\System32\\WinPEPersistSvc.exe\r\n";
                fwrite(ini, 1, strlen(ini), fi);
                fclose(fi);
            }
            log(std::string("[OK] Installed WinPEPersistSvc.exe (") + (isX86 ? "x86" : "x64") + ") + winpeshl.ini");
        }
        res.audit = AuditInstalledTarget(root, false);
        res.success = true;
        res.summary = "Patched " + prof.osLabel + " (" + prof.distroLabel + ") cleanly.";
        prog(100, "Complete!");
        return res;
    }

    // CreateBootVhd / Raw GPT Disk Image mode (userspace, zero root!)
    if (!FileExists(opts.sourcePath)) {
        res.summary = "Source WIM not found: " + opts.sourcePath;
        return res;
    }
    DetectedWinPeProfile prof = InspectWinPeTargetOrSource(opts.sourcePath, opts.wimIndex);
    res.profile = prof;
    log("[INFO] Detected OS     : " + prof.osLabel + " [" + prof.archLabel + "]");
    log("[INFO] Detected Distro : " + prof.distroLabel);

    std::string workDir = opts.targetPath + ".work";
    RunSh("mkdir -p '" + workDir + "'", onLog);

    int espMb = 100;
    int osMb  = opts.vhdSizeMb > 512 ? (opts.vhdSizeMb - espMb - 4) : 1400;
    std::string espImg = workDir + "/esp.img";
    std::string osImg  = workDir + "/os.img";

    prog(15, "Formatting NTFS partition & applying WIM via libntfs-3g...");
    if (RunSh("truncate -s " + std::to_string(osMb) + "M '" + osImg + "' && "
              "mkfs.ntfs -F -Q -L WinPEDisk '" + osImg + "' >/dev/null && "
              "wimapply '" + opts.sourcePath + "' " + std::to_string(opts.wimIndex) + " '" + osImg + "'", onLog) != 0) {
        res.summary = "Failed to apply WIM to NTFS partition image";
        return res;
    }

    if (opts.copyCompanionFolders && !prof.companionItems.empty()) {
        prog(38, "Overlaying HBCD / Strelec / XPE companion folders onto NTFS image...");
        std::string isoRoot = FindSourceIsoRoot(opts.sourcePath);
        std::string stageDir = workDir + "/comp_stage";
        std::string compWim  = workDir + "/companions.wim";
        RunSh("mkdir -p '" + stageDir + "'", onLog);
        for (const std::string& item : prof.companionItems) {
            std::string srcItem = isoRoot + "/" + item;
            std::string dstParent = stageDir + "/" + ParentDir(item);
            if (item.find('/') != std::string::npos) {
                RunSh("mkdir -p '" + dstParent + "'", onLog);
            }
            std::string dstItem = stageDir + "/" + item;
            RunSh("cp -al '" + srcItem + "' '" + dstItem + "' 2>/dev/null || cp -a '" + srcItem + "' '" + dstItem + "'", onLog);
        }
        if (RunSh("wimcapture '" + stageDir + "' '" + compWim + "' --compress=none >/dev/null && "
                  "wimapply '" + compWim + "' 1 '" + osImg + "' >/dev/null", onLog) == 0) {
            log("[OK] Overlaid " + std::to_string(prof.companionItems.size()) + " ISO companion item(s) onto NTFS partition");
        }
        RunSh("rm -rf '" + stageDir + "' '" + compWim + "'", onLog);
    }

    prog(50, "Extracting & patching offline SYSTEM hive (Win7-11)...");
    std::string sysHive = workDir + "/SYSTEM";
    if (RunSh("ntfscat '" + osImg + "' /Windows/System32/config/SYSTEM > '" + sysHive + "'", onLog) != 0) {
        res.summary = "Failed to extract SYSTEM hive from applied NTFS image";
        return res;
    }
    if (opts.disableFbwf) PatchHiveDwordIfKeyExists(sysHive, "ControlSet001\\Services\\fbwf", "Start", 4);
    if (opts.enforceBootStorage) {
        int nDrvs = PatchWin7To11BootStorageHive(sysHive);
        log("[OK] Guaranteed SERVICE_BOOT_START (Start=0) on " + std::to_string(nDrvs) + " Win7-11 storage/bus drivers");
    }
    if (opts.disablePagefile) {
        uint8_t emptyMulti[4] = {0, 0, 0, 0};
        PatchHiveValue(sysHive, "ControlSet001\\Control\\Session Manager\\Memory Management",
                       "PagingFiles", hive_t_REG_MULTI_SZ, emptyMulti, 4);
    }

    std::string preservedCmd;
    if (opts.installPersistSvc) {
        std::string origCmd = ReadHiveSz(sysHive, "Setup", "CmdLine");
        std::string loCmd = ToLowerAscii(origCmd);
        if (!origCmd.empty() && loCmd.find("winpeshl") == std::string::npos && loCmd.find("winpepersistsvc") == std::string::npos) {
            preservedCmd = origCmd;
            PatchHiveSz(sysHive, "Setup", "CmdLine", "winpeshl.exe");
            log("[OK] Preserved custom SYSTEM\\Setup\\CmdLine ('" + preservedCmd + "')");
        }
    }
    RunSh("ntfscp '" + osImg + "' '" + sysHive + "' /Windows/System32/config/SYSTEM", onLog);

    if (opts.installPersistSvc) {
        prog(65, "Injecting arch-matched WinPEPersistSvc.exe + winpeshl.ini into NTFS image...");
        bool isX86 = (prof.archCode == 0);
        const uint8_t* svcData = isX86 ? kEmbeddedPersistSvc32Data : kEmbeddedPersistSvcData;
        size_t         svcSize = isX86 ? kEmbeddedPersistSvc32Size : kEmbeddedPersistSvcSize;

        std::string svcTmp = workDir + "/WinPEPersistSvc.exe";
        FILE* f = fopen(svcTmp.c_str(), "wb");
        if (f) { fwrite(svcData, 1, svcSize, f); fclose(f); }
        RunSh("ntfscp '" + osImg + "' '" + svcTmp + "' /Windows/System32/WinPEPersistSvc.exe", onLog);

        if (!preservedCmd.empty()) {
            std::string cmdTmp = workDir + "/winpe_orig_cmdline.txt";
            FILE* fc = fopen(cmdTmp.c_str(), "wb");
            if (fc) { fprintf(fc, "%s\r\n", preservedCmd.c_str()); fclose(fc); }
            RunSh("ntfscp '" + osImg + "' '" + cmdTmp + "' /Windows/System32/winpe_orig_cmdline.txt", onLog);
        }

        std::string origIni = workDir + "/winpeshl.orig.ini";
        if (RunSh("ntfscat '" + osImg + "' /Windows/System32/winpeshl.ini > '" + origIni + "' 2>/dev/null", onLog) == 0) {
            struct stat st;
            if (stat(origIni.c_str(), &st) == 0 && st.st_size > 0) {
                RunSh("ntfscp '" + osImg + "' '" + origIni + "' /Windows/System32/winpeshl.orig.ini", onLog);
            }
        }
        std::string newIni = workDir + "/winpeshl.ini";
        FILE* fi = fopen(newIni.c_str(), "wb");
        if (fi) {
            const char* ini = "[LaunchApps]\r\n%SystemRoot%\\System32\\WinPEPersistSvc.exe\r\n";
            fwrite(ini, 1, strlen(ini), fi);
            fclose(fi);
        }
        RunSh("ntfscp '" + osImg + "' '" + newIni + "' /Windows/System32/winpeshl.ini", onLog);
    }

    prog(78, "Extracting UEFI boot files & building Flat-Boot GPT BCD...");
    std::string isoRoot  = FindSourceIsoRoot(opts.sourcePath);
    std::string bootmgfw = workDir + "/bootmgfw.efi";
    std::string bcdFile  = workDir + "/BCD";

    // 1. Locate bootmgfw.efi (inside WIM first, else ISO fallback for slim WinPEs like Xemom1)
    bool hasBootmgfw = (RunSh("ntfscat '" + osImg + "' /Windows/Boot/EFI/bootmgfw.efi > '" + bootmgfw + "' 2>/dev/null", onLog) == 0 &&
                        FileExists(bootmgfw));
    if (hasBootmgfw) { struct stat st; if (stat(bootmgfw.c_str(), &st) != 0 || st.st_size < 65536) hasBootmgfw = false; }
    if (!hasBootmgfw) {
        const char* efiCands[] = {
            "efi/boot/bootx64.efi", "EFI/Boot/bootx64.efi", "EFI/BOOT/BOOTX64.EFI",
            "efi/microsoft/boot/bootmgfw.efi", "EFI/Microsoft/Boot/bootmgfw.efi",
            "bootmgr.efi", "Bootmgr.efi"
        };
        for (const char* rel : efiCands) {
            std::string p = isoRoot + "/" + rel;
            if (FileExists(p)) {
                RunSh("cp '" + p + "' '" + bootmgfw + "'", onLog);
                hasBootmgfw = true;
                log("[OK] Using ISO UEFI boot manager fallback: " + p);
                break;
            }
        }
    }
    if (!hasBootmgfw) {
        res.summary = "Could not locate bootmgfw.efi/bootx64.efi inside WIM or ISO root";
        return res;
    }

    // 2. Locate BCD-Template (inside WIM -> ISO fallback -> or synthesize fresh regf hive in pure C++!)
    bool hasBcd = (RunSh("ntfscat '" + osImg + "' /Windows/System32/config/BCD-Template > '" + bcdFile + "' 2>/dev/null", onLog) == 0 &&
                   FileExists(bcdFile));
    if (hasBcd) { struct stat st; if (stat(bcdFile.c_str(), &st) != 0 || st.st_size < 4096) hasBcd = false; }
    if (!hasBcd) {
        const char* bcdCands[] = {
            "efi/microsoft/boot/BCD", "efi/microsoft/boot/bcd",
            "EFI/Microsoft/Boot/BCD", "EFI/Microsoft/Boot/bcd",
            "W8PE/Bcd", "W8PE/BCD", "boot/BCD", "boot/bcd", "Boot/BCD"
        };
        for (const char* rel : bcdCands) {
            std::string p = isoRoot + "/" + rel;
            if (FileExists(p)) {
                RunSh("cp '" + p + "' '" + bcdFile + "'", onLog);
                hasBcd = true;
                log("[OK] Using ISO BCD template fallback: " + p);
                break;
            }
        }
    }
    if (!hasBcd) {
        unlink(bcdFile.c_str()); // PopulateFlatBootBcdStore will synthesize a clean regf BCD hive from scratch!
        log("[INFO] No BCD-Template found; synthesizing fresh BCD regf hive natively in C++");
    }

    // 3. Detect actual winload.efi path (\Windows\System32\winload.efi vs \Windows\System32\Boot\winload.efi)
    std::string winloadPath = "\\Windows\\System32\\winload.efi";
    if (RunSh("ntfscat '" + osImg + "' /Windows/System32/winload.efi >/dev/null 2>&1", onLog) != 0 &&
        RunSh("ntfscat '" + osImg + "' /Windows/System32/Boot/winload.efi >/dev/null 2>&1", onLog) == 0) {
        winloadPath = "\\Windows\\System32\\Boot\\winload.efi";
        log("[OK] Detected OS loader at " + winloadPath);
    }

    const std::string diskGuid = "11223344-5566-7788-99aa-bbccddeeff01";
    const std::string espGuid  = "22334455-6677-8899-aabb-ccddeeff0001";
    const std::string osGuid   = "33445566-7788-99aa-bbcc-ddeeff000002";

    bootutil::FlatBootBcdConfig bcdCfg;
    bcdCfg.bcdFilePath        = bcdFile;
    bcdCfg.espLocator         = { true, true, diskGuid, espGuid, 0, 0 };
    bcdCfg.osLocator          = { true, true, diskGuid, osGuid,  0, 0 };
    bcdCfg.isUefi             = true;
    bcdCfg.winloadPath        = winloadPath;
    bcdCfg.description        = (prof.distro != WinPeDistro::GenericAdk ? prof.distroLabel : prof.osLabel) + " (Persistent Disk)";
    bcdCfg.winpeMode          = (opts.persistMode == BootPersistenceMode::MiniNTAtomicCommit);
    bcdCfg.detectHal          = true;
    bcdCfg.noIntegrityChecks  = true;
    bcdCfg.testSigning        = true;
    bcdCfg.timeoutSec         = 0;
    if (!bootutil::PopulateFlatBootBcdStore(bcdCfg, onLog)) {
        res.summary = "Failed to populate native Flat-Boot BCD store";
        return res;
    }

    // 4. Build FAT32 ESP image natively in pure C++ (zero mkfs.vfat / mmd / mcopy / truncate!)
    prog(88, "Building FAT32 ESP & assembling GPT disk natively in C++...");
    const uint64_t espSectors = (uint64_t)espMb * 2048ULL;
    const uint64_t osSectors  = (uint64_t)osMb  * 2048ULL;
    const uint64_t espStart   = 2048ULL;
    const uint64_t espEnd     = espStart + espSectors - 1ULL;
    const uint64_t osStart    = espEnd + 1ULL;
    const uint64_t osEnd      = osStart + osSectors - 1ULL;
    const uint64_t totalSectors = osEnd + 2048ULL;

    {
        bootutil::Fat32Volume espFat;
        if (!espFat.FormatImageFile(espImg, espSectors, "ESP")) {
            res.summary = "Pure C++ FAT32 ESP formatter failed";
            return res;
        }
        const char* bootEfiPath = (prof.archCode == 0) ? "/EFI/Boot/bootia32.efi" : "/EFI/Boot/bootx64.efi";
        if (!espFat.MkdirP("/EFI/Boot") ||
            !espFat.MkdirP("/EFI/Microsoft/Boot") ||
            !espFat.CopyHostFile(bootmgfw, bootEfiPath) ||
            !espFat.CopyHostFile(bootmgfw, "/EFI/Microsoft/Boot/bootmgfw.efi") ||
            !espFat.CopyHostFile(bcdFile,  "/EFI/Microsoft/Boot/BCD")) {
            res.summary = "Pure C++ FAT32 ESP file injection failed";
            return res;
        }
        espFat.Close();
        log("[OK] Pure C++ Fat32Volume formatted ESP (" + std::to_string(espMb) + " MB) and wrote bootmgfw.efi + " + std::string(bootEfiPath) + " + BCD");
    }

    // 5. Write Protective MBR + Primary/Backup GPT + partition images natively in pure C++ (zero sgdisk / dd!)
    std::vector<bootutil::GptPartSpec> parts = {
        { bootutil::kGuidTypeEfiSystem, espGuid, espStart, espEnd, 0, "ESP" },
        { bootutil::kGuidTypeBasicData, osGuid,  osStart,  osEnd,  0, "WinPEDisk" }
    };
    if (!bootutil::CreateRawDiskFile(opts.targetPath, totalSectors * 512ULL) ||
        !bootutil::WriteGptToFile(opts.targetPath, totalSectors, diskGuid, parts) ||
        !bootutil::CopyImageIntoDiskAtLba(espImg, opts.targetPath, espStart) ||
        !bootutil::CopyImageIntoDiskAtLba(osImg,  opts.targetPath, osStart)) {
        res.summary = "Pure C++ GPT disk assembly failed";
        return res;
    }
    log("[OK] Pure C++ WriteGptToFile assembled GPT disk image (" + std::to_string(totalSectors / 2048ULL) + " MB, CRC32 verified)");
    RunSh("rm -rf '" + workDir + "'", onLog);

    res.success = true;
    res.summary = "Built bootable GPT persistent " + prof.osLabel + " (" + prof.distroLabel + ") disk image: " + opts.targetPath;
    prog(100, "Complete!");
    return res;
}

} // namespace winpe

static int RunNativeBootUtilSelfTests() {
    const std::string tmpDir = "/tmp/wpp_selftest_bootutils";
    if (system(("rm -rf '" + tmpDir + "' && mkdir -p '" + tmpDir + "'").c_str()) != 0) return 1;

    // 1. GPT + Protective MBR + CRC32 round-trip
    std::string gptImg = tmpDir + "/test_gpt.img";
    std::vector<winpe::bootutil::GptPartSpec> parts = {
        { winpe::bootutil::kGuidTypeEfiSystem, "22334455-6677-8899-aabb-ccddeeff0001", 2048, 206847, 0, "ESP" },
        { winpe::bootutil::kGuidTypeBasicData, "33445566-7788-99aa-bbcc-ddeeff000002", 206848, 260000, 0, "WinPEDisk" }
    };
    if (!winpe::bootutil::WriteGptToFile(gptImg, 262144, "11223344-5566-7788-99aa-bbccddeeff01", parts)) {
        fprintf(stderr, "[FAIL] WriteGptToFile failed\n"); return 1;
    }
    auto layout = winpe::bootutil::ReadDiskLayoutFromFile(gptImg);
    if (!layout.valid || !layout.isGpt || layout.partitions.size() != 2 ||
        layout.diskGuid != "11223344-5566-7788-99aa-bbccddeeff01" ||
        layout.partitions[0].name != "ESP" || layout.partitions[1].name != "WinPEDisk") {
        fprintf(stderr, "[FAIL] ReadDiskLayoutFromFile GPT verification failed\n"); return 1;
    }
    printf("[PASS] Pure C++ GPT + Protective MBR + CRC32 round-trip verified\n");

    // 2. MBR + NT60 bootsect round-trip
    std::string mbrImg = tmpDir + "/test_mbr.img";
    std::vector<winpe::bootutil::MbrPartSpec> mparts = { { 0x80, 0x07, 2048, 200000 } };
    if (!winpe::bootutil::WriteMbrToFile(mbrImg, 262144, 0x12345678u, mparts)) {
        fprintf(stderr, "[FAIL] WriteMbrToFile failed\n"); return 1;
    }
    std::string bsLog;
    if (!winpe::bootutil::ApplyBootsectNt60(mbrImg, true, bsLog)) {
        fprintf(stderr, "[FAIL] ApplyBootsectNt60 failed: %s\n", bsLog.c_str()); return 1;
    }
    auto mlay = winpe::bootutil::ReadDiskLayoutFromFile(mbrImg);
    if (!mlay.valid || mlay.isGpt || mlay.mbrSignature != 0x12345678u || mlay.partitions.size() != 1 || !mlay.partitions[0].isActive) {
        fprintf(stderr, "[FAIL] MBR + bootsect layout check failed\n"); return 1;
    }
    printf("[PASS] Pure C++ MBR + NT60 bootsect round-trip verified\n");

    // 3. Pure C++ FAT32 formatter + VFAT Long File Names write/read round-trip
    std::string fatImg = tmpDir + "/test_esp.fat32";
    winpe::bootutil::Fat32Volume fat;
    if (!fat.FormatImageFile(fatImg, 80000, "ESP")) {
        fprintf(stderr, "[FAIL] Fat32Volume::FormatImageFile failed\n"); return 1;
    }
    const std::string payload = "MZ_TEST_UEFI_BOOTMGFW_PAYLOAD_0123456789_LONG_FILENAME_OK";
    if (!fat.MkdirP("/EFI/Microsoft/Boot") || !fat.MkdirP("/EFI/Boot") ||
        !fat.WriteFile("/EFI/Microsoft/Boot/bootmgfw.efi", (const uint8_t*)payload.data(), payload.size()) ||
        !fat.WriteFile("/EFI/Boot/bootx64.efi", (const uint8_t*)payload.data(), payload.size())) {
        fprintf(stderr, "[FAIL] Fat32Volume write failed\n"); return 1;
    }
    fat.Close();
    winpe::bootutil::Fat32Volume fatR;
    std::vector<uint8_t> readBack;
    if (!fatR.OpenExisting(fatImg) || !fatR.ReadFile("/EFI/Microsoft/Boot/bootmgfw.efi", readBack) ||
        std::string(readBack.begin(), readBack.end()) != payload) {
        fprintf(stderr, "[FAIL] Fat32Volume LFN read-back mismatch\n"); return 1;
    }
    fatR.Close();
    printf("[PASS] Pure C++ FAT32 + VFAT LFN (/EFI/Microsoft/Boot/bootmgfw.efi) verified\n");

    // 4. Pure C++ regf BCD synthesis + PopulateFlatBootBcdStore + RunNativeBcdEdit round-trip
    std::string bcdPath = tmpDir + "/BCD";
    winpe::bootutil::FlatBootBcdConfig bcfg;
    bcfg.bcdFilePath = bcdPath;
    bcfg.espLocator  = { true, true, "11223344-5566-7788-99aa-bbccddeeff01", "22334455-6677-8899-aabb-ccddeeff0001", 0, 0 };
    bcfg.osLocator   = { true, true, "11223344-5566-7788-99aa-bbccddeeff01", "33445566-7788-99aa-bbcc-ddeeff000002", 0, 0 };
    bcfg.description = "SelfTest Persistent WinPE";
    if (!winpe::bootutil::PopulateFlatBootBcdStore(bcfg, nullptr)) {
        fprintf(stderr, "[FAIL] PopulateFlatBootBcdStore on synthesized regf failed\n"); return 1;
    }
    std::string enumOut;
    if (winpe::bootutil::RunNativeBcdEdit({ "/store", bcdPath, "/set", "{default}", "timeout", "5" }, nullptr) != 0 ||
        winpe::bootutil::RunNativeBcdEdit({ "/store", bcdPath, "/enum", "all" }, [&](const std::string& s) { enumOut += s; }) != 0 ||
        enumOut.find("SelfTest Persistent WinPE") == std::string::npos ||
        enumOut.find("winpe") == std::string::npos) {
        fprintf(stderr, "[FAIL] RunNativeBcdEdit verification failed\n"); return 1;
    }
    printf("[PASS] Pure C++ regf BCD synthesis + bcdboot/bcdedit round-trip verified\n");

    // 4b. EasyBCD / BOOTICE BCD Studio round-trip (VHDX, WIM RAMDisk, Move Up/Down, Clone, Backup/Restore, Remove)
    {
        std::string bakPath = tmpDir + "/BCD.bak";
        std::string bErr;
        if (!winpe::bootutil::BackupBcdStoreFile(bcdPath, bakPath, bErr)) {
            fprintf(stderr, "[FAIL] BackupBcdStoreFile failed: %s\n", bErr.c_str()); return 1;
        }
        winpe::bootutil::BcdStore eb;
        if (!eb.Open(bcdPath, true)) { fprintf(stderr, "[FAIL] Open BCD for EasyBCD test failed\n"); return 1; }
        winpe::bootutil::BcdPartitionLocator hostLoc{ true, true, "11223344-5566-7788-99aa-bbccddeeff01", "33445566-7788-99aa-bbcc-ddeeff000002", 0, 0 };
        std::string gVhd = eb.AddVhdBootEntry("Windows 11 VHDX", hostLoc, "E:\\Win11.vhdx", true, false);
        std::string gWim = eb.AddWimRamdiskBootEntry("HBCD RAMDisk", hostLoc, "E:\\sources\\boot.wim", "\\Boot\\boot.sdi", true, false);
        std::string gCln = eb.CloneEntry(gVhd, "Windows 11 VHDX Safe");
        bool moved = eb.MoveEntryInDisplayOrder(gWim, -1);
        eb.SetElementInt64(gCln, "250000c2", 0u); // Legacy F8
        eb.SetElementInt64(gCln, "25000080", 0u); // SafeBoot Minimal
        bool saved = eb.CommitAndClose();
        if (gVhd.empty() || gWim.empty() || gCln.empty() || !moved || !saved) {
            fprintf(stderr, "[FAIL] EasyBCD/BOOTICE BCD write failed\n"); return 1;
        }

        winpe::bootutil::BcdStore ebR;
        if (!ebR.Open(bcdPath, false)) { fprintf(stderr, "[FAIL] Reopen BCD failed\n"); return 1; }
        auto entries = ebR.ListBootEntries();
        ebR.Close();
        if (entries.size() != 4 || entries[1].guid != gWim || entries[1].entryKind != "WIM RAMDisk" ||
            entries[2].guid != gVhd || entries[2].entryKind != "VHDX" ||
            !entries[3].legacyMenu || !entries[3].safeBoot) {
            fprintf(stderr, "[FAIL] EasyBCD/BOOTICE ListBootEntries verification mismatch (count=%zu)\n", entries.size());
            return 1;
        }
        // Verify RemoveEntryFromBootMenu + RestoreBcdStoreFile
        if (winpe::bootutil::RunNativeBcdEdit({ "/store", bcdPath, "/remove", gCln }, nullptr) != 0) {
            fprintf(stderr, "[FAIL] /remove failed\n"); return 1;
        }
        if (!winpe::bootutil::RestoreBcdStoreFile(bakPath, bcdPath, bErr)) {
            fprintf(stderr, "[FAIL] RestoreBcdStoreFile failed: %s\n", bErr.c_str()); return 1;
        }
        printf("[PASS] EasyBCD & BOOTICE BCD Studio verified (VHDX, WIM RAMDisk, MoveUp, Clone, LegacyF8/SafeBoot, Remove, Backup/Restore)\n");
    }

    // 5. Pure C++ diskpart script engine test
    std::string dpImg = tmpDir + "/test_dp.img";
    std::vector<std::string> dpScript = {
        "create vdisk file=\"" + dpImg + "\" maximum=64",
        "convert gpt",
        "create partition efi size=40",
        "format quick fs=fat32 label=\"ESP\"",
        "create partition primary"
    };
    if (winpe::bootutil::RunNativeDiskpart(dpScript, nullptr) != 0) {
        fprintf(stderr, "[FAIL] RunNativeDiskpart script failed\n"); return 1;
    }
    auto dpLay = winpe::bootutil::ReadDiskLayoutFromFile(dpImg);
    if (!dpLay.valid || !dpLay.isGpt || dpLay.partitions.size() != 2) {
        fprintf(stderr, "[FAIL] RunNativeDiskpart GPT output invalid\n"); return 1;
    }
    printf("[PASS] Pure C++ diskpart script engine verified (GPT + FAT32 ESP)\n");

    if (system(("rm -rf '" + tmpDir + "'").c_str()) != 0) {}
    return 0;
}

int main(int argc, char** argv) {
    if (argc < 2) {
        printf("BootDeck (Linux CLI) v%s — WinPE 7-11 + EasyBCD/BOOTICE + Native C++ Boot/Disk Utils\n"
               "Usage:\n"
               "  %s --version\n"
               "  %s --self-test\n"
               "  %s --inspect <boot.wim>\n"
               "  %s --detect <boot.wim_or_dir>\n"
               "  %s --patch-dir <extracted_winpe_dir>\n"
               "  %s --audit <extracted_winpe_dir>\n"
               "  %s --build-disk <boot.wim> <out_disk.img> [size_mb]\n"
               "Native C++ Boot & Disk Utilities (EasyBCD / BOOTICE / bcdboot / diskpart / bootsect):\n"
               "  %s --bcdedit [/createstore <bcd> | /store <bcd> /enum|/set|/deletevalue|/addwin|/addvhd|/addwim|/moveup|/movedown|/clone|/remove|/backup|/restore|/default|/timeout]\n"
               "  %s --bcdboot <bcd_out> <disk_guid> <esp_guid> <os_guid> [UEFI|BIOS] [desc]\n"
               "  %s --diskpart [/s <script.txt> | -c \"cmd1;cmd2;...\"]\n"
               "  %s --bootsect [/nt60] <disk_or_vol_img> [/mbr]\n"
               "  %s --mkfat32 <out_esp.img> <size_mb> [label]\n",
               WPP_VERSION_STR, argv[0], argv[0], argv[0], argv[0], argv[0], argv[0],
               argv[0], argv[0], argv[0], argv[0], argv[0], argv[0]);
        return 0;
    }
    std::string cmd = argv[1];
    if (cmd == "--version") {
        printf("BootDeck %s (Linux CLI, WinPE 7-11, EasyBCD/BOOTICE, Native C++ Boot/Disk Utils)\n", WPP_VERSION_STR);
        return 0;
    }
    if (cmd == "--self-test") {
        if (kEmbeddedPersistSvcSize < 1024 || kEmbeddedPersistSvcData[0] != 'M' || kEmbeddedPersistSvcData[1] != 'Z') {
            fprintf(stderr, "[FAIL] Embedded WinPEPersistSvc-x64.exe invalid\n");
            return 1;
        }
        if (kEmbeddedPersistSvc32Size < 1024 || kEmbeddedPersistSvc32Data[0] != 'M' || kEmbeddedPersistSvc32Data[1] != 'Z') {
            fprintf(stderr, "[FAIL] Embedded WinPEPersistSvc-x86.exe invalid\n");
            return 1;
        }
        printf("[PASS] Embedded WinPEPersistSvc payloads: x64=%zu B, x86=%zu B\n",
               kEmbeddedPersistSvcSize, kEmbeddedPersistSvc32Size);

        if (winpe::ClassifyWinPeGeneration(6, 1, 7601) != winpe::WinPeGeneration::Win7_PE3 ||
            winpe::ClassifyWinPeGeneration(6, 2, 9200) != winpe::WinPeGeneration::Win8_PE4 ||
            winpe::ClassifyWinPeGeneration(6, 3, 9600) != winpe::WinPeGeneration::Win81_PE5 ||
            winpe::ClassifyWinPeGeneration(10, 0, 19041) != winpe::WinPeGeneration::Win10_PE10 ||
            winpe::ClassifyWinPeGeneration(10, 0, 22000) != winpe::WinPeGeneration::Win11_PE11) {
            fprintf(stderr, "[FAIL] WinPE 7-11 generation classification failed\n");
            return 1;
        }
        printf("[PASS] WinPE 7 / 8 / 8.1 / 10 / 11 generation classifier verified\n");

        if (winpe::DetectDistroFromStrings("HBCD_PE_x64 boot.wim", winpe::WinPeGeneration::Win10_PE10) != winpe::WinPeDistro::HirensBootCdPe ||
            winpe::DetectDistroFromStrings("SSTR/strelec10x64Eng.wim", winpe::WinPeGeneration::Win10_PE10) != winpe::WinPeDistro::SergeiStrelec ||
            winpe::DetectDistroFromStrings("11WPEx64 Xemom1", winpe::WinPeGeneration::Win11_PE11) != winpe::WinPeDistro::Xemom1WinPE11 ||
            winpe::DetectDistroFromStrings("Win10XPE", winpe::WinPeGeneration::Win10_PE10) != winpe::WinPeDistro::WinXpePhoenix ||
            winpe::DetectDistroFromStrings("Gandalf Win10PE", winpe::WinPeGeneration::Win10_PE10) != winpe::WinPeDistro::GandalfWinPe ||
            winpe::DetectDistroFromStrings("MediCat PE", winpe::WinPeGeneration::Win10_PE10) != winpe::WinPeDistro::MediCatBobOmb ||
            winpe::DetectDistroFromStrings("Win7PE_SE", winpe::WinPeGeneration::Win7_PE3) != winpe::WinPeDistro::Win78PeSe) {
            fprintf(stderr, "[FAIL] Custom WinPE distro detector failed\n");
            return 1;
        }
        printf("[PASS] Distro detectors verified (HBCD_PE, Strelec, Xemom1, XPE, Gandalf, MediCat, Win7PE SE)\n");

        std::string why = winpe::BuildSmallSizeExplanation(nullptr, nullptr);
        if (why.find("255.2 MB") == std::string::npos || why.find("HBCD_PE") == std::string::npos) return 1;
        printf("[PASS] Size & compatibility analyzer (%zu bytes)\n", why.size());

        if (RunNativeBootUtilSelfTests() != 0) return 1;
        {
            winpe::WimImageEntry peImg; peImg.installType = "WindowsPE"; peImg.name = "HBCD_PE"; peImg.archCode = 9;
            winpe::WimImageEntry winImg; winImg.installType = "Client"; winImg.editionId = "Professional"; winImg.name = "Windows 11 Pro"; winImg.archCode = 9;
            if (winpe::easy::ClassifyWimImageKind(peImg, "sources/boot.wim") != winpe::easy::InstallKind::WinPE ||
                winpe::easy::ClassifyWimImageKind(winImg, "sources/install.wim") != winpe::easy::InstallKind::RegularWindows) {
                fprintf(stderr, "[FAIL] Easy Setup WinPE vs Regular Windows classifier failed\n");
                return 1;
            }
            printf("[PASS] Easy Setup ISO/WIM classifier verified (WinPE vs Regular Windows)\n");
        }
        printf("ALL SELF-TESTS PASSED.\n");
        return 0;
    }
    if (cmd == "--inspect-iso" && argc >= 3) {
        auto sa = winpe::easy::AnalyzeInstallSource(argv[2]);
        if (!sa.valid) {
            fprintf(stderr, "[FAIL] %s\n", sa.error.c_str());
            return 1;
        }
        printf("=== BootDeck Easy Setup Source Analysis (%s, %zu image(s)) ===\n", sa.fsType.c_str(), sa.images.size());
        for (size_t k = 0; k < sa.images.size(); ++k) {
            printf("  %s [%zu] %s\n", ((int)k == sa.recommendedIdx ? "*" : " "), k, sa.images[k].displayLabel.c_str());
        }
        return 0;
    }
    if (cmd == "--bcdedit") {
        std::vector<std::string> sub;
        for (int i = 2; i < argc; ++i) sub.push_back(argv[i]);
        return winpe::bootutil::RunNativeBcdEdit(sub, [](const std::string& l) { printf("%s\n", l.c_str()); });
    }
    if (cmd == "--bcdboot" && argc >= 6) {
        winpe::bootutil::FlatBootBcdConfig cfg;
        cfg.bcdFilePath = argv[2];
        cfg.espLocator  = { true, true, argv[3], argv[4], 0, 0 };
        cfg.osLocator   = { true, true, argv[3], argv[5], 0, 0 };
        if (argc >= 7 && winpe::ToLowerAscii(argv[6]) == "bios") {
            cfg.isUefi = false;
            cfg.winloadPath = "\\Windows\\System32\\winload.exe";
        }
        if (argc >= 8) cfg.description = argv[7];
        bool ok = winpe::bootutil::PopulateFlatBootBcdStore(cfg, [](const std::string& l) { printf("%s\n", l.c_str()); });
        return ok ? 0 : 1;
    }
    if (cmd == "--diskpart") {
        std::vector<std::string> lines;
        for (int i = 2; i < argc; ++i) {
            std::string a = argv[i];
            if ((a == "/s" || a == "-s") && i + 1 < argc) {
                FILE* sf = fopen(argv[++i], "r");
                if (!sf) { fprintf(stderr, "[ERR] Cannot open script: %s\n", argv[i]); return 1; }
                char buf[512];
                while (fgets(buf, sizeof(buf), sf)) lines.push_back(buf);
                fclose(sf);
            } else if ((a == "-c" || a == "/c") && i + 1 < argc) {
                std::string s = argv[++i], cur;
                for (char ch : s) {
                    if (ch == ';' || ch == '\n') { if (!cur.empty()) { lines.push_back(cur); cur.clear(); } }
                    else cur.push_back(ch);
                }
                if (!cur.empty()) lines.push_back(cur);
            }
        }
        return winpe::bootutil::RunNativeDiskpart(lines, [](const std::string& l) { printf("%s\n", l.c_str()); });
    }
    if (cmd == "--bootsect" && argc >= 3) {
        std::string target;
        bool mbr = false;
        for (int i = 2; i < argc; ++i) {
            std::string lo = winpe::ToLowerAscii(argv[i]);
            if (lo == "/mbr" || lo == "--mbr") mbr = true;
            else if (lo == "/nt60" || lo == "/nt52") continue;
            else target = argv[i];
        }
        std::string out;
        bool ok = winpe::bootutil::ApplyBootsectNt60(target, mbr, out);
        printf("%s\n", out.c_str());
        return ok ? 0 : 1;
    }
    if (cmd == "--mkfat32" && argc >= 4) {
        std::string outImg = argv[2];
        uint64_t mb = (uint64_t)std::max(34, atoi(argv[3]));
        std::string lab = (argc >= 5) ? argv[4] : "ESP";
        winpe::bootutil::Fat32Volume fat;
        bool ok = fat.FormatImageFile(outImg, mb * 2048ULL, lab);
        printf("%s\n", ok ? ("[OK] Formatted FAT32 image " + outImg + " (" + std::to_string(mb) + " MB, label=" + lab + ")").c_str()
                          : "[ERR] FAT32 format failed");
        return ok ? 0 : 1;
    }
    if (cmd == "--inspect" && argc >= 3) {
        auto info = winpe::ParseWimFile(argv[2]);
        auto prof = winpe::InspectWinPeTargetOrSource(argv[2], 1);
        printf("%s\n", winpe::BuildSmallSizeExplanation(info.valid ? &info : nullptr, &prof).c_str());
        return info.valid ? 0 : 1;
    }
    if (cmd == "--detect" && argc >= 3) {
        auto prof = winpe::InspectWinPeTargetOrSource(argv[2], 1);
        printf("OS Generation : %s\n", prof.osLabel.c_str());
        printf("Architecture  : %s\n", prof.archLabel.c_str());
        printf("Distro Profile: %s\n", prof.distroLabel.c_str());
        printf("CompactOS OK  : %s\n", prof.supportsCompactOs ? "Yes (Win10/11)" : "No (Win7/8/8.1)");
        printf("UEFI Supported: %s\n", prof.supportsUefi ? "Yes" : "No (Legacy BIOS)");
        printf("Persist Daemon: %s\n", prof.archCode == 0 ? "WinPEPersistSvc-x86.exe" : "WinPEPersistSvc-x64.exe");
        if (!prof.companionItems.empty()) {
            printf("ISO Companions:");
            for (const auto& c : prof.companionItems) printf(" %s", c.c_str());
            printf("\n");
        }
        return 0;
    }
    if (cmd == "--audit" && argc >= 3) {
        auto items = winpe::AuditInstalledTarget(argv[2], false);
        int fail = 0;
        for (const auto& it : items) {
            printf("[%s] %s - %s\n", it.passed ? "PASS" : "FAIL", it.name.c_str(), it.detail.c_str());
            if (!it.passed) fail++;
        }
        return fail == 0 ? 0 : 1;
    }
    if (cmd == "--patch-dir" && argc >= 3) {
        winpe::PatchOptions o;
        o.targetMode = winpe::InstallTargetMode::PatchExistingDir;
        o.targetPath = argv[2];
        auto r = winpe::ExecuteInstallAndPatch(o, [](const std::string& l) { printf("%s\n", l.c_str()); }, nullptr);
        printf("%s\n", r.summary.c_str());
        return r.success ? 0 : 1;
    }
    if (cmd == "--build-disk" && argc >= 4) {
        winpe::PatchOptions o;
        o.targetMode = winpe::InstallTargetMode::CreateBootVhd;
        o.sourcePath = argv[2];
        o.targetPath = argv[3];
        if (argc >= 5) o.vhdSizeMb = atoi(argv[4]);
        auto r = winpe::ExecuteInstallAndPatch(o, [](const std::string& l) { printf("%s\n", l.c_str()); }, nullptr);
        printf("%s\n", r.summary.c_str());
        return r.success ? 0 : 1;
    }
    fprintf(stderr, "Unknown arguments. Run without args for usage.\n");
    return 1;
}
#endif // !_WIN32
