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

static bool PatchHiveDword(const std::string& hivePath, const std::string& keyPath,
                           const std::string& valName, uint32_t d) {
    return PatchHiveValue(hivePath, keyPath, valName, hive_t_REG_DWORD, (const uint8_t*)&d, 4);
}

static bool PatchHiveSz(const std::string& hivePath, const std::string& keyPath,
                        const std::string& valName, const std::string& s) {
    std::vector<uint8_t> u16((s.size() + 1) * 2, 0);
    for (size_t i = 0; i < s.size(); i++) u16[i * 2] = (uint8_t)s[i];
    return PatchHiveValue(hivePath, keyPath, valName, hive_t_REG_SZ, u16.data(), u16.size());
}

static bool PatchHiveMultiSz(const std::string& hivePath, const std::string& keyPath,
                             const std::string& valName, const std::string& s) {
    std::vector<uint8_t> u16((s.size() + 2) * 2, 0);
    for (size_t i = 0; i < s.size(); i++) u16[i * 2] = (uint8_t)s[i];
    return PatchHiveValue(hivePath, keyPath, valName, hive_t_REG_MULTI_SZ, u16.data(), u16.size());
}

static bool ParseUuidLe(const char* hexGuid, uint8_t out[16]) {
    unsigned int d1, d2, d3, b[8];
    if (sscanf(hexGuid, "%8x-%4x-%4x-%2x%2x-%2x%2x%2x%2x%2x%2x",
               &d1, &d2, &d3, &b[0], &b[1], &b[2], &b[3], &b[4], &b[5], &b[6], &b[7]) != 11)
        return false;
    memcpy(out + 0, &d1, 4);
    uint16_t w2 = (uint16_t)d2, w3 = (uint16_t)d3;
    memcpy(out + 4, &w2, 2);
    memcpy(out + 6, &w3, 2);
    for (int i = 0; i < 8; i++) out[8 + i] = (uint8_t)b[i];
    return true;
}

