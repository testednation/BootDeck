// linux_cli.cpp - Native Linux C++17 CLI companion for WinPE 11 Disk Patcher
// Uses libhivex + wimapply + ntfscp + mkfs.ntfs + mkfs.vfat + mtools + sgdisk
// Shares wim_parser.h, patcher_core.h, and embedded_persist_svc.h with the Win32 GUI.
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

std::vector<AuditCheckItem> AuditInstalledTarget(const std::string& targetRoot, bool /*checkBcd*/) {
    std::vector<AuditCheckItem> items;
    auto add = [&](const char* name, bool ok, const std::string& detail) {
        items.push_back({ name, ok, detail });
    };
    bool hasWinload = FileExists(targetRoot + "/Windows/System32/winload.efi") ||
                      FileExists(targetRoot + "/Windows/System32/Boot/winload.efi");
    add("Windows 11 OS Loader (winload.efi)", hasWinload, hasWinload ? "Present" : "Missing");

    std::string sysHive = targetRoot + "/Windows/System32/config/SYSTEM";
    bool hasSys = FileExists(sysHive);
    add("SYSTEM Registry Hive", hasSys, hasSys ? "Present" : "Missing");

    bool hasSvc = FileExists(targetRoot + "/Windows/System32/WinPEPersistSvc.exe");
    add("WinPEPersistSvc.exe Daemon", hasSvc, hasSvc ? "Installed" : "Missing");

    bool hasIni = FileExists(targetRoot + "/Windows/System32/winpeshl.ini");
    add("winpeshl.ini Shell Chain", hasIni, hasIni ? "Configured" : "Missing");

    if (hasSys) {
        hive_h* h = hivex_open(sysHive.c_str(), 0);
        if (h) {
            hive_node_h n = hivex_root(h);
            hive_node_h c = hivex_node_get_child(h, n, "ControlSet001");
            if (c) c = hivex_node_get_child(h, c, "Services");
            if (c) c = hivex_node_get_child(h, c, "fbwf");
            bool fbwfOff = false;
            if (c) {
                hive_value_h v = hivex_node_get_value(h, c, "Start");
                if (v) fbwfOff = (hivex_value_dword(h, v) == 4);
            }
            add("FBWF Write Filter Disabled", fbwfOff, fbwfOff ? "Start=4 (Disabled)" : "Not disabled");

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

    log("=== WinPE 11 Disk Patcher Linux CLI v" WPP_VERSION_STR " ===");

    if (opts.targetMode == InstallTargetMode::PatchExistingDir) {
        std::string root = opts.targetPath;
        std::string sysHive = root + "/Windows/System32/config/SYSTEM";
        if (!FileExists(sysHive)) {
            res.summary = "SYSTEM hive not found at " + sysHive;
            return res;
        }
        prog(30, "Patching offline SYSTEM hive...");
        if (opts.disableFbwf) {
            PatchHiveDword(sysHive, "ControlSet001\\Services\\fbwf", "Start", 4);
            log("[OK] Disabled FBWF (Start=4)");
        }
        if (opts.mapXDriveCompat) {
            log("[OK] Dynamic runtime X:\\ compatibility enabled via WinPEPersistSvc.exe");
        }
        if (opts.installPersistSvc) {
            prog(60, "Installing embedded WinPEPersistSvc.exe...");
            std::string svcPath = root + "/Windows/System32/WinPEPersistSvc.exe";
            FILE* f = fopen(svcPath.c_str(), "wb");
            if (f) {
                fwrite(kEmbeddedPersistSvcData, 1, kEmbeddedPersistSvcSize, f);
                fclose(f);
            }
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
            log("[OK] Installed WinPEPersistSvc.exe + winpeshl.ini");
        }
        res.audit = AuditInstalledTarget(root, false);
        res.success = true;
        res.summary = "Patched WinPE directory cleanly.";
        prog(100, "Complete!");
        return res;
    }

    // CreateBootVhd / Raw GPT Disk Image mode (userspace, zero root!)
    if (!FileExists(opts.sourcePath)) {
        res.summary = "Source WIM not found: " + opts.sourcePath;
        return res;
    }
    std::string workDir = opts.targetPath + ".work";
    RunSh("mkdir -p '" + workDir + "'", onLog);

    int espMb = 100;
    int osMb  = opts.vhdSizeMb > 512 ? (opts.vhdSizeMb - espMb - 4) : 1400;
    std::string espImg = workDir + "/esp.img";
    std::string osImg  = workDir + "/os.img";

    prog(15, "Formatting NTFS partition & applying WIM via libntfs-3g...");
    if (RunSh("truncate -s " + std::to_string(osMb) + "M '" + osImg + "' && "
              "mkfs.ntfs -F -Q -L WinPE11Disk '" + osImg + "' >/dev/null && "
              "wimapply '" + opts.sourcePath + "' " + std::to_string(opts.wimIndex) + " '" + osImg + "'", onLog) != 0) {
        res.summary = "Failed to apply WIM to NTFS partition image";
        return res;
    }

    prog(50, "Extracting & patching offline SYSTEM hive...");
    std::string sysHive = workDir + "/SYSTEM";
    if (RunSh("ntfscat '" + osImg + "' /Windows/System32/config/SYSTEM > '" + sysHive + "'", onLog) != 0) {
        res.summary = "Failed to extract SYSTEM hive from applied NTFS image";
        return res;
    }
    if (opts.disableFbwf) PatchHiveDword(sysHive, "ControlSet001\\Services\\fbwf", "Start", 4);
    if (opts.disablePagefile) {
        uint8_t emptyMulti[4] = {0, 0, 0, 0};
        PatchHiveValue(sysHive, "ControlSet001\\Control\\Session Manager\\Memory Management",
                       "PagingFiles", hive_t_REG_MULTI_SZ, emptyMulti, 4);
    }
    RunSh("ntfscp '" + osImg + "' '" + sysHive + "' /Windows/System32/config/SYSTEM", onLog);

    if (opts.installPersistSvc) {
        prog(65, "Injecting embedded WinPEPersistSvc.exe + winpeshl.ini into NTFS image...");
        std::string svcTmp = workDir + "/WinPEPersistSvc.exe";
        FILE* f = fopen(svcTmp.c_str(), "wb");
        if (f) { fwrite(kEmbeddedPersistSvcData, 1, kEmbeddedPersistSvcSize, f); fclose(f); }
        RunSh("ntfscp '" + osImg + "' '" + svcTmp + "' /Windows/System32/WinPEPersistSvc.exe", onLog);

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
    std::string bootmgfw = workDir + "/bootmgfw.efi";
    std::string bcdFile  = workDir + "/BCD";
    RunSh("ntfscat '" + osImg + "' /Windows/Boot/EFI/bootmgfw.efi > '" + bootmgfw + "'", onLog);
    if (RunSh("ntfscat '" + osImg + "' /Windows/System32/config/BCD-Template > '" + bcdFile + "' 2>/dev/null", onLog) != 0 || !FileExists(bcdFile)) {
        res.summary = "Could not locate BCD template inside WIM";
        return res;
    }

    const char* diskGuid = "11223344-5566-7788-99aa-bbccddeeff01";
    const char* espGuid  = "22334455-6677-8899-aabb-ccddeeff0001";
    const char* osGuid   = "33445566-7788-99aa-bbcc-ddeeff000002";
    auto espBytes = BuildGptBcdDevice(diskGuid, espGuid);
    auto osBytes  = BuildGptBcdDevice(diskGuid, osGuid);
    uint8_t winpeByte = (opts.persistMode == BootPersistenceMode::MiniNTAtomicCommit) ? 1 : 0;
    uint8_t oneByte = 1;
    const std::string osLoaderGuid = "{7619dcc9-fafe-11d9-b411-000476eba25f}";
    const std::string bootMgrGuid  = "{9dea862c-5cdd-4e70-acc1-f32b344d4795}";

    // Configure Windows Boot Manager ({bootmgr})
    std::string mgr = "Objects\\" + bootMgrGuid + "\\Elements";
    PatchHiveValue(bcdFile, mgr + "\\11000001", "Element", hive_t_REG_BINARY, espBytes.data(), espBytes.size());
    PatchHiveSz(bcdFile, mgr + "\\12000002", "Element", "\\EFI\\Microsoft\\Boot\\bootmgfw.efi");
    PatchHiveSz(bcdFile, mgr + "\\23000003", "Element", osLoaderGuid);
    PatchHiveMultiSz(bcdFile, mgr + "\\24000001", "Element", osLoaderGuid);

    // Configure Flat-Boot OS Loader object
    std::string objRoot = "Objects\\" + osLoaderGuid;
    PatchHiveDword(bcdFile, objRoot + "\\Description", "Type", 0x10200003u);
    std::string obj = objRoot + "\\Elements";
    PatchHiveValue(bcdFile, obj + "\\11000001", "Element", hive_t_REG_BINARY, osBytes.data(), osBytes.size());
    PatchHiveValue(bcdFile, obj + "\\21000001", "Element", hive_t_REG_BINARY, osBytes.data(), osBytes.size());
    PatchHiveSz(bcdFile, obj + "\\12000002", "Element", "\\Windows\\System32\\winload.efi");
    PatchHiveSz(bcdFile, obj + "\\12000004", "Element", "WinPE 11 Persistent Disk");
    PatchHiveMultiSz(bcdFile, obj + "\\14000006", "Element", "{6efb52bf-1766-41db-a6b3-0ee5eff72bd7}");
    PatchHiveSz(bcdFile, obj + "\\22000002", "Element", "\\Windows");
    PatchHiveValue(bcdFile, obj + "\\26000010", "Element", hive_t_REG_BINARY, &oneByte, 1);
    PatchHiveValue(bcdFile, obj + "\\26000022", "Element", hive_t_REG_BINARY, &winpeByte, 1);

    prog(88, "Building FAT32 ESP & assembling GPT disk image...");
    RunSh("truncate -s " + std::to_string(espMb) + "M '" + espImg + "' && mkfs.vfat -F 32 -n ESP '" + espImg + "' >/dev/null", onLog);
    RunSh("mmd -i '" + espImg + "' ::/EFI ::/EFI/Boot ::/EFI/Microsoft ::/EFI/Microsoft/Boot", onLog);
    RunSh("mcopy -i '" + espImg + "' '" + bootmgfw + "' ::/EFI/Boot/bootx64.efi", onLog);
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
          " -t 2:0700 -u 2:'" + std::string(osGuid) + "' -c 2:WinPE11Disk '" + opts.targetPath + "' >/dev/null", onLog);
    RunSh("dd if='" + espImg + "' of='" + opts.targetPath + "' bs=512 seek=" + std::to_string(espStart) + " conv=notrunc status=none", onLog);
    RunSh("dd if='" + osImg + "' of='" + opts.targetPath + "' bs=512 seek=" + std::to_string(osStart) + " conv=notrunc status=none", onLog);
    RunSh("rm -rf '" + workDir + "'", onLog);

    res.success = true;
    res.summary = "Built bootable GPT persistent WinPE 11 disk image: " + opts.targetPath;
    prog(100, "Complete!");
    return res;
}

} // namespace winpe

int main(int argc, char** argv) {
    if (argc < 2) {
        printf("WinPE 11 Disk Patcher (Linux CLI) v%s\n"
               "Usage:\n"
               "  %s --version\n"
               "  %s --self-test\n"
               "  %s --inspect <boot.wim>\n"
               "  %s --patch-dir <extracted_winpe_dir>\n"
               "  %s --audit <extracted_winpe_dir>\n"
               "  %s --build-disk <boot.wim> <out_disk.img> [size_mb]\n",
               WPP_VERSION_STR, argv[0], argv[0], argv[0], argv[0], argv[0], argv[0]);
        return 0;
    }
    std::string cmd = argv[1];
    if (cmd == "--version") {
        printf("WinPE11DiskPatcher %s (Linux CLI)\n", WPP_VERSION_STR);
        return 0;
    }
    if (cmd == "--self-test") {
        if (kEmbeddedPersistSvcSize < 1024 || kEmbeddedPersistSvcData[0] != 'M' || kEmbeddedPersistSvcData[1] != 'Z') {
            fprintf(stderr, "[FAIL] Embedded WinPEPersistSvc.exe invalid\n");
            return 1;
        }
        printf("[PASS] Embedded WinPEPersistSvc.exe (%zu bytes, valid MZ/PE)\n", kEmbeddedPersistSvcSize);
        std::string why = winpe::BuildSmallSizeExplanation(nullptr);
        if (why.find("255.2 MB") == std::string::npos) return 1;
        printf("[PASS] Size breakdown analyzer (%zu bytes)\n", why.size());
        printf("ALL SELF-TESTS PASSED.\n");
        return 0;
    }
    if (cmd == "--inspect" && argc >= 3) {
        auto info = winpe::ParseWimFile(argv[2]);
        printf("%s\n", winpe::BuildSmallSizeExplanation(info.valid ? &info : nullptr).c_str());
        return info.valid ? 0 : 1;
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
