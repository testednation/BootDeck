// patcher_core.h - Core types, WinPE 7-11 / Distro detector, WIM size analyzer, and Flat-Boot Disk Patcher API
#pragma once

#include <stdint.h>
#include <ctype.h>
#include <string>
#include <vector>
#include <functional>
#include "wim_parser.h"

#define WPP_VERSION_STR  "2.3.0"
#define WPP_VERSION_WSTR L"2.3.0"
#define WPP_APP_TITLE    L"BootDeck"

namespace winpe {

enum class InstallTargetMode {
    ApplyToPartition = 0, // Apply WIM/ESD to an existing NTFS drive letter & patch + BCD
    PatchExistingDir = 1, // Patch an already-applied WinPE partition/directory in-place
    CreateBootVhd    = 2, // Create a GPT bootable VHD/VHDX (Windows) or raw GPT .img (Linux)
};

enum class BootPersistenceMode {
    MiniNTAtomicCommit = 0, // Recommended: Flat-boot WinPE (winpe=yes) + FBWF off + WinPEPersistSvc atomic hive commit
    NativeKernelRW     = 1, // Experimental: Flat-boot non-MiniNT (winpe=no) + kernel transactional hive R/W
};

enum class WinPeGeneration {
    Unknown    = 0,
    Win7_PE3   = 7,  // NT 6.1 (Builds 7600-7601, WinPE 3.0 / 3.1)
    Win8_PE4   = 8,  // NT 6.2 (Build 9200, WinPE 4.0)
    Win81_PE5  = 81, // NT 6.3 (Build 9600, WinPE 5.0 / 5.1)
    Win10_PE10 = 10, // NT 10.0 (Builds 10240-19045, WinPE 10)
    Win11_PE11 = 11, // NT 10.0 (Builds 20348+, WinPE 11 / Server 2022+)
};

enum class WinPeDistro {
    GenericAdk     = 0, // Microsoft ADK / Stock WinPE 7-11
    HirensBootCdPe = 1, // Hiren's BootCD PE (HBCD_PE)
    SergeiStrelec  = 2, // Sergei Strelec WinPE 8/10/11 (SSTR)
    Xemom1WinPE11  = 3, // WinPE 11 by Xemom1 (255.2 MB)
    WinXpePhoenix  = 4, // Win10XPE / Win11XPE / PhoenixPE
    GandalfWinPe   = 5, // Gandalf's Windows 10/11 PE
    MediCatBobOmb  = 6, // MediCat / Bob.Omb's Modified WinPE
    Win78PeSe      = 7, // Win7PE SE / Win8PE SE / Win8.1SE
};

struct DetectedWinPeProfile {
    WinPeGeneration generation     = WinPeGeneration::Unknown;
    WinPeDistro     distro         = WinPeDistro::GenericAdk;
    std::string     osLabel        = "Windows PE (Auto-Detect)";
    std::string     distroLabel    = "Microsoft ADK / Generic WinPE";
    std::string     archLabel      = "x64 (amd64)";
    int             archCode       = 9; // 9=x64, 0=x86, 12=ARM64
    uint32_t        buildNumber    = 0;
    bool            supportsCompactOs = true;
    bool            supportsUefi      = true;
    bool            needsLegacyAhci   = false; // True for Win7 PE (msahci/iaStor/pciide)
    bool            usesYDriveTools   = false; // True for HBCD/Strelec/XPE/Gandalf/MediCat
    std::vector<std::string> companionItems;   // External ISO items detected next to WIM
};

struct PatchOptions {
    std::string sourcePath;         // .wim, .esd (or directory when PatchExistingDir)
    int         wimIndex = 1;       // WIM image index (1-based)
    std::string targetPath;         // e.g. "E:\\", "C:\\WinPE.vhdx", or "/path/disk.img"
    std::string espDrive;           // Optional ESP drive letter (e.g. "S:") or auto-detect / same partition
    InstallTargetMode   targetMode = InstallTargetMode::ApplyToPartition;
    BootPersistenceMode persistMode = BootPersistenceMode::MiniNTAtomicCommit;