static std::vector<uint8_t> BuildGptBcdDevice(const char* diskGuid, const char* partGuid) {
    std::vector<uint8_t> buf(88, 0);
    uint32_t type = 6;
    uint64_t sz = 0x48;
    memcpy(buf.data() + 16, &type, 4);
    memcpy(buf.data() + 24, &sz, 8);
    ParseUuidLe(partGuid, buf.data() + 32);
    ParseUuidLe(diskGuid, buf.data() + 56);
    return buf;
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

std::vector<AuditCheckItem> AuditInstalledTarget(const std::string& targetRoot, bool /*checkBcd*/) {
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

    log("=== WinPE Disk Patcher Linux CLI v" WPP_VERSION_STR " (WinPE 7-11 / HBCD / Strelec / Xemom1) ===");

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

    // 2. Locate BCD-Template (inside WIM first, else ISO BCD fallback for slim WinPEs like Xemom1)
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
        res.summary = "Could not locate BCD-Template inside WIM or ISO root";
        return res;
    }

    // 3. Detect actual winload.efi path (\Windows\System32\winload.efi vs \Windows\System32\Boot\winload.efi)
    std::string winloadPath = "\\Windows\\System32\\winload.efi";
    if (RunSh("ntfscat '" + osImg + "' /Windows/System32/winload.efi >/dev/null 2>&1", onLog) != 0 &&
        RunSh("ntfscat '" + osImg + "' /Windows/System32/Boot/winload.efi >/dev/null 2>&1", onLog) == 0) {
        winloadPath = "\\Windows\\System32\\Boot\\winload.efi";
        log("[OK] Detected OS loader at " + winloadPath);
    }

    const char* diskGuid = "11223344-5566-7788-99aa-bbccddeeff01";
    const char* espGuid  = "22334455-6677-8899-aabb-ccddeeff0001";
    const char* osGuid   = "33445566-7788-99aa-bbcc-ddeeff000002";
    auto espBytes = BuildGptBcdDevice(diskGuid, espGuid);
    auto osBytes  = BuildGptBcdDevice(diskGuid, osGuid);
    uint8_t winpeByte = (opts.persistMode == BootPersistenceMode::MiniNTAtomicCommit) ? 1 : 0;
    uint8_t oneByte = 1;
    uint64_t zeroTimeout = 0;
    const std::string osLoaderGuid = "{7619dcc9-fafe-11d9-b411-000476eba25f}";
    const std::string bootMgrGuid  = "{9dea862c-5cdd-4e70-acc1-f32b344d4795}";
    std::string desc = (prof.distro != WinPeDistro::GenericAdk ? prof.distroLabel : prof.osLabel) + " (Persistent Disk)";

    std::string mgr = "Objects\\" + bootMgrGuid + "\\Elements";
    PatchHiveValue(bcdFile, mgr + "\\11000001", "Element", hive_t_REG_BINARY, espBytes.data(), espBytes.size());
    PatchHiveSz(bcdFile, mgr + "\\12000002", "Element", "\\EFI\\Microsoft\\Boot\\bootmgfw.efi");
    PatchHiveSz(bcdFile, mgr + "\\23000003", "Element", osLoaderGuid);
    PatchHiveMultiSz(bcdFile, mgr + "\\24000001", "Element", osLoaderGuid);
    PatchHiveValue(bcdFile, mgr + "\\25000004", "Element", hive_t_REG_BINARY, (const uint8_t*)&zeroTimeout, 8);

    std::string objRoot = "Objects\\" + osLoaderGuid;
    PatchHiveDword(bcdFile, objRoot + "\\Description", "Type", 0x10200003u);
    std::string obj = objRoot + "\\Elements";
    PatchHiveValue(bcdFile, obj + "\\11000001", "Element", hive_t_REG_BINARY, osBytes.data(), osBytes.size());
    PatchHiveValue(bcdFile, obj + "\\21000001", "Element", hive_t_REG_BINARY, osBytes.data(), osBytes.size());
    PatchHiveSz(bcdFile, obj + "\\12000002", "Element", winloadPath);
    PatchHiveSz(bcdFile, obj + "\\12000004", "Element", desc);
    PatchHiveMultiSz(bcdFile, obj + "\\14000006", "Element", "{6efb52bf-1766-41db-a6b3-0ee5eff72bd7}");
    PatchHiveSz(bcdFile, obj + "\\22000002", "Element", "\\Windows");
    PatchHiveValue(bcdFile, obj + "\\16000048", "Element", hive_t_REG_BINARY, &oneByte, 1);
    PatchHiveValue(bcdFile, obj + "\\16000049", "Element", hive_t_REG_BINARY, &oneByte, 1);
    PatchHiveValue(bcdFile, obj + "\\26000010", "Element", hive_t_REG_BINARY, &oneByte, 1);
    PatchHiveValue(bcdFile, obj + "\\26000022", "Element", hive_t_REG_BINARY, &winpeByte, 1);

    prog(88, "Building FAT32 ESP & assembling GPT disk image...");
    RunSh("truncate -s " + std::to_string(espMb) + "M '" + espImg + "' && mkfs.vfat -F 32 -n ESP '" + espImg + "' >/dev/null", onLog);
    RunSh("mmd -i '" + espImg + "' ::/EFI ::/EFI/Boot ::/EFI/Microsoft ::/EFI/Microsoft/Boot", onLog);
    const char* bootEfiName = (prof.archCode == 0) ? "::/EFI/Boot/bootia32.efi" : "::/EFI/Boot/bootx64.efi";
    RunSh(std::string("mcopy -i '") + espImg + "' '" + bootmgfw + "' " + bootEfiName, onLog);
    RunSh("mcopy -i '" + espImg + "' '" + bootmgfw + "' ::/EFI/Microsoft/Boot/bootmgfw.efi", onLog);
    RunSh("mcopy -i '" + espImg + "' '" + bcdFile + "' ::/EFI/Microsoft/Boot/BCD", onLog);

    int totalMb = 1 + espMb + osMb + 2;
    long espStart = 2048;
    long espEnd   = espStart + (long)espMb * 2048 - 1;
    long osStart  = espEnd + 1;
    long osEnd    = osStart + (long)osMb * 2048 - 1;

    RunSh("truncate -s " + std::to_string(totalMb) + "M '" + opts.targetPath + "'", onLog);
    RunSh("sgdisk -Z '" + opts.targetPath + "' >/dev/null", onLog);
    RunSh("sgdisk -U '" + std::string(diskGuid) + "' '" + opts.targetPath + "' >/dev/null", onLog);
    RunSh("sgdisk -n 1:" + std::to_string(espStart) + ":" + std::to_string(espEnd) +
          " -t 1:EF00 -u 1:'" + std::string(espGuid) + "' -c 1:ESP '" + opts.targetPath + "' >/dev/null", onLog);
    RunSh("sgdisk -n 2:" + std::to_string(osStart) + ":" + std::to_string(osEnd) +
          " -t 2:0700 -u 2:'" + std::string(osGuid) + "' -c 2:WinPEDisk '" + opts.targetPath + "' >/dev/null", onLog);
    RunSh("dd if='" + espImg + "' of='" + opts.targetPath + "' bs=512 seek=" + std::to_string(espStart) + " conv=notrunc status=none", onLog);
    RunSh("dd if='" + osImg + "' of='" + opts.targetPath + "' bs=512 seek=" + std::to_string(osStart) + " conv=notrunc status=none", onLog);
    RunSh("rm -rf '" + workDir + "'", onLog);

    res.success = true;
    res.summary = "Built bootable GPT persistent " + prof.osLabel + " (" + prof.distroLabel + ") disk image: " + opts.targetPath;
    prog(100, "Complete!");
    return res;
}

} // namespace winpe

int main(int argc, char** argv) {
    if (argc < 2) {
        printf("WinPE Disk Patcher (Linux CLI) v%s — WinPE 7-11 / HBCD_PE / Strelec / Xemom1 / XPE\n"
               "Usage:\n"
               "  %s --version\n"
               "  %s --self-test\n"
               "  %s --inspect <boot.wim>\n"
               "  %s --detect <boot.wim_or_dir>\n"
               "  %s --patch-dir <extracted_winpe_dir>\n"
               "  %s --audit <extracted_winpe_dir>\n"
               "  %s --build-disk <boot.wim> <out_disk.img> [size_mb]\n",
               WPP_VERSION_STR, argv[0], argv[0], argv[0], argv[0], argv[0], argv[0], argv[0]);
        return 0;
    }
    std::string cmd = argv[1];
    if (cmd == "--version") {
        printf("WinPE11DiskPatcher %s (Linux CLI, WinPE 7-11)\n", WPP_VERSION_STR);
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
        printf("ALL SELF-TESTS PASSED.\n");
        return 0;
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
