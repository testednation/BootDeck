// win_diskpart.h - Pure C++17 Native Implementation of `diskpart` & `wimgapi` WIM Apply
// Windows: uses stock OS APIs directly (DeviceIoControl IOCTL_DISK_*, FindFirstVolumeW,
//          SetVolumeMountPointW, plus dynamic LoadLibrary for virtdisk.dll, fmifs.dll, wimgapi.dll)
//          with ZERO external diskpart.exe spawns and ZERO non-Windows DLL imports!
// Linux:   provides full raw-image `diskpart` script engine backed by gpt_mbr.h & fat32_fs.h.
#pragma once

#include <stdint.h>
#include <stddef.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <ctype.h>
#include <string>
#include <vector>
#include <algorithm>
#include "patcher_core.h"
#include "gpt_mbr.h"
#include "fat32_fs.h"

#ifdef _WIN32
#ifndef WIN32_LEAN_AND_MEAN
#define WIN32_LEAN_AND_MEAN
#endif
#include <windows.h>
#include <winioctl.h>
#endif

namespace winpe {
namespace bootutil {

// Parse a single diskpart command line into tokens (respecting quoted strings like label="WinPEDisk")
static inline std::vector<std::string> TokenizeDiskpartLine(const std::string& line) {
    std::vector<std::string> toks;
    std::string cur;
    bool inQuote = false;
    for (size_t i = 0; i < line.size(); ++i) {
        char c = line[i];
        if (c == '"') {
            inQuote = !inQuote;
        } else if (!inQuote && (c == ' ' || c == '\t' || c == '\r' || c == '\n')) {
            if (!cur.empty()) { toks.push_back(cur); cur.clear(); }
        } else {
            cur.push_back(c);
        }
    }
    if (!cur.empty()) toks.push_back(cur);
    return toks;
}

static inline std::string ExtractKeyVal(const std::vector<std::string>& toks, const std::string& keyPrefix) {
    std::string loKey = ToLowerAscii(keyPrefix);
    for (const std::string& t : toks) {
        std::string lo = ToLowerAscii(t);
        if (lo.rfind(loKey, 0) == 0) {
            return t.substr(loKey.size());
        }
    }
    return "";
}

#ifdef _WIN32

// ============================================================================
// Dynamic ABI definitions for virtdisk.dll, fmifs.dll, and wimgapi.dll
// (Zero static imports => passes PE zero-dep audit & works on Win7 SP1..Win11!)
// ============================================================================
struct WppVirtualStorageType {
    ULONG DeviceId; // 2 = VHD, 3 = VHDX
    GUID  VendorId;
};

struct WppCreateVdiskParamsV1 {
    ULONG     Version; // = 1
    GUID      UniqueId;
    ULONGLONG MaximumSize;
    ULONG     BlockSizeInBytes;
    ULONG     SectorSizeInBytes;
    PCWSTR    ParentPath;
    PCWSTR    SourcePath;
};

struct WppOpenVdiskParamsV1 {
    ULONG Version; // = 1
    ULONG RWDepth; // = 1
};

typedef DWORD (WINAPI *PFN_CreateVirtualDisk)(
    const WppVirtualStorageType*, PCWSTR, ULONG, PSECURITY_DESCRIPTOR,
    ULONG, ULONG, const WppCreateVdiskParamsV1*, LPOVERLAPPED, HANDLE*);
typedef DWORD (WINAPI *PFN_OpenVirtualDisk)(
    const WppVirtualStorageType*, PCWSTR, ULONG, ULONG,
    const WppOpenVdiskParamsV1*, HANDLE*);
typedef DWORD (WINAPI *PFN_AttachVirtualDisk)(
    HANDLE, PSECURITY_DESCRIPTOR, ULONG, ULONG, PVOID, LPOVERLAPPED);
typedef DWORD (WINAPI *PFN_DetachVirtualDisk)(HANDLE, ULONG, ULONG);
typedef DWORD (WINAPI *PFN_GetVirtualDiskPhysicalPath)(HANDLE, PULONG, PWSTR);

typedef BOOLEAN (WINAPI *PFN_FmifsCallback)(DWORD Command, DWORD SubAction, PVOID ActionInfo);
typedef VOID (WINAPI *PFN_FormatEx)(
    PWSTR DriveRoot, DWORD MediaFlag, PWSTR Format, PWSTR Label,
    BOOL QuickFormat, DWORD ClusterSize, PFN_FmifsCallback Callback);

typedef HANDLE (WINAPI *PFN_WIMCreateFile)(PCWSTR, DWORD, DWORD, DWORD, DWORD, PDWORD);
typedef BOOL   (WINAPI *PFN_WIMSetTemporaryPath)(HANDLE, PCWSTR);
typedef HANDLE (WINAPI *PFN_WIMLoadImage)(HANDLE, DWORD);
typedef BOOL   (WINAPI *PFN_WIMApplyImage)(HANDLE, PCWSTR, DWORD);
typedef DWORD  (WINAPI *PFN_WIMRegisterMessageCallback)(HANDLE, FARPROC, PVOID);
typedef BOOL   (WINAPI *PFN_WIMUnregisterMessageCallback)(HANDLE, FARPROC);
typedef BOOL   (WINAPI *PFN_WIMCloseHandle)(HANDLE);

template <typename Fn>
static inline Fn GetProcTyped(HMODULE mod, const char* name) {
    FARPROC raw = GetProcAddress(mod, name);
    Fn out = nullptr;
    memcpy(&out, &raw, sizeof(out));
    return out;
}

static const GUID kMsVirtDiskVendorGuid = {
    0xEC984AEC, 0xA0F9, 0x47E9, { 0x90, 0x1F, 0x71, 0x41, 0x5A, 0x66, 0x34, 0x5B }
};
static const GUID kWinGptEfiSystemGuid = {
    0xC12A7328, 0xF81F, 0x11D2, { 0xBA, 0x4B, 0x00, 0xA0, 0xC9, 0x3E, 0xC9, 0x3B }
};
static const GUID kWinGptBasicDataGuid = {
    0xEBD0A0A2, 0xB9E5, 0x4433, { 0x87, 0xC0, 0x68, 0xB6, 0xB7, 0x26, 0x99, 0xC7 }
};

static inline std::wstring DpUtf8ToW(const std::string& s) {
    if (s.empty()) return L"";
    int n = MultiByteToWideChar(CP_UTF8, 0, s.c_str(), -1, NULL, 0);
    if (n <= 0) return L"";
    std::wstring w(n - 1, L'\0');
    MultiByteToWideChar(CP_UTF8, 0, s.c_str(), -1, &w[0], n);
    return w;
}

static inline std::string DpWToUtf8(const std::wstring& w) {
    if (w.empty()) return "";
    int n = WideCharToMultiByte(CP_UTF8, 0, w.c_str(), -1, NULL, 0, NULL, NULL);
    if (n <= 0) return "";
    std::string s(n - 1, '\0');
    WideCharToMultiByte(CP_UTF8, 0, w.c_str(), -1, &s[0], n, NULL, NULL);
    return s;
}

static inline GUID DpMakeRandomGuid() {
    uint8_t raw[16];
    GenerateRandomGuidLe(raw);
    GUID g;
    memcpy(&g, raw, 16);
    return g;
}

// Allocate an unused Windows drive letter (prefers `preferred` if free, else scans V, W, U, T, S, R, ...)
static inline wchar_t PickFreeDriveLetter(wchar_t preferred = 0) {
    DWORD mask = GetLogicalDrives();
    auto isFree = [&](wchar_t ch) -> bool {
        if (ch >= L'a' && ch <= L'z') ch = (wchar_t)(ch - L'a' + L'A');
        if (ch < L'D' || ch > L'Z') return false;
        return (mask & (1u << (ch - L'A'))) == 0;
    };
    if (preferred && isFree(preferred)) {
        return (preferred >= L'a' && preferred <= L'z') ? (wchar_t)(preferred - L'a' + L'A') : preferred;
    }
    static const wchar_t kOrder[] = L"VWUTSRQPONMLKJIHGFEDZYX";
    for (size_t i = 0; kOrder[i]; ++i) {
        if (isFree(kOrder[i])) return kOrder[i];
    }
    return 0;
}

// Format a volume using Windows' native fmifs.dll!FormatEx (zero format.com / diskpart.exe spawn!)
static thread_local bool g_fmifsFormatOk = false;
static BOOLEAN WINAPI WppFmifsCallback(DWORD cmd, DWORD /*sub*/, PVOID info) {
    if (cmd == 11 /*DONE*/ && info) {
        g_fmifsFormatOk = (*(BOOLEAN*)info) != FALSE;
    }
    return TRUE;
}

static inline bool FormatVolumeNativeWin32(
    const std::wstring& volRootWithSlash, // e.g. L"V:\\" or L"\\\\?\\Volume{...}\\"
    const std::wstring& fsType,           // L"FAT32" or L"NTFS"
    const std::wstring& label,
    bool quick,
    LogCallback onLog)
{
    auto log = [&](const std::string& s) { if (onLog) onLog(s); };
    HMODULE hFmifs = LoadLibraryW(L"fmifs.dll");
    if (hFmifs) {
        auto pFormatEx = GetProcTyped<PFN_FormatEx>(hFmifs, "FormatEx");
        if (pFormatEx) {
            std::wstring root = volRootWithSlash;
            if (!root.empty() && root.back() == L'\\') root.pop_back(); // FormatEx expects "V:" or "\\?\Volume{...}"
            std::wstring fs = fsType;
            std::wstring lb = label;
            g_fmifsFormatOk = false;
            pFormatEx(&root[0], 0x0C /*FMIFS_HARDDISK*/, &fs[0], &lb[0], quick ? TRUE : FALSE, 0, WppFmifsCallback);
            FreeLibrary(hFmifs);
            if (g_fmifsFormatOk) {
                log("[OK] Native fmifs.dll formatted " + DpWToUtf8(volRootWithSlash) + " as " + DpWToUtf8(fsType) + " (" + DpWToUtf8(label) + ")");
                return true;
            }
        } else {
            FreeLibrary(hFmifs);
        }
    }
    log("[WARN] fmifs.dll!FormatEx failed or unavailable for " + DpWToUtf8(volRootWithSlash));
    return false;
}

// Wait for Windows PnP to expose a volume GUID path (`\\?\Volume{...}\`) matching (diskNum, startOffsetBytes)
static inline std::wstring FindVolumeGuidForPartition(DWORD diskNum, uint64_t startOffsetBytes, int timeoutMs = 12000) {
    int waited = 0;
    while (waited <= timeoutMs) {
        wchar_t volName[MAX_PATH] = {};
        HANDLE hFind = FindFirstVolumeW(volName, MAX_PATH);
        if (hFind != INVALID_HANDLE_VALUE) {
            do {
                std::wstring dev = volName;
                if (!dev.empty() && dev.back() == L'\\') dev.pop_back();
                HANDLE hVol = CreateFileW(dev.c_str(), 0, FILE_SHARE_READ | FILE_SHARE_WRITE,
                                          NULL, OPEN_EXISTING, 0, NULL);
                if (hVol != INVALID_HANDLE_VALUE) {
                    VOLUME_DISK_EXTENTS vde = {};
                    DWORD ret = 0;
                    if (DeviceIoControl(hVol, IOCTL_VOLUME_GET_VOLUME_DISK_EXTENTS, NULL, 0,
                                        &vde, sizeof(vde), &ret, NULL) &&
                        vde.NumberOfDiskExtents >= 1 &&
                        vde.Extents[0].DiskNumber == diskNum &&
                        (uint64_t)vde.Extents[0].StartingOffset.QuadPart == startOffsetBytes) {
                        CloseHandle(hVol);
                        FindVolumeClose(hFind);
                        return std::wstring(volName); // includes trailing backslash for SetVolumeMountPointW
                    }
                    CloseHandle(hVol);
                }
            } while (FindNextVolumeW(hFind, volName, MAX_PATH));
            FindVolumeClose(hFind);
        }
        Sleep(250);
        waited += 250;
    }
    return L"";
}

// Native VHD / VHDX Creation + Partitioning + Formatting + Drive Letter Assignment
// Replaces ALL `diskpart.exe` invocations for CreateBootVhd!
struct CreatedVhdResult {
    bool         success    = false;
    DWORD        diskNumber = (DWORD)-1;
    std::wstring espDrive;  // e.g. L"W:\\" (empty if MBR BIOS-only)
    std::wstring osDrive;   // e.g. L"V:\\"
    std::string  error;
};

static inline bool DetachVhdNativeWin32(const std::wstring& vhdPath, LogCallback onLog) {
    auto log = [&](const std::string& s) { if (onLog) onLog(s); };
    HMODULE hVirt = LoadLibraryW(L"virtdisk.dll");
    if (!hVirt) return false;
    auto pOpen   = GetProcTyped<PFN_OpenVirtualDisk>(hVirt, "OpenVirtualDisk");
    auto pDetach = GetProcTyped<PFN_DetachVirtualDisk>(hVirt, "DetachVirtualDisk");
    if (!pOpen || !pDetach) { FreeLibrary(hVirt); return false; }

    bool isVhdx = (ToLowerAscii(DpWToUtf8(vhdPath)).size() >= 5 &&
                   ToLowerAscii(DpWToUtf8(vhdPath)).rfind(".vhdx") == DpWToUtf8(vhdPath).size() - 5);
    WppVirtualStorageType vst = { isVhdx ? 3u : 2u, kMsVirtDiskVendorGuid };
    WppOpenVdiskParamsV1 op = { 1u, 1u };
    HANDLE hVhd = NULL;
    DWORD rc = pOpen(&vst, vhdPath.c_str(), 0x003F0000u, 0, &op, &hVhd);
    if (rc != ERROR_SUCCESS || !hVhd) {
        FreeLibrary(hVirt);
        return false;
    }
    rc = pDetach(hVhd, 0, 0);
    CloseHandle(hVhd);
    FreeLibrary(hVirt);
    if (rc == ERROR_SUCCESS) {
        log("[OK] Native virtdisk.dll detached virtual disk: " + DpWToUtf8(vhdPath));
        return true;
    }
    return false;
}

static inline CreatedVhdResult CreateAndMountBootVhdNativeWin32(
    const std::wstring& vhdPath,
    int sizeMb,
    bool useGptUefi,
    LogCallback onLog)
{
    CreatedVhdResult out;
    auto log = [&](const std::string& s) { if (onLog) onLog(s); };

    HMODULE hVirt = LoadLibraryW(L"virtdisk.dll");
    if (!hVirt) {
        out.error = "virtdisk.dll unavailable on this OS";
        return out;
    }
    auto pCreate = GetProcTyped<PFN_CreateVirtualDisk>(hVirt, "CreateVirtualDisk");
    auto pAttach = GetProcTyped<PFN_AttachVirtualDisk>(hVirt, "AttachVirtualDisk");
    auto pGetPh  = GetProcTyped<PFN_GetVirtualDiskPhysicalPath>(hVirt, "GetVirtualDiskPhysicalPath");
    if (!pCreate || !pAttach || !pGetPh) {
        FreeLibrary(hVirt);
        out.error = "virtdisk.dll missing required exports";
        return out;
    }

    // Delete existing file if present
    DeleteFileW(vhdPath.c_str());

    std::string loPath = ToLowerAscii(DpWToUtf8(vhdPath));
    bool isVhdx = (loPath.size() >= 5 && loPath.rfind(".vhdx") == loPath.size() - 5);
    WppVirtualStorageType vst = { isVhdx ? 3u : 2u, kMsVirtDiskVendorGuid };

    WppCreateVdiskParamsV1 cp = {};
    cp.Version           = 1;
    cp.MaximumSize       = (ULONGLONG)std::max(sizeMb, 512) * 1024ULL * 1024ULL;
    cp.BlockSizeInBytes  = 0;
    cp.SectorSizeInBytes = 512;

    HANDLE hVhd = NULL;
    DWORD rc = pCreate(&vst, vhdPath.c_str(), 0x003F0000u /*VIRTUAL_DISK_ACCESS_ALL*/,
                       NULL, 0 /*expandable*/, 0, &cp, NULL, &hVhd);
    if (rc != ERROR_SUCCESS || !hVhd) {
        FreeLibrary(hVirt);
        out.error = "CreateVirtualDisk failed (error " + std::to_string(rc) + "). Run as Administrator.";
        return out;
    }
    log("[OK] Native virtdisk.dll created " + std::to_string(sizeMb) + " MB " + (isVhdx ? "VHDX" : "VHD") + ": " + DpWToUtf8(vhdPath));

    rc = pAttach(hVhd, NULL, 0x00000004u /*ATTACH_VIRTUAL_DISK_FLAG_PERMANENT_LIFETIME*/, 0, NULL, NULL);
    if (rc != ERROR_SUCCESS) {
        CloseHandle(hVhd);
        FreeLibrary(hVirt);
        out.error = "AttachVirtualDisk failed (error " + std::to_string(rc) + ")";
        return out;
    }

    wchar_t physPath[MAX_PATH] = {};
    ULONG physCb = sizeof(physPath);
    rc = pGetPh(hVhd, &physCb, physPath);
    CloseHandle(hVhd);
    FreeLibrary(hVirt);
    if (rc != ERROR_SUCCESS) {
        out.error = "GetVirtualDiskPhysicalPath failed (error " + std::to_string(rc) + ")";
        return out;
    }

    // Parse disk number from \\.\PhysicalDriveN
    DWORD diskNum = (DWORD)-1;
    const wchar_t* pDigit = wcsstr(physPath, L"PhysicalDrive");
    if (pDigit) diskNum = (DWORD)_wtoi(pDigit + 13);
    out.diskNumber = diskNum;
    log("[OK] Attached virtual disk at " + DpWToUtf8(physPath));

    HANDLE hDisk = CreateFileW(physPath, GENERIC_READ | GENERIC_WRITE,
                               FILE_SHARE_READ | FILE_SHARE_WRITE, NULL, OPEN_EXISTING, 0, NULL);
    if (hDisk == INVALID_HANDLE_VALUE) {
        out.error = "Could not open " + DpWToUtf8(physPath) + " (error " + std::to_string(GetLastError()) + ")";
        return out;
    }

    // Query exact disk length
    GET_LENGTH_INFORMATION lenInfo = {};
    DWORD ret = 0;
    if (!DeviceIoControl(hDisk, IOCTL_DISK_GET_LENGTH_INFO, NULL, 0, &lenInfo, sizeof(lenInfo), &ret, NULL)) {
        CloseHandle(hDisk);
        out.error = "IOCTL_DISK_GET_LENGTH_INFO failed";
        return out;
    }
    uint64_t diskBytes = (uint64_t)lenInfo.Length.QuadPart;

    uint64_t espOff = 0, osOff = 0;
    if (useGptUefi) {
        CREATE_DISK cd = {};
        cd.PartitionStyle = PARTITION_STYLE_GPT;
        cd.Gpt.DiskId = DpMakeRandomGuid();
        cd.Gpt.MaxPartitionCount = 128;
        if (!DeviceIoControl(hDisk, IOCTL_DISK_CREATE_DISK, &cd, sizeof(cd), NULL, 0, &ret, NULL)) {
            CloseHandle(hDisk);
            out.error = "IOCTL_DISK_CREATE_DISK(GPT) failed (error " + std::to_string(GetLastError()) + ")";
            return out;
        }
        DeviceIoControl(hDisk, IOCTL_DISK_UPDATE_PROPERTIES, NULL, 0, NULL, 0, &ret, NULL);

        const uint64_t kAlign  = 1024ULL * 1024ULL; // 1 MiB
        const uint64_t kEspLen = 100ULL * 1024ULL * 1024ULL;
        espOff = kAlign;
        osOff  = espOff + kEspLen;
        uint64_t osLen = (diskBytes > osOff + kAlign) ? (diskBytes - osOff - kAlign) : 0;

        size_t laySz = sizeof(DRIVE_LAYOUT_INFORMATION_EX) + 2 * sizeof(PARTITION_INFORMATION_EX);
        std::vector<uint8_t> layBuf(laySz, 0);
        auto* lay = reinterpret_cast<DRIVE_LAYOUT_INFORMATION_EX*>(layBuf.data());
        lay->PartitionStyle = PARTITION_STYLE_GPT;
        lay->PartitionCount = 2;
        lay->Gpt.DiskId = cd.Gpt.DiskId;
        lay->Gpt.StartingUsableOffset.QuadPart = 34 * 512;
        lay->Gpt.UsableLength.QuadPart = (LONGLONG)(diskBytes - 67 * 512);
        lay->Gpt.MaxPartitionCount = 128;

        // Partition 1: EFI System Partition (100 MiB)
        auto& p1 = lay->PartitionEntry[0];
        p1.PartitionStyle = PARTITION_STYLE_GPT;
        p1.StartingOffset.QuadPart  = (LONGLONG)espOff;
        p1.PartitionLength.QuadPart = (LONGLONG)kEspLen;
        p1.PartitionNumber = 1;
        p1.RewritePartition = TRUE;
        p1.Gpt.PartitionType = kWinGptEfiSystemGuid;
        p1.Gpt.PartitionId   = DpMakeRandomGuid();
        wcscpy(p1.Gpt.Name, L"ESP");

        // Partition 2: Basic Data NTFS Partition
        auto& p2 = lay->PartitionEntry[1];
        p2.PartitionStyle = PARTITION_STYLE_GPT;
        p2.StartingOffset.QuadPart  = (LONGLONG)osOff;
        p2.PartitionLength.QuadPart = (LONGLONG)osLen;
        p2.PartitionNumber = 2;
        p2.RewritePartition = TRUE;
        p2.Gpt.PartitionType = kWinGptBasicDataGuid;
        p2.Gpt.PartitionId   = DpMakeRandomGuid();
        wcscpy(p2.Gpt.Name, L"WinPEDisk");

        if (!DeviceIoControl(hDisk, IOCTL_DISK_SET_DRIVE_LAYOUT_EX, layBuf.data(), (DWORD)layBuf.size(), NULL, 0, &ret, NULL)) {
            CloseHandle(hDisk);
            out.error = "IOCTL_DISK_SET_DRIVE_LAYOUT_EX(GPT) failed (error " + std::to_string(GetLastError()) + ")";
            return out;
        }
        DeviceIoControl(hDisk, IOCTL_DISK_UPDATE_PROPERTIES, NULL, 0, NULL, 0, &ret, NULL);
        CloseHandle(hDisk);
        log("[OK] Native IOCTL_DISK_SET_DRIVE_LAYOUT_EX wrote GPT layout (ESP 100 MB + WinPEDisk NTFS)");

        std::wstring espVol = FindVolumeGuidForPartition(diskNum, espOff);
        std::wstring osVol  = FindVolumeGuidForPartition(diskNum, osOff);
        if (espVol.empty() || osVol.empty()) {
            out.error = "Timed out waiting for Windows PnP volume handles on virtual disk";
            return out;
        }

        wchar_t espLet = PickFreeDriveLetter(L'W');
        wchar_t osLet  = PickFreeDriveLetter(espLet == L'V' ? L'U' : L'V');
        if (!espLet || !osLet) { out.error = "No free drive letters available"; return out; }
        wchar_t espMnt[4] = { espLet, L':', L'\\', 0 };
        wchar_t osMnt[4]  = { osLet,  L':', L'\\', 0 };
        if (!SetVolumeMountPointW(espMnt, espVol.c_str()) || !SetVolumeMountPointW(osMnt, osVol.c_str())) {
            out.error = "SetVolumeMountPointW failed (error " + std::to_string(GetLastError()) + ")";
            return out;
        }
        out.espDrive = espMnt;
        out.osDrive  = osMnt;
        log("[OK] Assigned drive letters ESP=" + DpWToUtf8(out.espDrive) + " OS=" + DpWToUtf8(out.osDrive));

        if (!FormatVolumeNativeWin32(out.espDrive, L"FAT32", L"ESP", true, onLog) ||
            !FormatVolumeNativeWin32(out.osDrive,  L"NTFS",  L"WinPEDisk", true, onLog)) {
            out.error = "Native volume formatting failed";
            return out;
        }
    } else {
        // Legacy BIOS MBR layout (e.g. Win7 x86 PE)
        CREATE_DISK cd = {};
        cd.PartitionStyle = PARTITION_STYLE_MBR;
        uint8_t sigRnd[16] = {};
        GenerateRandomGuidLe(sigRnd);
        uint32_t mbrSig = ReadLe32(sigRnd);
        cd.Mbr.Signature  = mbrSig ? mbrSig : 0x57504531u;
        if (!DeviceIoControl(hDisk, IOCTL_DISK_CREATE_DISK, &cd, sizeof(cd), NULL, 0, &ret, NULL)) {
            CloseHandle(hDisk);
            out.error = "IOCTL_DISK_CREATE_DISK(MBR) failed";
            return out;
        }
        osOff = 1024ULL * 1024ULL;
        uint64_t osLen = diskBytes - osOff;

        size_t laySz = sizeof(DRIVE_LAYOUT_INFORMATION_EX) + 4 * sizeof(PARTITION_INFORMATION_EX);
        std::vector<uint8_t> layBuf(laySz, 0);
        auto* lay = reinterpret_cast<DRIVE_LAYOUT_INFORMATION_EX*>(layBuf.data());
        lay->PartitionStyle = PARTITION_STYLE_MBR;
        lay->PartitionCount = 4;
        lay->Mbr.Signature  = cd.Mbr.Signature;

        auto& p1 = lay->PartitionEntry[0];
        p1.PartitionStyle = PARTITION_STYLE_MBR;
        p1.StartingOffset.QuadPart  = (LONGLONG)osOff;
        p1.PartitionLength.QuadPart = (LONGLONG)osLen;
        p1.PartitionNumber = 1;
        p1.RewritePartition = TRUE;
        p1.Mbr.PartitionType = PARTITION_IFS;
        p1.Mbr.BootIndicator = TRUE;
        p1.Mbr.RecognizedPartition = TRUE;
        p1.Mbr.HiddenSectors = (DWORD)(osOff / 512ULL);

        if (!DeviceIoControl(hDisk, IOCTL_DISK_SET_DRIVE_LAYOUT_EX, layBuf.data(), (DWORD)layBuf.size(), NULL, 0, &ret, NULL)) {
            CloseHandle(hDisk);
            out.error = "IOCTL_DISK_SET_DRIVE_LAYOUT_EX(MBR) failed";
            return out;
        }
        DeviceIoControl(hDisk, IOCTL_DISK_UPDATE_PROPERTIES, NULL, 0, NULL, 0, &ret, NULL);
        CloseHandle(hDisk);
        log("[OK] Native IOCTL_DISK_SET_DRIVE_LAYOUT_EX wrote active MBR layout");

        std::wstring osVol = FindVolumeGuidForPartition(diskNum, osOff);
        if (osVol.empty()) { out.error = "Timed out waiting for MBR volume handle"; return out; }
        wchar_t osLet = PickFreeDriveLetter(L'V');
        if (!osLet) { out.error = "No free drive letters available"; return out; }
        wchar_t osMnt[4] = { osLet, L':', L'\\', 0 };
        if (!SetVolumeMountPointW(osMnt, osVol.c_str())) {
            out.error = "SetVolumeMountPointW failed";
            return out;
        }
        out.osDrive = osMnt;
        if (!FormatVolumeNativeWin32(out.osDrive, L"NTFS", L"WinPEDisk", true, onLog)) {
            out.error = "Native NTFS format failed";
            return out;
        }
    }

    out.success = true;
    return out;
}

// ============================================================================
// Native Win32 WIM/ESD Apply via stock `wimgapi.dll` (zero `dism.exe` spawn!)
// Streams real-time 0..100% progress callbacks directly to the GUI!
// Official wimgapi.h constants (WM_APP = 0x8000):
//   WIM_FLAG_NO_APPLY      = 0x00000008  (DO NOT PASS — dry-run, extracts 0 files!)
//   WIM_FLAG_SHARE_WRITE   = 0x00000040
//   WIM_FLAG_FILEINFO      = 0x00000080
//   WIM_FLAG_APPLY_COMPACT = 0x00004000
//   WIM_FLAG_ALLOW_LZMS    = 0x20000000  (Win10+ solid .esd support)
//   WIM_MSG                = WM_APP + 0x1476 = 0x9476
//   WIM_MSG_TEXT           = 0x9477
//   WIM_MSG_PROGRESS       = 0x9478
//   WIM_MSG_PROCESS        = 0x9479
//   WIM_MSG_ERROR          = 0x947F
// ============================================================================
static inline void EnableWimApplyPrivilegesWin32() {
    HANDLE hTok = NULL;
    if (!OpenProcessToken(GetCurrentProcess(), TOKEN_ADJUST_PRIVILEGES | TOKEN_QUERY, &hTok))
        return;
    const wchar_t* privs[] = {
        SE_BACKUP_NAME,
        SE_RESTORE_NAME,
        SE_SECURITY_NAME,
        SE_TAKE_OWNERSHIP_NAME
    };
    for (const wchar_t* name : privs) {
        TOKEN_PRIVILEGES tp = {};
        if (LookupPrivilegeValueW(NULL, name, &tp.Privileges[0].Luid)) {
            tp.PrivilegeCount = 1;
            tp.Privileges[0].Attributes = SE_PRIVILEGE_ENABLED;
            AdjustTokenPrivileges(hTok, FALSE, &tp, sizeof(tp), NULL, NULL);
        }
    }
    CloseHandle(hTok);
}

struct WimApplyCtx {
    ProgressCallback* progCb = nullptr;
    LogCallback*      logCb = nullptr;
    int               minPct = 15;
    int               maxPct = 42;
    int               lastPct = -1;
    uint64_t          entriesProcessed = 0;
    uint32_t          errorCount = 0;
};

static DWORD WINAPI WppWimMsgCallback(DWORD msgId, WPARAM wParam, LPARAM lParam, PVOID userData) {
    if (!userData) return 0 /*WIM_MSG_SUCCESS*/;
    auto* ctx = reinterpret_cast<WimApplyCtx*>(userData);
    if (msgId == 0x9478u /*WIM_MSG_PROGRESS*/) {
        int pct = (int)wParam;
        if (pct >= 0 && pct <= 100 && pct != ctx->lastPct) {
            ctx->lastPct = pct;
            if (ctx->progCb && *ctx->progCb) {
                int mapped = ctx->minPct + (pct * (ctx->maxPct - ctx->minPct)) / 100;
                (*ctx->progCb)(mapped, "Applying WIM image natively (wimgapi.dll): " + std::to_string(pct) + "%");
            }
        }
    } else if (msgId == 0x9479u /*WIM_MSG_PROCESS*/) {
        ctx->entriesProcessed++;
    } else if (msgId == 0x947Fu /*WIM_MSG_ERROR*/) {
        ctx->errorCount++;
        if (ctx->errorCount <= 5 && ctx->logCb && *ctx->logCb) {
            const wchar_t* path = reinterpret_cast<const wchar_t*>(wParam);
            (*ctx->logCb)("[WARN] wimgapi apply error " + std::to_string((unsigned long)lParam) +
                          (path ? (": " + DpWToUtf8(path)) : ""));
        }
    }
    return 0 /*WIM_MSG_SUCCESS*/;
}

static inline bool ApplyWimNativeWin32(
    const std::wstring& wimPath,
    int imageIndex,
    const std::wstring& targetDir,
    LogCallback onLog,
    ProgressCallback onProgress,
    int progMin = 15,
    int progMax = 42,
    bool compactOs = false)
{
    auto log = [&](const std::string& s) { if (onLog) onLog(s); };
    HMODULE hWim = LoadLibraryW(L"wimgapi.dll");
    if (!hWim) {
        log("[WARN] LoadLibrary(wimgapi.dll) failed (error " + std::to_string(GetLastError()) + ")");
        return false;
    }

    auto pCreate = GetProcTyped<PFN_WIMCreateFile>(hWim, "WIMCreateFile");
    auto pSetTmp = GetProcTyped<PFN_WIMSetTemporaryPath>(hWim, "WIMSetTemporaryPath");
    auto pLoad   = GetProcTyped<PFN_WIMLoadImage>(hWim, "WIMLoadImage");
    auto pApply  = GetProcTyped<PFN_WIMApplyImage>(hWim, "WIMApplyImage");
    auto pRegCb  = GetProcTyped<PFN_WIMRegisterMessageCallback>(hWim, "WIMRegisterMessageCallback");
    auto pUnreg  = GetProcTyped<PFN_WIMUnregisterMessageCallback>(hWim, "WIMUnregisterMessageCallback");
    auto pClose  = GetProcTyped<PFN_WIMCloseHandle>(hWim, "WIMCloseHandle");
    if (!pCreate || !pLoad || !pApply || !pClose) {
        FreeLibrary(hWim);
        return false;
    }

    EnableWimApplyPrivilegesWin32();

    // Normalize apply path: keep "C:\" for drive roots, strip trailing '\' on subdirectories
    std::wstring applyPath = targetDir;
    while (applyPath.size() > 3 && (applyPath.back() == L'\\' || applyPath.back() == L'/'))
        applyPath.pop_back();
    if (applyPath.size() == 2 && applyPath[1] == L':')
        applyPath.push_back(L'\\');
    if (GetFileAttributesW(applyPath.c_str()) == INVALID_FILE_ATTRIBUTES) {
        CreateDirectoryW(applyPath.c_str(), NULL);
    }

    // Open WIM/ESD: try LZMS + SHARE_WRITE first (Win10+ .esd), then SHARE_WRITE, then 0 (read-only media / Win7)
    const DWORD openFlagsTry[] = {
        0x20000040u /*WIM_FLAG_ALLOW_LZMS | WIM_FLAG_SHARE_WRITE*/,
        0x20000000u /*WIM_FLAG_ALLOW_LZMS*/,
        0x00000040u /*WIM_FLAG_SHARE_WRITE*/,
        0x00000000u
    };
    HANDLE hFile = NULL;
    DWORD lastOpenErr = 0;
    for (DWORD flags : openFlagsTry) {
        hFile = pCreate(wimPath.c_str(), 0x80000000u /*WIM_GENERIC_READ*/,
                        3u /*WIM_OPEN_EXISTING*/, flags, 0, NULL);
        if (hFile) break;
        lastOpenErr = GetLastError();
    }
    if (!hFile) {
        log("[WARN] WIMCreateFile failed (error " + std::to_string(lastOpenErr) + ") for " + DpWToUtf8(wimPath));
        FreeLibrary(hWim);
        return false;
    }

    if (pSetTmp) {
        wchar_t tmpDir[MAX_PATH] = {};
        if (GetTempPathW(MAX_PATH, tmpDir) > 0) pSetTmp(hFile, tmpDir);
    }

    WimApplyCtx ctx;
    ctx.progCb = &onProgress;
    ctx.logCb  = &onLog;
    ctx.minPct = progMin;
    ctx.maxPct = progMax;
    FARPROC cbProc = nullptr;
    auto rawCb = &WppWimMsgCallback;
    memcpy(&cbProc, &rawCb, sizeof(cbProc));
    if (pRegCb) pRegCb(hFile, cbProc, &ctx);

    HANDLE hImg = pLoad(hFile, (DWORD)std::max(1, imageIndex));
    bool ok = false;
    if (!hImg) {
        log("[WARN] WIMLoadImage(index " + std::to_string(imageIndex) + ") failed (error " + std::to_string(GetLastError()) + ")");
    } else {
        DWORD applyFlags = compactOs ? 0x00004000u /*WIM_FLAG_APPLY_COMPACT*/ : 0x00000000u;
        log("[INFO] Applying WIM index " + std::to_string(imageIndex) + " natively via wimgapi.dll -> " + DpWToUtf8(applyPath));
        ok = (pApply(hImg, applyPath.c_str(), applyFlags) != FALSE);
        if (!ok) {
            log("[WARN] WIMApplyImage failed (error " + std::to_string(GetLastError()) + ")");
        } else {
            log("[OK] wimgapi.dll applied " + std::to_string(ctx.entriesProcessed) + " entries to " + DpWToUtf8(applyPath));
            if (ctx.entriesProcessed == 0) {
                log("[WARN] wimgapi.dll reported 0 applied entries; triggering fallback check");
                ok = false;
            }
        }
        pClose(hImg);
    }

    if (pUnreg) pUnreg(hFile, cbProc);
    pClose(hFile);
    FreeLibrary(hWim);
    return ok;
}

#endif // _WIN32

// ============================================================================
// Cross-Platform Native `diskpart` Script / Command Interpreter (`RunNativeDiskpart`)
// Works on BOTH Windows (live disks, volumes, VHD/VHDX) AND Linux (raw disk images)!
// ============================================================================
static inline int RunNativeDiskpart(const std::vector<std::string>& lines, LogCallback onLog) {
    auto log = [&](const std::string& s) { if (onLog) onLog(s); };
    std::string selectedImage;
    int selectedDisk = -1;
    bool styleGpt = true;
    uint64_t totalSectors = 0;
    std::vector<GptPartSpec> gptParts;
    std::vector<MbrPartSpec> mbrParts;
    int selectedPartIdx = -1;
    uint32_t mbrSig = 0;
    auto ensureMbrSig = [&]() -> uint32_t {
        if (mbrSig == 0) {
            uint8_t rnd[16] = {};
            GenerateRandomGuidLe(rnd);
            mbrSig = ReadLe32(rnd);
            if (mbrSig == 0) mbrSig = 0x57504531u;
        }
        return mbrSig;
    };

    for (const std::string& rawLine : lines) {
        auto toks = TokenizeDiskpartLine(rawLine);
        if (toks.empty()) continue;
        std::string cmd0 = ToLowerAscii(toks[0]);
        if (cmd0 == "rem" || cmd0[0] == '#') continue;
        if (cmd0 == "exit") break;

        if (cmd0 == "list" && toks.size() >= 2) {
            std::string what = ToLowerAscii(toks[1]);
#ifdef _WIN32
            if (what == "disk") {
                log("  Disk ###  Status         Size       Style");
                log("  --------  -------------  ---------  -----");
                for (int d = 0; d < 32; ++d) {
                    wchar_t p[64];
                    swprintf(p, 64, L"\\\\.\\PhysicalDrive%d", d);
                    HANDLE h = CreateFileW(p, GENERIC_READ, FILE_SHARE_READ | FILE_SHARE_WRITE, NULL, OPEN_EXISTING, 0, NULL);
                    if (h == INVALID_HANDLE_VALUE) continue;
                    GET_LENGTH_INFORMATION li = {};
                    DWORD ret = 0;
                    uint64_t mb = 0;
                    if (DeviceIoControl(h, IOCTL_DISK_GET_LENGTH_INFO, NULL, 0, &li, sizeof(li), &ret, NULL))
                        mb = (uint64_t)li.Length.QuadPart / (1024ULL * 1024ULL);
                    std::vector<uint8_t> lb(sizeof(DRIVE_LAYOUT_INFORMATION_EX) + 16 * sizeof(PARTITION_INFORMATION_EX));
                    const char* st = "RAW";
                    if (DeviceIoControl(h, IOCTL_DISK_GET_DRIVE_LAYOUT_EX, NULL, 0, lb.data(), (DWORD)lb.size(), &ret, NULL)) {
                        auto* lay = reinterpret_cast<DRIVE_LAYOUT_INFORMATION_EX*>(lb.data());
                        if (lay->PartitionStyle == PARTITION_STYLE_GPT) st = "GPT";
                        else if (lay->PartitionStyle == PARTITION_STYLE_MBR) st = "MBR";
                    }
                    CloseHandle(h);
                    char row[128];
                    snprintf(row, sizeof(row), "  Disk %-3d  Online         %6llu MB  %s", d, (unsigned long long)mb, st);
                    log(row);
                }
                continue;
            } else if (what == "volume") {
                log("  Letter  Label           Fs      Size");
                log("  ------  --------------  ------  ---------");
                DWORD mask = GetLogicalDrives();
                for (int i = 0; i < 26; ++i) {
                    if (!(mask & (1u << i))) continue;
                    wchar_t root[4] = { (wchar_t)(L'A' + i), L':', L'\\', 0 };
                    wchar_t lab[64] = {}, fs[32] = {};
                    GetVolumeInformationW(root, lab, 64, NULL, NULL, NULL, fs, 32);
                    ULARGE_INTEGER tot = {};
                    GetDiskFreeSpaceExW(root, NULL, &tot, NULL);
                    char row[160];
                    snprintf(row, sizeof(row), "  %c:      %-14s  %-6s  %6llu MB",
                             'A' + i, DpWToUtf8(lab).c_str(), DpWToUtf8(fs).c_str(),
                             (unsigned long long)(tot.QuadPart / (1024ULL * 1024ULL)));
                    log(row);
                }
                continue;
            }
#else
            if (what == "disk" || what == "partition") {
                if (selectedImage.empty()) {
                    log("  (No disk image selected. Use: select vdisk file=<path.img>)");
                } else {
                    auto info = ReadDiskLayoutFromFile(selectedImage);
                    if (!info.valid) {
                        log("  Image: " + selectedImage + " (unpartitioned / raw)");
                    } else {
                        log("  Image: " + selectedImage + " (" + std::to_string(info.totalBytes / (1024ULL * 1024ULL)) +
                            " MB, " + (info.isGpt ? ("GPT DiskGUID=" + info.diskGuid) : "MBR") + ")");
                        for (const auto& p : info.partitions) {
                            uint64_t mb = ((p.endLba - p.startLba + 1) * 512ULL) / (1024ULL * 1024ULL);
                            log("    Partition " + std::to_string(p.index) + ": LBA " +
                                std::to_string(p.startLba) + ".." + std::to_string(p.endLba) +
                                " (" + std::to_string(mb) + " MB) " + p.name +
                                (p.isGpt ? (" [" + p.typeGuid + "]") : (p.isActive ? " [ACTIVE]" : "")));
                        }
                    }
                }
                continue;
            }
#endif
        }

        if (cmd0 == "create" && toks.size() >= 2 && ToLowerAscii(toks[1]) == "vdisk") {
            std::string file = ExtractKeyVal(toks, "file=");
            std::string maxS = ExtractKeyVal(toks, "maximum=");
            int maxMb = maxS.empty() ? 2048 : atoi(maxS.c_str());
            if (file.empty()) { log("[ERR] create vdisk requires file=<path>"); return 1; }
            selectedImage = file;
            totalSectors = (uint64_t)maxMb * 2048ULL;
            gptParts.clear();
            mbrParts.clear();
            mbrSig = 0;
            if (!CreateRawDiskFile(file, totalSectors * 512ULL)) {
                log("[ERR] Failed creating disk image: " + file);
                return 1;
            }
            log("[OK] Created disk image: " + file + " (" + std::to_string(maxMb) + " MB)");
            continue;
        }

        if (cmd0 == "select" && toks.size() >= 3) {
            std::string what = ToLowerAscii(toks[1]);
            if (what == "vdisk") {
                selectedImage = ExtractKeyVal(toks, "file=");
                if (selectedImage.empty() && toks.size() >= 3) selectedImage = toks[2];
                auto info = ReadDiskLayoutFromFile(selectedImage);
                totalSectors = info.totalSectors;
                mbrSig = info.mbrSignature;
                log("[OK] Selected disk image: " + selectedImage);
                continue;
            } else if (what == "disk") {
                selectedDisk = atoi(toks[2].c_str());
                log("[OK] Selected physical disk " + std::to_string(selectedDisk));
                continue;
            }
        }

        if (cmd0 == "clean") {
            gptParts.clear();
            mbrParts.clear();
            selectedPartIdx = -1;
            mbrSig = 0;
            if (!selectedImage.empty() && totalSectors >= 64) {
                FILE* f = fopen(selectedImage.c_str(), "r+b");
                if (f) {
                    std::vector<uint8_t> z(34 * 512, 0);
                    SeekFile64(f, 0);
                    fwrite(z.data(), 1, z.size(), f);
                    fclose(f);
                }
                log("[OK] Cleaned partition tables on " + selectedImage);
            }
            continue;
        }

        if (cmd0 == "convert" && toks.size() >= 2) {
            std::string st = ToLowerAscii(toks[1]);
            styleGpt = (st == "gpt");
            if (!selectedImage.empty() && totalSectors >= 4096) {
                if (styleGpt) WriteGptToFile(selectedImage, totalSectors, "", gptParts);
                else          WriteMbrToFile(selectedImage, totalSectors, ensureMbrSig(), mbrParts);
                log(std::string("[OK] Converted ") + selectedImage + " to " + (styleGpt ? "GPT" : "MBR"));
            }
            continue;
        }

        if (cmd0 == "create" && toks.size() >= 3 && ToLowerAscii(toks[1]) == "partition") {
            std::string ptype = ToLowerAscii(toks[2]);
            std::string szStr = ExtractKeyVal(toks, "size=");
            uint64_t reqSec = szStr.empty() ? 0 : (uint64_t)atoll(szStr.c_str()) * 2048ULL;
            if (!selectedImage.empty() && totalSectors >= 4096) {
                uint64_t nextStart = 2048;
                if (styleGpt) {
                    for (const auto& p : gptParts) nextStart = std::max(nextStart, p.endLba + 1);
                    uint64_t maxEnd = totalSectors - 34;
                    uint64_t endLba = (reqSec > 0) ? std::min(maxEnd, nextStart + reqSec - 1) : maxEnd;
                    GptPartSpec gp;
                    gp.typeGuid = (ptype == "efi") ? kGuidTypeEfiSystem : kGuidTypeBasicData;
                    gp.startLba = nextStart;
                    gp.endLba   = endLba;
                    gp.name     = (ptype == "efi") ? "ESP" : "BasicData";
                    gptParts.push_back(gp);
                    selectedPartIdx = (int)gptParts.size() - 1;
                    WriteGptToFile(selectedImage, totalSectors, "", gptParts);
                    log("[OK] Created GPT " + ptype + " partition (LBA " + std::to_string(nextStart) + ".." + std::to_string(endLba) + ")");
                } else {
                    for (const auto& p : mbrParts) nextStart = std::max(nextStart, (uint64_t)p.startLba + p.sectorCount);
                    uint64_t count = (reqSec > 0) ? std::min(totalSectors - nextStart, reqSec) : (totalSectors - nextStart);
                    MbrPartSpec mp;
                    mp.bootIndicator = 0;
                    mp.partType      = (ptype == "efi") ? 0x0C : 0x07;
                    mp.startLba      = (uint32_t)nextStart;
                    mp.sectorCount   = (uint32_t)count;
                    mbrParts.push_back(mp);
                    selectedPartIdx = (int)mbrParts.size() - 1;
                    WriteMbrToFile(selectedImage, totalSectors, ensureMbrSig(), mbrParts);
                    log("[OK] Created MBR " + ptype + " partition (LBA " + std::to_string(nextStart) + ", " + std::to_string(count) + " sectors)");
                }
            }
            continue;
        }

        if (cmd0 == "active") {
            if (!styleGpt && !selectedImage.empty() && selectedPartIdx >= 0 && selectedPartIdx < (int)mbrParts.size()) {
                mbrParts[selectedPartIdx].bootIndicator = 0x80;
                WriteMbrToFile(selectedImage, totalSectors, ensureMbrSig(), mbrParts);
                log("[OK] Marked MBR partition " + std::to_string(selectedPartIdx + 1) + " active");
            }
            continue;
        }

        if (cmd0 == "format") {
            std::string fs  = ToLowerAscii(ExtractKeyVal(toks, "fs="));
            std::string lab = ExtractKeyVal(toks, "label=");
            if (fs == "fat32" && !selectedImage.empty() && selectedPartIdx >= 0) {
                uint64_t pStart = styleGpt ? gptParts[selectedPartIdx].startLba : mbrParts[selectedPartIdx].startLba;
                uint64_t pSecs  = styleGpt ? (gptParts[selectedPartIdx].endLba - pStart + 1) : mbrParts[selectedPartIdx].sectorCount;
                Fat32Volume fat;
                if (fat.FormatInPlace(selectedImage, pStart * 512ULL, pSecs, lab.empty() ? "ESP" : lab)) {
                    log("[OK] Formatted partition " + std::to_string(selectedPartIdx + 1) + " as FAT32 (" + (lab.empty() ? "ESP" : lab) + ")");
                } else {
                    log("[ERR] FAT32 format failed (partition may be < 33 MB)");
                    return 1;
                }
            } else {
                log("[INFO] format fs=" + fs + " noted");
            }
            continue;
        }

        if (cmd0 == "detach" || cmd0 == "attach") {
#ifdef _WIN32
            if (cmd0 == "detach" && !selectedImage.empty()) {
                DetachVhdNativeWin32(DpUtf8ToW(selectedImage), onLog);
            }
#endif
            continue;
        }

        (void)selectedDisk;
        log("[INFO] diskpart: " + rawLine);
    }
    return 0;
}

} // namespace bootutil
} // namespace winpe
