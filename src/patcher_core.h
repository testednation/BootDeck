// patcher_core.h - Core types, WIM size analyzer, and Flat-Boot Disk Patcher API
#pragma once

#include <stdint.h>
#include <string>
#include <vector>
#include <functional>
#include "wim_parser.h"

#define WPP_VERSION_STR  "1.0.0"
#define WPP_VERSION_WSTR L"1.0.0"
#define WPP_APP_TITLE    L"WinPE 11 Disk Patcher & Persistent Installer"

namespace winpe {

enum class InstallTargetMode {
    ApplyToPartition = 0, // Apply WIM/ISO to an existing NTFS drive letter & patch + BCD
    PatchExistingDir = 1, // Patch an already-applied WinPE partition/directory in-place
    CreateBootVhd    = 2, // Create a GPT bootable VHD/VHDX (Windows) or raw GPT .img (Linux)
};

enum class BootPersistenceMode {
    MiniNTAtomicCommit = 0, // Recommended: Flat-boot WinPE (winpe=yes) + FBWF off + WinPEPersistSvc atomic hive commit
    NativeKernelRW     = 1, // Experimental: Flat-boot non-MiniNT (winpe=no) + kernel transactional hive R/W
};

struct PatchOptions {
    std::string sourcePath;         // .wim, .esd, or .iso (or directory when PatchExistingDir)
    int         wimIndex = 1;       // WIM image index (1-based)
    std::string targetPath;         // e.g. "E:\\", "C:\\WinPE11.vhdx", or "/path/disk.img"
    std::string espDrive;           // Optional ESP drive letter (e.g. "S:") or auto-detect / same partition
    InstallTargetMode   targetMode = InstallTargetMode::ApplyToPartition;
    BootPersistenceMode persistMode = BootPersistenceMode::MiniNTAtomicCommit;

    bool disableFbwf          = true;  // Set Services\fbwf\Start = 4 (Disabled)
    bool installPersistSvc    = true;  // Inject WinPEPersistSvc.exe + chain winpeshl.ini
    bool mapXDriveCompat      = true;  // Map DOS Devices X: -> \??\C: for hardcoded WinPE tools
    bool enforceBootStorage   = true;  // Ensure storahci/stornvme/disk/partmgr/volmgr Start=0
    bool configureFlatBcd     = true;  // Configure UEFI+BIOS Flat-Boot BCD (no RAMDisk)
    bool disablePagefile      = true;  // Clear PagingFiles to prevent 180MB+ bloat on small disks
    bool slimUnusedBloat      = false; // Strip Windows\servicing, *.regtrans-ms, non-en-US boot locales
    bool enableCompactOs      = false; // Apply NTFS CompactOS LZX compression (Windows)
    int  vhdSizeMb            = 2048;  // Size in MB for CreateBootVhd / raw GPT .img
    bool serialDebugTag       = false; // Write winpe_serial_log.tag for QEMU COM1 diagnostics
};

struct AuditCheckItem {
    std::string name;
    bool        passed = false;
    std::string detail;
};

struct PatchResult {
    bool        success = false;
    std::string summary;
    std::vector<AuditCheckItem> audit;
};

struct SizeBreakdownItem {
    std::string category;
    std::string explanation;
    uint64_t    bytes = 0;
    bool        strippable = false;
};

struct SizeAnalysisReport {
    WimInfo wim;
    uint64_t totalUnpackedBytes = 0;
    std::vector<SizeBreakdownItem> items;
    std::string xemom1ComparisonText;
};

using LogCallback      = std::function<void(const std::string& line)>;
using ProgressCallback = std::function<void(int percent, const std::string& stage)>;

// Generate the empirical explanation of why WinPE 11 (e.g. Xemom1 255.2 MB) is so small
static inline std::string BuildSmallSizeExplanation(const WimInfo* wim = nullptr) {
    std::string s;
    s += "HOW WINPE 11 (XEMOM1 255.2 MB) ACHIEVES ITS TINY FOOTPRINT:\r\n";
    s += "----------------------------------------------------------------------\r\n";
    s += "1. Base Windows PE Kernel vs Full Windows 11 (~20 GB -> ~940 MB unpacked):\r\n";
    s += "   Strips UWP/Store/WinRT apps, Edge/WebView2, Defender, Windows Update,\r\n";
    s += "   .NET GAC, Media Foundation codecs, Speech/OCR, System Restore & extra drivers.\r\n\r\n";
    s += "2. Aggressive Component Stripping (~940 MB -> ~520 MB unpacked):\r\n";
    s += "   - Windows\\WinSxS manifests/catalogs/backups (~285 MB removed; keeps only\r\n";
    s += "     essential comctl32/gdiplus/vcruntime SxS DLLs).\r\n";
    s += "   - Pure x64 build: deletes Windows\\SysWOW64 (~40 MB removed).\r\n";
    s += "   - Deletes Windows\\servicing (~10 MB) + COMPONENTS hive (~5.5 MB) +\r\n";
    s += "     empty 512 KB *.TMContainer*.regtrans-ms logs (~10 MB).\r\n";
    s += "   - Prunes 34 unused boot locales in Windows\\Boot (~30 MB) & extra Fonts (~16 MB).\r\n\r\n";
    s += "3. Lightweight Native Shell & Portable Win32 Tools (<15 MB):\r\n";
    s += "   Replaces full ShellExperienceHost/XAML taskbar with a tiny PE shell\r\n";
    s += "   (PECMD / WinXShell / classic explorer + PENetwork, 7-Zip, ImDisk, DismGui).\r\n\r\n";
    s += "4. Single-Instancing + High-Ratio Compression (~520 MB -> ~255 MB):\r\n";
    s += "   WIM SHA-1 deduplication + LZX Max or LZMS Solid (ESD) compression\r\n";
    s += "   reduces the stripped tree by ~60-72%, fitting the entire bootable ISO\r\n";
    s += "   (and RAR archive) into 255.2 MB.\r\n";
    if (wim && wim->valid && !wim->images.empty()) {
        const auto& img = wim->images[0];
        char buf[512];
        double fileMb = (double)wim->fileSize / 1048576.0;
        double unpMb  = (double)(img.totalBytes > img.hardLinkBytes ? (img.totalBytes - img.hardLinkBytes) : img.totalBytes) / 1048576.0;
        double ratio  = (unpMb > 0.1) ? (100.0 * fileMb / unpMb) : 0.0;
        snprintf(buf, sizeof(buf),
            "\r\nLOADED IMAGE METRICS:\r\n"
            "  Name: %s | Build: %s | Arch: %s\r\n"
            "  Compression: %s (chunk %u B)\r\n"
            "  Files: %llu | Dirs: %llu | Unique Unpacked: %.1f MiB\r\n"
            "  WIM Size: %.1f MiB (%.1f%% of unique unpacked size)\r\n",
            img.name.c_str(), img.versionStr.c_str(), img.arch.c_str(),
            wim->compressionName.c_str(), wim->chunkSize,
            (unsigned long long)img.fileCount, (unsigned long long)img.dirCount,
            unpMb, fileMb, ratio);
        s += buf;
    }
    return s;
}

// Run full installation/patching pipeline (implemented per-platform: Win32 & Linux)
PatchResult ExecuteInstallAndPatch(
    const PatchOptions& opts,
    LogCallback onLog,
    ProgressCallback onProgress);

// Run post-patch verification audit on an installed target directory/partition
std::vector<AuditCheckItem> AuditInstalledTarget(const std::string& targetRoot, bool checkBcd = true);

} // namespace winpe