    bool disableFbwf          = true;  // Set Services\fbwf\Start = 4 (Disabled)
    bool installPersistSvc    = true;  // Inject matching x64/x86 WinPEPersistSvc.exe + chain winpeshl.ini / CmdLine
    bool mapXDriveCompat      = true;  // Dynamic X:\ & Y:\ mapping for hardcoded WinPE/HBCD/Strelec/XPE tools
    bool copyCompanionFolders = true;  // Copy HBCD_PE.ini, Programs\, SSTR\MInst\, CdUsb.y, Apps\ from source ISO/folder
    bool enforceBootStorage   = true;  // Guarantee Start=0 on Win7-11 storage drivers (msahci/storahci/stornvme/disk/partmgr)
    bool configureFlatBcd     = true;  // Configure UEFI+BIOS Flat-Boot BCD (no RAMDisk)
    bool disablePagefile      = true;  // Clear PagingFiles to prevent 180MB+ bloat on small disks
    bool slimUnusedBloat      = false; // Strip Windows\servicing, *.regtrans-ms logs
    bool enableCompactOs      = false; // Apply NTFS CompactOS LZX (/Compact; auto-skipped on Win7/8/8.1)
    int  vhdSizeMb            = 2048;  // Size in MB for CreateBootVhd / raw GPT .img
    bool serialDebugTag       = false; // Write winpe_serial_log.tag for QEMU COM1 diagnostics
    // BCD kernel & boot flags
    bool bcdTestSigning       = true;  // WinPE defaults to testsigning=yes; configurable from Easy Setup
    bool bcdNoIntegrityChecks = true;  // WinPE defaults to nointegritychecks=yes; configurable from Easy Setup
    bool bcdLegacyBootMenu    = false;
    bool bcdDetectHal         = true;
    bool bcdDisableHypervisor = false;
    bool bcdKernelDebug       = false;
    bool bcdVerboseSos        = false;
    bool bcdBootLog           = false;
};

struct AuditCheckItem {
    std::string name;
    bool        passed = false;
    std::string detail;
};

struct PatchResult {
    bool        success = false;
    std::string summary;
    DetectedWinPeProfile profile;
    std::vector<AuditCheckItem> audit;
};

using LogCallback      = std::function<void(const std::string& line)>;
using ProgressCallback = std::function<void(int percent, const std::string& stage)>;

static inline std::string ToLowerAscii(const std::string& s) {
    std::string r = s;
    for (char& c : r) c = (char)tolower((unsigned char)c);
    return r;
}

static inline WinPeGeneration ClassifyWinPeGeneration(uint32_t major, uint32_t minor, uint32_t build) {
    if (major == 6 && minor == 1) return WinPeGeneration::Win7_PE3;
    if (major == 6 && minor == 2) return WinPeGeneration::Win8_PE4;
    if (major == 6 && minor == 3) return WinPeGeneration::Win81_PE5;
    if (major >= 10) {
        if (build >= 20348) return WinPeGeneration::Win11_PE11;
        return WinPeGeneration::Win10_PE10;
    }
    if (build >= 7600 && build < 8000) return WinPeGeneration::Win7_PE3;
    if (build >= 9200 && build < 9600) return WinPeGeneration::Win8_PE4;
    if (build >= 9600 && build < 10000) return WinPeGeneration::Win81_PE5;
    if (build >= 10240 && build < 20348) return WinPeGeneration::Win10_PE10;
    if (build >= 20348) return WinPeGeneration::Win11_PE11;
    return WinPeGeneration::Unknown;
}

static inline std::string WinPeGenerationLabel(WinPeGeneration g, uint32_t build = 0) {
    std::string b = build > 0 ? (" (Build " + std::to_string(build) + ")") : "";
    switch (g) {
        case WinPeGeneration::Win7_PE3:   return "Windows 7 PE / WinPE 3.x" + b;
        case WinPeGeneration::Win8_PE4:   return "Windows 8 PE / WinPE 4.0" + b;
        case WinPeGeneration::Win81_PE5:  return "Windows 8.1 PE / WinPE 5.x" + b;
        case WinPeGeneration::Win10_PE10: return "Windows 10 PE / WinPE 10" + b;
        case WinPeGeneration::Win11_PE11: return "Windows 11 PE / WinPE 11" + b;
        default:                          return "Windows PE (7-11)" + b;
    }
}

static inline std::string WinPeDistroLabel(WinPeDistro d) {
    switch (d) {
        case WinPeDistro::HirensBootCdPe: return "Hiren's BootCD PE (HBCD_PE)";
        case WinPeDistro::SergeiStrelec:  return "Sergei Strelec WinPE (SSTR)";
        case WinPeDistro::Xemom1WinPE11:  return "WinPE 11 by Xemom1";
        case WinPeDistro::WinXpePhoenix:  return "Win10XPE / Win11XPE / PhoenixPE";
        case WinPeDistro::GandalfWinPe:   return "Gandalf's Windows PE";
        case WinPeDistro::MediCatBobOmb:  return "MediCat / Bob.Omb's WinPE";
        case WinPeDistro::Win78PeSe:      return "Win7PE SE / Win8PE SE";
        default:                          return "Microsoft ADK / Generic WinPE";
    }
}

static inline WinPeDistro DetectDistroFromStrings(const std::string& combined, WinPeGeneration gen) {
    std::string lo = ToLowerAscii(combined);
    if (lo.find("hbcd") != std::string::npos || lo.find("hiren") != std::string::npos)
        return WinPeDistro::HirensBootCdPe;
    if (lo.find("strelec") != std::string::npos || lo.find("sstr") != std::string::npos || lo.find("minst") != std::string::npos)
        return WinPeDistro::SergeiStrelec;
    if (lo.find("xemom") != std::string::npos || lo.find("11wpe") != std::string::npos)
        return WinPeDistro::Xemom1WinPE11;
    if (lo.find("gandalf") != std::string::npos)
        return WinPeDistro::GandalfWinPe;
    if (lo.find("medicat") != std::string::npos || lo.find("bob.omb") != std::string::npos || lo.find("bobomb") != std::string::npos)
        return WinPeDistro::MediCatBobOmb;
    if (lo.find("phoenixpe") != std::string::npos || lo.find("win10xpe") != std::string::npos ||
        lo.find("win11xpe") != std::string::npos || lo.find("winxpe") != std::string::npos)
        return WinPeDistro::WinXpePhoenix;
    if (lo.find("win7pe") != std::string::npos || lo.find("win8pe") != std::string::npos ||
        lo.find("win8.1se") != std::string::npos || lo.find("pe_se") != std::string::npos)
        return WinPeDistro::Win78PeSe;
    if (gen == WinPeGeneration::Win7_PE3 || gen == WinPeGeneration::Win8_PE4 || gen == WinPeGeneration::Win81_PE5)
        return WinPeDistro::GenericAdk;
    return WinPeDistro::GenericAdk;
}

static inline DetectedWinPeProfile DetectWinPeProfileFromWim(const WimInfo& wim, int wimIndex = 1, const std::string& sourcePath = "") {
    DetectedWinPeProfile p;
    if (!wim.valid || wim.images.empty()) return p;

    const WimImageEntry* img = &wim.images[0];
    for (const auto& e : wim.images) {
        if (e.index == wimIndex) { img = &e; break; }
    }

    p.buildNumber = img->verBuild;
    p.generation  = ClassifyWinPeGeneration(img->verMajor, img->verMinor, img->verBuild);
    p.osLabel     = WinPeGenerationLabel(p.generation, p.buildNumber);
    p.archCode    = (img->archCode >= 0) ? img->archCode : 9;
    p.archLabel   = img->arch.empty() ? (p.archCode == 0 ? "x86 (i386)" : "x64 (amd64)") : img->arch;

    std::string hay = img->name + " " + img->description + " " + img->editionId + " " + sourcePath;
    p.distro      = DetectDistroFromStrings(hay, p.generation);
    p.distroLabel = WinPeDistroLabel(p.distro);

    // CompactOS (WOF LZX) requires Windows 10/11 (Build >= 10240)
    p.supportsCompactOs = (p.generation == WinPeGeneration::Win10_PE10 ||
                           p.generation == WinPeGeneration::Win11_PE11 ||
                           p.generation == WinPeGeneration::Unknown);
    // Win7 x86 PE is Legacy BIOS only; Win7 x64 and Win8-11 x64 support UEFI + BIOS
    p.supportsUefi      = !(p.generation == WinPeGeneration::Win7_PE3 && p.archCode == 0);
    p.needsLegacyAhci   = (p.generation == WinPeGeneration::Win7_PE3);
    p.usesYDriveTools   = (p.distro == WinPeDistro::HirensBootCdPe ||
                           p.distro == WinPeDistro::SergeiStrelec ||
                           p.distro == WinPeDistro::WinXpePhoenix ||
                           p.distro == WinPeDistro::GandalfWinPe ||
                           p.distro == WinPeDistro::MediCatBobOmb);
    return p;
}

// Generate empirical explanation of WinPE 7-11 & Xemom1 255 MB architecture + detected image/distro profile
static inline std::string BuildSmallSizeExplanation(const WimInfo* wim = nullptr, const DetectedWinPeProfile* prof = nullptr) {
    std::string s;
    s += "UNIVERSAL WINPE 7-11 & CUSTOM DISTRO DISK PATCHER (HBCD / STRELEC / XEMOM1 / XPE):\r\n";
    s += "-----------------------------------------------------------------------------------\r\n";
    s += "Supported WinPE Generations & Distros:\r\n";
    s += "  * WinPE 3.0/3.1 (Win 7), 4.0 (Win 8), 5.0/5.1 (Win 8.1), WinPE 10 & WinPE 11 (x64 + x86)\r\n";
    s += "  * Hiren's BootCD PE (HBCD_PE), Sergei Strelec (SSTR), WinPE 11 by Xemom1 (255.2 MB),\r\n";
    s += "    Win10XPE / Win11XPE / PhoenixPE, Gandalf's PE, MediCat, Win7PE SE, Microsoft ADK\r\n\r\n";
    s += "HOW WINPE 11 (XEMOM1 255.2 MB) ACHIEVES ITS TINY FOOTPRINT:\r\n";
    s += "  1. WinPE Core vs Full Win11 (~20 GB -> ~940 MB unpacked): strips UWP/Store/WinRT,\r\n";
    s += "     Edge/WebView2, Defender, Windows Update, .NET GAC, Media codecs & extra drivers.\r\n";
    s += "  2. Aggressive Stripping (~940 MB -> ~520 MB): prunes WinSxS (~285 MB), SysWOW64\r\n";
    s += "     (~40 MB, pure x64), Windows\\servicing (~10 MB) + COMPONENTS (~5.5 MB) +\r\n";
    s += "     empty .regtrans-ms (~10 MB), 34 extra boot locales (~30 MB) & Fonts (~16 MB).\r\n";
    s += "  3. Tiny PE Shell & Portable Tools (<15 MB): PECMD / WinXShell / classic Explorer.\r\n";
    s += "  4. WIM SHA-1 Single-Instancing + LZX Max / LZMS Solid Compression -> 255.2 MB.\r\n";

    if (wim && wim->valid && !wim->images.empty()) {
        DetectedWinPeProfile localProf;
        const DetectedWinPeProfile* dp = prof;
        if (!dp) {
            localProf = DetectWinPeProfileFromWim(*wim, 1, "");
            dp = &localProf;
        }
        const auto& img = wim->images[0];
        char buf[1024];
        double fileMb = (double)wim->fileSize / 1048576.0;
        double unpMb  = (double)(img.totalBytes > img.hardLinkBytes ? (img.totalBytes - img.hardLinkBytes) : img.totalBytes) / 1048576.0;
        double ratio  = (unpMb > 0.1) ? (100.0 * fileMb / unpMb) : 0.0;
        snprintf(buf, sizeof(buf),
            "\r\nDETECTED IMAGE PROFILE:\r\n"
            "  OS / Generation : %s | Arch: %s\r\n"
            "  Distro Profile  : %s\r\n"
            "  Image Name      : %s (Build %s, Index Count: %u)\r\n"
            "  Compression     : %s (chunk %u B)\r\n"
            "  Files / Size    : %llu files, %llu dirs | %.1f MiB WIM (%.1f%% of %.1f MiB unpacked)\r\n"
            "  Boot & Storage  : %s | CompactOS: %s | PersistSvc: %s\r\n",
            dp->osLabel.c_str(), dp->archLabel.c_str(),
            dp->distroLabel.c_str(),
            img.name.c_str(), img.versionStr.c_str(), wim->imageCount,
            wim->compressionName.c_str(), wim->chunkSize,
            (unsigned long long)img.fileCount, (unsigned long long)img.dirCount,
            fileMb, ratio, unpMb,
            dp->needsLegacyAhci ? "Win7 AHCI/IDE (msahci+iaStor+pciide)" : "Win8-11 AHCI/NVMe (storahci+stornvme)",
            dp->supportsCompactOs ? "Supported (Win10/11)" : "Auto-Disabled (Win7/8/8.1)",
            dp->archCode == 0 ? "WinPEPersistSvc-x86.exe" : "WinPEPersistSvc-x64.exe");
        s += buf;
        if (!dp->companionItems.empty()) {
            s += "  ISO Companions  : ";
            for (size_t i = 0; i < dp->companionItems.size(); i++) {
                if (i) s += ", ";
                s += dp->companionItems[i];
            }
            s += "\r\n";
        }
    }
    return s;
}

// Detect profile + companion folders from a source WIM/ESD path or extracted directory (implemented per-platform)
DetectedWinPeProfile InspectWinPeTargetOrSource(const std::string& path, int wimIndex = 1);

// Run full installation/patching pipeline (implemented per-platform: Win32 & Linux)
PatchResult ExecuteInstallAndPatch(
    const PatchOptions& opts,
    LogCallback onLog,
    ProgressCallback onProgress);

// Run post-patch verification audit on an installed target directory/partition
std::vector<AuditCheckItem> AuditInstalledTarget(const std::string& targetRoot, bool checkBcd = true, const std::string& espRoot = "");

} // namespace winpe
