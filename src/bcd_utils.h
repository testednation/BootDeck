// bcd_utils.h - Pure C++17 Native Implementation of Windows `bcdboot` and `bcdedit`
// Works natively on Windows (Win32 Registry + Volume/Disk IOCTLs) and Linux (libhivex + GPT/MBR).
// Zero external bcdboot.exe / bcdedit.exe process spawns!
#pragma once

#include <stdint.h>
#include <stddef.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <ctype.h>
#include <string>
#include <vector>
#include <functional>
#include <algorithm>
#include "gpt_mbr.h"
#include "regf_hive.h"
#include "patcher_core.h"

#ifdef _WIN32
#ifndef WIN32_LEAN_AND_MEAN
#define WIN32_LEAN_AND_MEAN
#endif
#include <windows.h>
#include <winioctl.h>
#else
#include <hivex.h>
#include <sys/stat.h>
#endif

namespace winpe {
namespace bootutil {

// Well-known BCD Object GUIDs
static constexpr const char* kBcdGuidBootMgr     = "{9dea862c-5cdd-4e70-acc1-f32b344d4795}";
static constexpr const char* kBcdGuidGlobalSet   = "{7ea2e1ac-2e61-4728-aaa3-896d9d0a9f0e}";
static constexpr const char* kBcdGuidBootLdrSet  = "{6efb52bf-1766-41db-a6b3-0ee5eff72bd7}";
static constexpr const char* kBcdGuidDefaultOs   = "{7619dcc9-fafe-11d9-b411-000476eba25f}";
static constexpr const char* kBcdGuidEmsSet      = "{0ce4991b-e6b3-4b16-b23c-5e0d9250e5d9}";
static constexpr const char* kBcdGuidDbgSet      = "{4636856e-540f-4170-a130-a84776f4c654}";
static constexpr const char* kBcdGuidBadMem      = "{5189b25c-5558-4bf2-bca4-289b11bd29e2}";
static constexpr const char* kBcdGuidRamdiskOpt  = "{ae5534e0-a924-466c-b836-758539a3ee3a}";

// BCD Device Geometry descriptor (GPT or MBR)
struct BcdPartitionLocator {
    bool        valid        = false;
    bool        isGpt        = true;
    std::string diskGuid;       // GPT Disk GUID
    std::string partGuid;       // GPT Partition Unique GUID
    uint32_t    mbrSignature = 0; // MBR 32-bit Disk Signature
    uint64_t    partOffset   = 0; // MBR Partition Byte Offset (startLba * 512)
};

// Build 88-byte GPT Partition BCD Device Element
static inline std::vector<uint8_t> BuildGptBcdDevice(const std::string& diskGuid, const std::string& partGuid) {
    std::vector<uint8_t> buf(88, 0);
    WriteLe32(buf.data() + 16, 6u);    // DeviceType = Partition (6)
    WriteLe64(buf.data() + 24, 0x48u); // DataSize = 72 bytes
    ParseGuidLe(partGuid.c_str(), buf.data() + 32);
    WriteLe32(buf.data() + 52, 0u);    // PartitionType = 0 (GPT)
    ParseGuidLe(diskGuid.c_str(), buf.data() + 56);
    return buf;
}

// Build 88-byte MBR Partition BCD Device Element
static inline std::vector<uint8_t> BuildMbrBcdDevice(uint32_t mbrSignature, uint64_t partByteOffset) {
    std::vector<uint8_t> buf(88, 0);
    WriteLe32(buf.data() + 16, 6u);    // DeviceType = Partition (6)
    WriteLe64(buf.data() + 24, 0x48u); // DataSize = 72 bytes
    WriteLe64(buf.data() + 32, partByteOffset);
    WriteLe32(buf.data() + 52, 1u);    // PartitionType = 1 (MBR)
    WriteLe32(buf.data() + 56, mbrSignature);
    return buf;
}

// Build 32-byte Boot Device ("device=boot") BCD Element
static inline std::vector<uint8_t> BuildBootBcdDevice() {
    std::vector<uint8_t> buf(32, 0);
    WriteLe32(buf.data() + 16, 5u); // DeviceType = Boot (5)
    return buf;
}

static inline std::vector<uint8_t> BuildBcdDeviceFromLocator(const BcdPartitionLocator& loc) {
    if (!loc.valid) return BuildBootBcdDevice();
    if (loc.isGpt)  return BuildGptBcdDevice(loc.diskGuid, loc.partGuid);
    return BuildMbrBcdDevice(loc.mbrSignature, loc.partOffset);
}

// Helper: fill the 72-byte QualifiedPartitionData block inside RAMDisk or VHD device elements
static inline void WriteQualifiedPartition72(uint8_t* dst72, const BcdPartitionLocator& loc) {
    memset(dst72, 0, 72);
    if (!loc.valid) {
        // Fallback: Boot partition (DeviceType = 5)
        WriteLe32(dst72 + 0, 5u);
        WriteLe64(dst72 + 8, 0x48u);
        return;
    }
    WriteLe32(dst72 + 0, 6u);    // DeviceType = Partition (6)
    WriteLe64(dst72 + 8, 0x48u); // Size = 72 bytes
    if (loc.isGpt) {
        ParseGuidLe(loc.partGuid.c_str(), dst72 + 16);
        WriteLe32(dst72 + 36, 0u); // GPT = 0
        ParseGuidLe(loc.diskGuid.c_str(), dst72 + 40);
    } else {
        WriteLe64(dst72 + 16, loc.partOffset);
        WriteLe32(dst72 + 36, 1u); // MBR = 1
        WriteLe32(dst72 + 40, loc.mbrSignature);
    }
}

static inline std::string NormalizeBcdFilePath(const std::string& p) {
    std::string r = p;
    for (char& c : r) if (c == '/') c = '\\';
    // Strip leading drive letter "E:" if user typed full path like "E:\sources\boot.wim"
    if (r.size() >= 2 && r[1] == ':') r = r.substr(2);
    if (r.empty() || r[0] != '\\') r = "\\" + r;
    return r;
}

// Build authentic Microsoft BCD WIM/ISO RAMDisk Device Element:
//   ramdisk=[GPT/MBR]\sources\boot.wim,{ramdiskoptions}
// Exact byte layout verified against Windows Boot Manager (bootmgfw.efi / bootmgr).
static inline std::vector<uint8_t> BuildRamdiskBcdDevice(
    const BcdPartitionLocator& hostLoc,
    const std::string& wimPathUtf8,
    const std::string& ramdiskOptGuid = kBcdGuidRamdiskOpt)
{
    std::string normPath = NormalizeBcdFilePath(wimPathUtf8);
    size_t pathBytes = (normPath.size() + 1) * 2;
    size_t totalLen  = 0x8C + pathBytes;
    std::vector<uint8_t> buf(totalLen, 0);

    ParseGuidLe(ramdiskOptGuid.c_str(), buf.data() + 0x00); // {ramdiskoptions}
    WriteLe32(buf.data() + 0x10, 0u);                       // DeviceType = BlockIo (0)
    WriteLe32(buf.data() + 0x14, 1u);                       // Flags = 1
    WriteLe64(buf.data() + 0x18, (uint64_t)(0x7C + pathBytes));
    WriteLe32(buf.data() + 0x20, 3u);                       // BlockIoType = 3 (RAMDisk)
    WriteLe64(buf.data() + 0x2C, (uint64_t)(0x68 + pathBytes));
    WriteLe32(buf.data() + 0x34, 5u);                       // Inner File DeviceType = 5
    WriteLe32(buf.data() + 0x38, 1u);                       // Flags = 1
    WriteLe32(buf.data() + 0x3C, (uint32_t)(0x54 + pathBytes));
    WriteLe32(buf.data() + 0x40, 5u);                       // Source = 5
    WriteQualifiedPartition72(buf.data() + 0x44, hostLoc);  // 0x44..0x8B (72 bytes)
    for (size_t i = 0; i < normPath.size(); ++i) {
        WriteLe16(buf.data() + 0x8C + i * 2, (uint16_t)(uint8_t)normPath[i]);
    }
    return buf;
}

// Build authentic Microsoft BCD Native VHD/VHDX Boot Device Element:
//   vhd=[GPT/MBR]\Windows11.vhdx
// Exact byte layout verified against Windows Boot Manager (EasyBCD / BOOTICE / bcdedit).
static inline std::vector<uint8_t> BuildVhdBcdDevice(
    const BcdPartitionLocator& hostLoc,
    const std::string& vhdPathUtf8)
{
    std::string normPath = NormalizeBcdFilePath(vhdPathUtf8);
    size_t pathBytes = (normPath.size() + 1) * 2;
    size_t totalLen  = 0xBE + pathBytes;
    std::vector<uint8_t> buf(totalLen, 0);

    WriteLe32(buf.data() + 0x10, 8u);                       // DeviceType = 8 (LocateEx / VHD)
    WriteLe64(buf.data() + 0x18, (uint64_t)(0xAE + pathBytes));
    WriteLe32(buf.data() + 0x20, 0u);                       // LocateType = 0
    WriteLe32(buf.data() + 0x24, 0x12000002u);              // BcdLibraryString_ApplicationPath
    WriteLe64(buf.data() + 0x28, 0x1Eu);                    // Locate header size = 30 bytes
    WriteLe64(buf.data() + 0x36, (uint64_t)(0x90 + pathBytes));
    WriteLe32(buf.data() + 0x3E, 6u);                       // BlockIoType = 6 (VirtualHardDisk)
    WriteLe64(buf.data() + 0x5E, (uint64_t)(0x68 + pathBytes));
    WriteLe32(buf.data() + 0x66, 5u);                       // Inner File DeviceType = 5
    WriteLe32(buf.data() + 0x6A, 1u);                       // Flags = 1
    WriteLe32(buf.data() + 0x6E, (uint32_t)(0x54 + pathBytes));
    WriteLe32(buf.data() + 0x72, 5u);                       // Source = 5
    WriteQualifiedPartition72(buf.data() + 0x76, hostLoc);  // 0x76..0xBD (72 bytes)
    for (size_t i = 0; i < normPath.size(); ++i) {
        WriteLe16(buf.data() + 0xBE + i * 2, (uint16_t)(uint8_t)normPath[i]);
    }
    return buf;
}

static inline std::string ReadUtf16LeAscii(const uint8_t* p, size_t maxBytes) {
    std::string out;
    for (size_t i = 0; i + 1 < maxBytes; i += 2) {
        uint16_t ch = ReadLe16(p + i);
        if (ch == 0) break;
        out.push_back((ch < 128) ? (char)ch : '?');
    }
    return out;
}

static inline std::string DescribeBcdDeviceBytes(const uint8_t* data, size_t len) {
    if (!data || len < 20) return "(invalid device)";
    uint32_t devType = ReadLe32(data + 16);
    if (devType == 5) return "boot";
    if (devType == 0 && len >= 0x8E && ReadLe32(data + 0x20) == 3u) {
        std::string wimPath = ReadUtf16LeAscii(data + 0x8C, len - 0x8C);
        return "ramdisk=[host]" + wimPath + ",{ramdiskoptions}";
    }
    if (devType == 8) {
        if (len >= 0xC0 && ReadLe32(data + 0x3E) == 6u) {
            std::string vhdPath = ReadUtf16LeAscii(data + 0xBE, len - 0xBE);
            return "vhd=[host]" + vhdPath;
        }
        return "locate";
    }
    if (devType == 6 && len >= 72) {
        uint32_t ptype = ReadLe32(data + 52);
        if (ptype == 0) {
            return "partition=GPT(disk=" + FormatGuidLe(data + 56) + ", part=" + FormatGuidLe(data + 32) + ")";
        } else if (ptype == 1) {
            char b[128];
            snprintf(b, sizeof(b), "partition=MBR(sig=0x%08X, offset=0x%llX)",
                     ReadLe32(data + 56), (unsigned long long)ReadLe64(data + 32));
            return std::string(b);
        }
    }
    char b[64];
    snprintf(b, sizeof(b), "binary(type=%u, %zu bytes)", devType, len);
    return std::string(b);
}

// Element property mapping (friendly name <-> 8-hex-digit BCD Element ID)
// Covers complete EasyBCD, BOOTICE, and Microsoft bcdedit element set.
struct BcdElementDef {
    const char* name;
    const char* hexId;
    uint8_t     fmt; // 1=Device, 2=String, 3=Object, 4=ObjectList, 5=Integer, 6=Boolean
};

static inline const std::vector<BcdElementDef>& GetBcdElementTable() {
    static const std::vector<BcdElementDef> kTable = {
        { "device",                 "11000001", 1 },
        { "path",                   "12000002", 2 },
        { "description",            "12000004", 2 },
        { "locale",                 "12000005", 2 },
        { "inherit",                "14000006", 4 },
        { "truncatememory",         "15000007", 5 },
        { "graphicsresolution",     "15000052", 5 },
        { "recoveryenabled",        "16000009", 6 },
        { "isolatedcontext",        "16000010", 6 },
        { "bootems",                "16000020", 6 },
        { "graphicsmodedisabled",   "16000046", 6 },
        { "nointegritychecks",      "16000048", 6 },
        { "testsigning",            "16000049", 6 },
        { "highestmode",            "16000054", 6 },
        { "flightsigning",          "1600007e", 6 },
        { "osdevice",               "21000001", 1 },
        { "systemroot",             "22000002", 2 },
        { "default",                "23000003", 3 },
        { "displayorder",           "24000001", 4 },
        { "bootsequence",           "24000002", 4 },
        { "timeout",                "25000004", 5 },
        { "nx",                     "25000020", 5 },
        { "pae",                    "25000021", 5 },
        { "safeboot",               "25000080", 5 },
        { "bootmenupolicy",         "250000c2", 5 },
        { "hypervisorlaunchtype",   "250000f0", 5 },
        { "detecthal",              "26000010", 6 },
        { "displaybootmenu",        "26000020", 6 },
        { "winpe",                  "26000022", 6 },
        { "safebootalternateshell", "26000081", 6 },
        { "sos",                    "26000090", 6 },
        { "bootlog",                "26000091", 6 },
        { "debug",                  "260000a0", 6 },
        { "ems",                    "260000b0", 6 },
        { "optionsedit",            "260000c4", 6 },
        { "ramdisksdidevice",       "31000003", 1 },
        { "ramdisksdipath",         "32000004", 2 },
        { "ramdiskexportascd",      "36000006", 6 },
    };
    return kTable;
}

static inline std::string BcdElementIdToName(const std::string& hexId) {
    std::string lo = ToLowerAscii(hexId);
    for (const auto& e : GetBcdElementTable()) {
        if (lo == e.hexId) return e.name;
    }
    return "custom:" + lo;
}

static inline bool ResolveBcdElement(const std::string& propNameOrHex, std::string& outHex, uint8_t& outFmt) {
    std::string lo = ToLowerAscii(propNameOrHex);
    for (const auto& e : GetBcdElementTable()) {
        if (lo == e.name || lo == e.hexId) {
            outHex = e.hexId;
            outFmt = e.fmt;
            return true;
        }
    }
    // Raw 8-hex-digit element ID (e.g. 26000022)
    if (lo.size() == 8) {
        bool allHex = true;
        for (char c : lo) if (!isxdigit((unsigned char)c)) { allHex = false; break; }
        if (allHex) {
            outHex = lo;
            char f = lo[1]; // second hex nibble is BCD element format (1..7)
            outFmt = (f >= '1' && f <= '7') ? (uint8_t)(f - '0') : 2;
            return true;
        }
    }
    return false;
}

static inline std::string BcdGuidFriendlyAlias(const std::string& guid) {
    std::string lo = ToLowerAscii(guid);
    if (lo == kBcdGuidBootMgr)    return "{bootmgr}";
    if (lo == kBcdGuidGlobalSet)  return "{globalsettings}";
    if (lo == kBcdGuidBootLdrSet) return "{bootloadersettings}";
    if (lo == kBcdGuidEmsSet)     return "{emssettings}";
    if (lo == kBcdGuidDbgSet)     return "{dbgsettings}";
    if (lo == kBcdGuidBadMem)     return "{badmemory}";
    if (lo == kBcdGuidRamdiskOpt) return "{ramdiskoptions}";
    return lo;
}

#ifdef _WIN32
// Query live Windows partition GPT GUID or MBR Signature+Offset via Win32 IOCTLs!
static inline BcdPartitionLocator QueryWin32VolumeLocator(const std::wstring& driveOrPath) {
    BcdPartitionLocator loc;
    if (driveOrPath.size() < 2 || driveOrPath[1] != L':') return loc;
    wchar_t volDev[16];
    swprintf(volDev, 16, L"\\\\.\\%c:", driveOrPath[0]);
    HANDLE hVol = CreateFileW(volDev, 0, FILE_SHARE_READ | FILE_SHARE_WRITE, NULL, OPEN_EXISTING, 0, NULL);
    if (hVol == INVALID_HANDLE_VALUE) {
        hVol = CreateFileW(volDev, GENERIC_READ, FILE_SHARE_READ | FILE_SHARE_WRITE, NULL, OPEN_EXISTING, 0, NULL);
        if (hVol == INVALID_HANDLE_VALUE) return loc;
    }

    VOLUME_DISK_EXTENTS vde = {};
    DWORD ret = 0;
    if (!DeviceIoControl(hVol, IOCTL_VOLUME_GET_VOLUME_DISK_EXTENTS, NULL, 0, &vde, sizeof(vde), &ret, NULL) ||
        vde.NumberOfDiskExtents < 1) {
        CloseHandle(hVol);
        return loc;
    }
    DWORD diskNum = vde.Extents[0].DiskNumber;
    uint64_t partOff = (uint64_t)vde.Extents[0].StartingOffset.QuadPart;
    CloseHandle(hVol);

    wchar_t physDev[64];
    swprintf(physDev, 64, L"\\\\.\\PhysicalDrive%lu", (unsigned long)diskNum);
    HANDLE hDisk = CreateFileW(physDev, GENERIC_READ, FILE_SHARE_READ | FILE_SHARE_WRITE, NULL, OPEN_EXISTING, 0, NULL);
    if (hDisk == INVALID_HANDLE_VALUE) return loc;

    std::vector<uint8_t> layBuf(sizeof(DRIVE_LAYOUT_INFORMATION_EX) + 128 * sizeof(PARTITION_INFORMATION_EX));
    if (DeviceIoControl(hDisk, IOCTL_DISK_GET_DRIVE_LAYOUT_EX, NULL, 0,
                        layBuf.data(), (DWORD)layBuf.size(), &ret, NULL)) {
        const auto* lay = reinterpret_cast<const DRIVE_LAYOUT_INFORMATION_EX*>(layBuf.data());
        if (lay->PartitionStyle == PARTITION_STYLE_GPT) {
            loc.isGpt = true;
            uint8_t dg[16];
            memcpy(dg, &lay->Gpt.DiskId, 16);
            loc.diskGuid = FormatGuidLe(dg, false);
            for (DWORD i = 0; i < lay->PartitionCount; ++i) {
                const auto& pe = lay->PartitionEntry[i];
                if ((uint64_t)pe.StartingOffset.QuadPart == partOff && pe.PartitionLength.QuadPart > 0) {
                    uint8_t pg[16];
                    memcpy(pg, &pe.Gpt.PartitionId, 16);
                    loc.partGuid = FormatGuidLe(pg, false);
                    loc.partOffset = partOff;
                    loc.valid = true;
                    break;
                }
            }
        } else if (lay->PartitionStyle == PARTITION_STYLE_MBR) {
            loc.isGpt = false;
            loc.mbrSignature = lay->Mbr.Signature;
            loc.partOffset = partOff;
            loc.valid = true;
        }
    }
    CloseHandle(hDisk);
    return loc;
}
#endif

// ============================================================================
// Cross-Platform Native BCD Store Editor (`BcdStore`)
// - On Windows: loads hive directly with RegLoadKeyW / RegSetValueExW / RegUnLoadKeyW
// - On Linux:   edits hive directly with libhivex
// ============================================================================
class BcdStore {
public:
    BcdStore() = default;
    ~BcdStore() { Close(); }

    bool Open(const std::string& path, bool writeMode = true) {
        Close();
        m_path = path;
        m_write = writeMode;
#ifdef _WIN32
        EnableBackupRestorePrivs();
        // Unique mount key name so concurrent calls never collide
        static unsigned s_seq = 1;
        wchar_t keyName[64];
        swprintf(keyName, 64, L"WPP_BCD_%lu_%u", (unsigned long)GetCurrentProcessId(), s_seq++);
        m_mountNameW = keyName;
        m_pathW = Utf8ToW(path);
        RegUnLoadKeyW(HKEY_LOCAL_MACHINE, m_mountNameW.c_str());
        LONG rc = RegLoadKeyW(HKEY_LOCAL_MACHINE, m_mountNameW.c_str(), m_pathW.c_str());
        if (rc != ERROR_SUCCESS) return false;
        rc = RegOpenKeyExW(HKEY_LOCAL_MACHINE, m_mountNameW.c_str(), 0,
                           writeMode ? KEY_ALL_ACCESS : KEY_READ, &m_hRoot);
        if (rc != ERROR_SUCCESS) {
            RegUnLoadKeyW(HKEY_LOCAL_MACHINE, m_mountNameW.c_str());
            return false;
        }
        m_open = true;
        return true;
#else
        m_hive = hivex_open(path.c_str(), writeMode ? HIVEX_OPEN_WRITE : 0);
        if (!m_hive) return false;
        m_open = true;
        return true;
#endif
    }

    bool CommitAndClose() {
        if (!m_open) return true;
        bool ok = true;
#ifdef _WIN32
        if (m_hRoot) {
            if (m_write) RegFlushKey(m_hRoot);
            RegCloseKey(m_hRoot);
            m_hRoot = NULL;
        }
        RegUnLoadKeyW(HKEY_LOCAL_MACHINE, m_mountNameW.c_str());
#else
        if (m_hive) {
            if (m_write) ok = (hivex_commit(m_hive, nullptr, 0) == 0);
            hivex_close(m_hive);
            m_hive = nullptr;
        }
#endif
        m_open = false;
        return ok;
    }

    void Close() {
        if (!m_open) return;
#ifdef _WIN32
        if (m_hRoot) { RegCloseKey(m_hRoot); m_hRoot = NULL; }
        RegUnLoadKeyW(HKEY_LOCAL_MACHINE, m_mountNameW.c_str());
#else
        if (m_hive) { hivex_close(m_hive); m_hive = nullptr; }
#endif
        m_open = false;
    }

    bool EnsureObject(const std::string& guid, uint32_t objType) {
        std::string g = NormalizeGuidBraced(guid);
        return SetDword("Objects\\" + g + "\\Description", "Type", objType);
    }

    bool SetElementBinary(const std::string& guid, const std::string& elemHex, const uint8_t* data, size_t len) {
        std::string g = NormalizeGuidBraced(guid);
        return SetBinary("Objects\\" + g + "\\Elements\\" + elemHex, "Element", data, len);
    }

    bool SetElementSz(const std::string& guid, const std::string& elemHex, const std::string& val) {
        std::string g = NormalizeGuidBraced(guid);
        return SetSz("Objects\\" + g + "\\Elements\\" + elemHex, "Element", val);
    }

    bool SetElementMultiSz(const std::string& guid, const std::string& elemHex, const std::vector<std::string>& vals) {
        std::string g = NormalizeGuidBraced(guid);
        return SetMultiSz("Objects\\" + g + "\\Elements\\" + elemHex, "Element", vals);
    }

    bool SetElementBool(const std::string& guid, const std::string& elemHex, bool b) {
        uint8_t v = b ? 1 : 0;
        return SetElementBinary(guid, elemHex, &v, 1);
    }

    bool SetElementInt64(const std::string& guid, const std::string& elemHex, uint64_t v) {
        uint8_t b[8];
        WriteLe64(b, v);
        return SetElementBinary(guid, elemHex, b, 8);
    }

    bool DeleteElement(const std::string& guid, const std::string& elemHex) {
        std::string g = NormalizeGuidBraced(guid);
        return DeleteSubKey("Objects\\" + g + "\\Elements\\" + elemHex);
    }

    bool DeleteObject(const std::string& guid) {
        std::string g = NormalizeGuidBraced(guid);
        return DeleteSubKey("Objects\\" + g);
    }

    // Resolve "{default}" or "{bootmgr}" to concrete GUID inside this BCD store
    std::string ResolveObjectAlias(const std::string& id) {
        std::string lo = ToLowerAscii(id);
        if (lo == "{bootmgr}")            return kBcdGuidBootMgr;
        if (lo == "{globalsettings}")     return kBcdGuidGlobalSet;
        if (lo == "{bootloadersettings}") return kBcdGuidBootLdrSet;
        if (lo == "{emssettings}" || lo == "{ems}") return kBcdGuidEmsSet;
        if (lo == "{dbgsettings}")        return kBcdGuidDbgSet;
        if (lo == "{badmemory}")          return kBcdGuidBadMem;
        if (lo == "{ramdiskoptions}")     return kBcdGuidRamdiskOpt;
        if (lo == "{default}" || lo == "{current}") {
            std::string def = ReadSz(std::string("Objects\\") + kBcdGuidBootMgr + "\\Elements\\23000003", "Element");
            if (!def.empty()) return NormalizeGuidBraced(def);
            return kBcdGuidDefaultOs;
        }
        return NormalizeGuidBraced(lo);
    }

    // ---- EasyBCD & BOOTICE Structured Inspection & Menu Management ----
    struct EntrySummary {
        std::string guid;
        std::string description;
        std::string deviceDesc;
        std::string loaderPath;
        std::string entryKind; // "Windows", "WinPE", "VHDX", "WIM RAMDisk"
        bool        isDefault         = false;
        bool        isWinPe           = false;
        bool        legacyMenu        = false;
        bool        noIntegrityChecks = false;
        bool        testSigning       = false;
        bool        detectHal         = false;
        bool        safeBoot          = false;
    };

    std::string ReadElementSz(const std::string& guid, const std::string& elemHex) {
        std::string g = NormalizeGuidBraced(guid);
        return ReadSz("Objects\\" + g + "\\Elements\\" + elemHex, "Element");
    }

    std::vector<std::string> ReadElementMultiSz(const std::string& guid, const std::string& elemHex) {
        std::string g = NormalizeGuidBraced(guid);
        return ReadMultiSz("Objects\\" + g + "\\Elements\\" + elemHex, "Element");
    }

    std::vector<uint8_t> ReadElementBinary(const std::string& guid, const std::string& elemHex) {
        std::string g = NormalizeGuidBraced(guid);
        return ReadBinary("Objects\\" + g + "\\Elements\\" + elemHex, "Element");
    }

    bool ReadElementBool(const std::string& guid, const std::string& elemHex, bool defVal = false) {
        auto b = ReadElementBinary(guid, elemHex);
        if (b.empty()) return defVal;
        return b[0] != 0;
    }

    uint64_t ReadElementInt64(const std::string& guid, const std::string& elemHex, uint64_t defVal = 0) {
        auto b = ReadElementBinary(guid, elemHex);
        if (b.size() < 8) return defVal;
        return ReadLe64(b.data());
    }

    bool HasElement(const std::string& guid, const std::string& elemHex) {
        std::string g = NormalizeGuidBraced(guid);
        auto keys = ListSubKeys("Objects\\" + g + "\\Elements");
        std::string lo = ToLowerAscii(elemHex);
        for (const auto& k : keys) if (ToLowerAscii(k) == lo) return true;
        return false;
    }

    std::string GetDefaultGuid() {
        std::string def = ReadElementSz(kBcdGuidBootMgr, "23000003");
        return def.empty() ? "" : NormalizeGuidBraced(def);
    }

    uint64_t GetTimeoutSec() {
        return ReadElementInt64(kBcdGuidBootMgr, "25000004", 0);
    }

    bool GetDisplayBootMenu() {
        return ReadElementBool(kBcdGuidBootMgr, "26000020", true);
    }

    std::vector<std::string> GetDisplayOrder() {
        auto raw = ReadElementMultiSz(kBcdGuidBootMgr, "24000001");
        std::vector<std::string> out;
        for (const auto& s : raw) {
            if (s.empty()) continue;
            std::string g = NormalizeGuidBraced(s);
            if (std::find(out.begin(), out.end(), g) == out.end()) out.push_back(g);
        }
        return out;
    }

    std::vector<EntrySummary> ListBootEntries() {
        std::vector<EntrySummary> out;
        std::string defGuid = GetDefaultGuid();
        auto order = GetDisplayOrder();
        auto allObjs = ListSubKeys("Objects");

        // Build ordered GUID list: displayorder first, then any remaining OS loader objects
        std::vector<std::string> ordered;
        auto existsInStore = [&](const std::string& targetLo) -> bool {
            for (const auto& o : allObjs) if (ToLowerAscii(o) == targetLo) return true;
            return false;
        };
        for (const auto& g : order) {
            if (existsInStore(g)) ordered.push_back(g);
        }
        for (const auto& o : allObjs) {
            std::string lo = ToLowerAscii(o);
            if (std::find(ordered.begin(), ordered.end(), lo) != ordered.end()) continue;
            uint32_t t = ReadDword("Objects\\" + o + "\\Description", "Type");
            if (t == 0x10200003u || t == 0x10200005u) ordered.push_back(lo);
        }

        for (const auto& g : ordered) {
            EntrySummary e;
            e.guid              = g;
            e.description       = ReadElementSz(g, "12000004");
            if (e.description.empty()) e.description = "(Untitled Boot Entry)";
            e.loaderPath        = ReadElementSz(g, "12000002");
            auto devRaw         = ReadElementBinary(g, "11000001");
            e.deviceDesc        = devRaw.empty() ? "(not set)" : DescribeBcdDeviceBytes(devRaw.data(), devRaw.size());
            e.isDefault         = (g == defGuid);
            e.isWinPe           = ReadElementBool(g, "26000022", false);
            e.legacyMenu        = HasElement(g, "250000c2") ? (ReadElementInt64(g, "250000c2", 1) == 0) : false;
            e.noIntegrityChecks = ReadElementBool(g, "16000048", false);
            e.testSigning       = ReadElementBool(g, "16000049", false);
            e.detectHal         = ReadElementBool(g, "26000010", false);
            e.safeBoot          = HasElement(g, "25000080");

            if (e.deviceDesc.rfind("vhd=", 0) == 0)          e.entryKind = "VHDX";
            else if (e.deviceDesc.rfind("ramdisk=", 0) == 0) e.entryKind = "WIM RAMDisk";
            else if (e.isWinPe)                              e.entryKind = "WinPE";
            else                                             e.entryKind = "Windows";
            out.push_back(std::move(e));
        }
        return out;
    }

    void EnsureBootMgrAndSettings(bool isUefi = true) {
        if (ReadDword(std::string("Objects\\") + kBcdGuidBootMgr + "\\Description", "Type") == 0) {
            EnsureObject(kBcdGuidBootMgr, 0x10100002u);
            auto bootDev = BuildBootBcdDevice();
            SetElementBinary(kBcdGuidBootMgr, "11000001", bootDev.data(), bootDev.size());
            SetElementSz(kBcdGuidBootMgr, "12000002", isUefi ? "\\EFI\\Microsoft\\Boot\\bootmgfw.efi" : "\\bootmgr");
            SetElementSz(kBcdGuidBootMgr, "12000004", "Windows Boot Manager");
            SetElementSz(kBcdGuidBootMgr, "12000005", "en-US");
            SetElementMultiSz(kBcdGuidBootMgr, "14000006", { kBcdGuidGlobalSet });
            SetElementInt64(kBcdGuidBootMgr, "25000004", 10u);
        }
        EnsureObject(kBcdGuidGlobalSet, 0x20100000u);
        SetElementMultiSz(kBcdGuidGlobalSet, "14000006", { kBcdGuidDbgSet, kBcdGuidEmsSet, kBcdGuidBadMem });
        EnsureObject(kBcdGuidBootLdrSet, 0x20200003u);
        SetElementMultiSz(kBcdGuidBootLdrSet, "14000006", { kBcdGuidGlobalSet });
        EnsureObject(kBcdGuidDbgSet, 0x20100000u);
        EnsureObject(kBcdGuidEmsSet, 0x20100000u);
        EnsureObject(kBcdGuidBadMem, 0x20100000u);
    }

    bool AppendToDisplayOrder(const std::string& guid, bool makeDefault) {
        std::string g = NormalizeGuidBraced(guid);
        auto order = GetDisplayOrder();
        if (std::find(order.begin(), order.end(), g) == order.end()) {
            order.push_back(g);
        }
        bool ok = SetElementMultiSz(kBcdGuidBootMgr, "24000001", order);
        if (makeDefault || GetDefaultGuid().empty()) {
            ok = SetElementSz(kBcdGuidBootMgr, "23000003", g) && ok;
        }
        // When multiple boot entries exist, ensure menu shows cleanly (EasyBCD behavior)
        if (order.size() > 1 && GetTimeoutSec() == 0) {
            SetElementInt64(kBcdGuidBootMgr, "25000004", 10u);
            SetElementBool(kBcdGuidBootMgr, "26000020", true);
        }
        return ok;
    }

    // EasyBCD / BOOTICE: Add standard Windows OS or Flat-Boot WinPE entry
    std::string AddWindowsOrWinPeEntry(
        const std::string& description,
        const BcdPartitionLocator& osLoc,
        bool isUefi,
        bool isWinPe,
        bool makeDefault,
        const std::string& systemRoot = "\\Windows")
    {
        EnsureBootMgrAndSettings(isUefi);
        uint8_t rawG[16];
        GenerateRandomGuidLe(rawG);
        std::string g = FormatGuidLe(rawG, true);

        auto osDev = BuildBcdDeviceFromLocator(osLoc);
        std::string loader = isUefi ? "\\Windows\\System32\\winload.efi" : "\\Windows\\System32\\winload.exe";

        EnsureObject(g, 0x10200003u);
        SetElementBinary(g, "11000001", osDev.data(), osDev.size());
        SetElementBinary(g, "21000001", osDev.data(), osDev.size());
        SetElementSz(g, "12000002", loader);
        SetElementSz(g, "12000004", description.empty() ? (isWinPe ? "Windows PE (Disk)" : "Windows OS") : description);
        SetElementSz(g, "12000005", "en-US");
        SetElementMultiSz(g, "14000006", { kBcdGuidBootLdrSet });
        SetElementSz(g, "22000002", systemRoot);
        SetElementInt64(g, "25000020", 0u); // nx = OptIn
        SetElementBool(g, "26000010", isWinPe); // detecthal
        if (isWinPe) {
            SetElementBool(g, "26000022", true); // winpe=yes
            SetElementBool(g, "16000048", true); // nointegritychecks
            SetElementBool(g, "16000049", true); // testsigning
        }
        AppendToDisplayOrder(g, makeDefault);
        return g;
    }

    // EasyBCD / BOOTICE: Add Native VHD / VHDX Boot entry (vhd=[host]\disk.vhdx)
    std::string AddVhdBootEntry(
        const std::string& description,
        const BcdPartitionLocator& hostLoc,
        const std::string& vhdPath,
        bool isUefi,
        bool makeDefault)
    {
        EnsureBootMgrAndSettings(isUefi);
        uint8_t rawG[16];
        GenerateRandomGuidLe(rawG);
        std::string g = FormatGuidLe(rawG, true);

        auto vhdDev = BuildVhdBcdDevice(hostLoc, vhdPath);
        std::string loader = isUefi ? "\\Windows\\System32\\winload.efi" : "\\Windows\\System32\\winload.exe";

        EnsureObject(g, 0x10200003u);
        SetElementBinary(g, "11000001", vhdDev.data(), vhdDev.size());
        SetElementBinary(g, "21000001", vhdDev.data(), vhdDev.size());
        SetElementSz(g, "12000002", loader);
        SetElementSz(g, "12000004", description.empty() ? "Windows VHDX Native Boot" : description);
        SetElementSz(g, "12000005", "en-US");
        SetElementMultiSz(g, "14000006", { kBcdGuidBootLdrSet });
        SetElementSz(g, "22000002", "\\Windows");
        SetElementInt64(g, "25000020", 0u);
        SetElementBool(g, "26000010", true); // detecthal=yes (critical for portable VHDX!)
        AppendToDisplayOrder(g, makeDefault);
        return g;
    }

    // EasyBCD / BOOTICE: Add WIM RAMDisk Boot entry (ramdisk=[host]\boot.wim,{ramdiskoptions})
    std::string AddWimRamdiskBootEntry(
        const std::string& description,
        const BcdPartitionLocator& hostLoc,
        const std::string& wimPath,
        const std::string& sdiPath,
        bool isUefi,
        bool makeDefault)
    {
        EnsureBootMgrAndSettings(isUefi);
        // Ensure {ramdiskoptions} device object exists with SDI host device & path
        auto hostDev = BuildBcdDeviceFromLocator(hostLoc);
        EnsureObject(kBcdGuidRamdiskOpt, 0x30000000u);
        SetElementSz(kBcdGuidRamdiskOpt, "12000004", "Ramdisk Options");
        SetElementBinary(kBcdGuidRamdiskOpt, "31000003", hostDev.data(), hostDev.size());
        SetElementSz(kBcdGuidRamdiskOpt, "32000004",
                     NormalizeBcdFilePath(sdiPath.empty() ? "\\Boot\\boot.sdi" : sdiPath));

        uint8_t rawG[16];
        GenerateRandomGuidLe(rawG);
        std::string g = FormatGuidLe(rawG, true);

        auto ramDev = BuildRamdiskBcdDevice(hostLoc, wimPath, kBcdGuidRamdiskOpt);
        std::string loader = isUefi ? "\\Windows\\System32\\Boot\\winload.efi" : "\\Windows\\System32\\Boot\\winload.exe";

        EnsureObject(g, 0x10200003u);
        SetElementBinary(g, "11000001", ramDev.data(), ramDev.size());
        SetElementBinary(g, "21000001", ramDev.data(), ramDev.size());
        SetElementSz(g, "12000002", loader);
        SetElementSz(g, "12000004", description.empty() ? "WinPE WIM RAMDisk Boot" : description);
        SetElementSz(g, "12000005", "en-US");
        SetElementMultiSz(g, "14000006", { kBcdGuidBootLdrSet });
        SetElementSz(g, "22000002", "\\Windows");
        SetElementBool(g, "26000010", true); // detecthal=yes
        SetElementBool(g, "26000022", true); // winpe=yes
        AppendToDisplayOrder(g, makeDefault);
        return g;
    }

    // EasyBCD: Move a boot entry Up (delta=-1) or Down (delta=+1) in displayorder
    bool MoveEntryInDisplayOrder(const std::string& id, int delta) {
        std::string g = ResolveObjectAlias(id);
        auto order = GetDisplayOrder();
        auto it = std::find(order.begin(), order.end(), g);
        if (it == order.end()) return false;
        int idx = (int)std::distance(order.begin(), it);
        int nxt = idx + delta;
        if (nxt < 0 || nxt >= (int)order.size()) return false;
        std::swap(order[(size_t)idx], order[(size_t)nxt]);
        return SetElementMultiSz(kBcdGuidBootMgr, "24000001", order);
    }

    // BOOTICE / EasyBCD: Clone an existing boot entry with all its elements into a fresh GUID
    std::string CloneEntry(const std::string& srcId, const std::string& newDesc) {
        std::string src = ResolveObjectAlias(srcId);
        uint32_t objType = ReadDword("Objects\\" + src + "\\Description", "Type");
        if (objType == 0) return "";

        uint8_t rawG[16];
        GenerateRandomGuidLe(rawG);
        std::string dst = FormatGuidLe(rawG, true);
        if (!EnsureObject(dst, objType)) return "";

        auto elems = ListSubKeys("Objects\\" + src + "\\Elements");
        for (const auto& elemHex : elems) {
            CopyRawElement("Objects\\" + src + "\\Elements\\" + elemHex,
                           "Objects\\" + dst + "\\Elements\\" + elemHex);
        }
        std::string desc = newDesc;
        if (desc.empty()) {
            std::string oldD = ReadElementSz(src, "12000004");
            desc = (oldD.empty() ? "Windows Boot Entry" : oldD) + " (Copy)";
        }
        SetElementSz(dst, "12000004", desc);
        AppendToDisplayOrder(dst, false);
        return dst;
    }

    // EasyBCD: Cleanly remove a boot entry from displayorder, fix default if needed, and delete object
    bool RemoveEntryFromBootMenu(const std::string& id) {
        std::string g = ResolveObjectAlias(id);
        if (g == kBcdGuidBootMgr) return false;
        auto order = GetDisplayOrder();
        order.erase(std::remove(order.begin(), order.end(), g), order.end());
        if (!order.empty()) SetElementMultiSz(kBcdGuidBootMgr, "24000001", order);
        else DeleteElement(kBcdGuidBootMgr, "24000001");
        if (GetDefaultGuid() == g) {
            if (!order.empty()) SetElementSz(kBcdGuidBootMgr, "23000003", order[0]);
            else DeleteElement(kBcdGuidBootMgr, "23000003");
        }
        return DeleteObject(g);
    }

    // Enumerate BCD store entries in `bcdedit /enum` format
    std::string EnumerateText(const std::string& filterId = "all") {
        std::string out;
        std::string filterGuid = (ToLowerAscii(filterId) == "all" || filterId.empty())
                                     ? "" : ResolveObjectAlias(filterId);
        std::string defGuid = ResolveObjectAlias("{default}");
        auto objs = ListSubKeys("Objects");
        for (const std::string& objGuid : objs) {
            std::string loGuid = ToLowerAscii(objGuid);
            if (!filterGuid.empty() && loGuid != filterGuid) continue;

            uint32_t objType = ReadDword("Objects\\" + objGuid + "\\Description", "Type");
            const char* heading = "BCD Object";
            if (loGuid == kBcdGuidBootMgr)    heading = "Windows Boot Manager";
            else if (objType == 0x10200003u)  heading = "Windows Boot Loader";
            else if (objType == 0x20100000u)  heading = "Global Settings";
            else if (objType == 0x20200003u)  heading = "Boot Loader Settings";
            else if (objType == 0x30000000u)  heading = "Setup Ramdisk Options";

            out += std::string(heading) + "\n";
            out += "-------------------------\n";
            std::string idDisp = BcdGuidFriendlyAlias(loGuid);
            if (loGuid == defGuid && loGuid != kBcdGuidBootMgr) idDisp += " ({default})";
            char ln[256];
            snprintf(ln, sizeof(ln), "%-24s%s\n", "identifier", idDisp.c_str());
            out += ln;

            auto elems = ListSubKeys("Objects\\" + objGuid + "\\Elements");
            for (const std::string& elemHex : elems) {
                std::string name = BcdElementIdToName(elemHex);
                std::string valStr = ReadElementFormatted("Objects\\" + objGuid + "\\Elements\\" + elemHex, elemHex);
                snprintf(ln, sizeof(ln), "%-24s%s\n", name.c_str(), valStr.c_str());
                out += ln;
            }
            out += "\n";
        }
        return out;
    }

private:
    std::string m_path;
    bool        m_write = false;
    bool        m_open  = false;

#ifdef _WIN32
    std::wstring m_pathW;
    std::wstring m_mountNameW;
    HKEY         m_hRoot = NULL;

    static std::wstring Utf8ToW(const std::string& s) {
        if (s.empty()) return L"";
        int n = MultiByteToWideChar(CP_UTF8, 0, s.c_str(), -1, NULL, 0);
        if (n <= 0) return L"";
        std::wstring w(n - 1, L'\0');
        MultiByteToWideChar(CP_UTF8, 0, s.c_str(), -1, &w[0], n);
        return w;
    }
    static std::string WToUtf8(const std::wstring& w) {
        if (w.empty()) return "";
        int n = WideCharToMultiByte(CP_UTF8, 0, w.c_str(), -1, NULL, 0, NULL, NULL);
        if (n <= 0) return "";
        std::string s(n - 1, '\0');
        WideCharToMultiByte(CP_UTF8, 0, w.c_str(), -1, &s[0], n, NULL, NULL);
        return s;
    }
    static void EnableBackupRestorePrivs() {
        HANDLE hTok = NULL;
        if (!OpenProcessToken(GetCurrentProcess(), TOKEN_ADJUST_PRIVILEGES | TOKEN_QUERY, &hTok)) return;
        const wchar_t* privs[] = { SE_BACKUP_NAME, SE_RESTORE_NAME };
        for (const wchar_t* p : privs) {
            LUID luid = {};
            if (LookupPrivilegeValueW(NULL, p, &luid)) {
                TOKEN_PRIVILEGES tp = {};
                tp.PrivilegeCount = 1;
                tp.Privileges[0].Luid = luid;
                tp.Privileges[0].Attributes = SE_PRIVILEGE_ENABLED;
                AdjustTokenPrivileges(hTok, FALSE, &tp, sizeof(tp), NULL, NULL);
            }
        }
        CloseHandle(hTok);
    }
#else
    hive_h* m_hive = nullptr;

    hive_node_h Navigate(const std::string& keyPath, bool create) {
        if (!m_hive) return 0;
        hive_node_h node = hivex_root(m_hive);
        std::string copy = keyPath;
        char* sp = nullptr;
        char* tok = strtok_r(&copy[0], "\\/", &sp);
        while (tok) {
            hive_node_h nxt = hivex_node_get_child(m_hive, node, tok);
            if (!nxt) {
                if (!create) return 0;
                nxt = hivex_node_add_child(m_hive, node, tok);
                if (!nxt) return 0;
            }
            node = nxt;
            tok = strtok_r(nullptr, "\\/", &sp);
        }
        return node;
    }
#endif

    static std::string NormalizeGuidBraced(const std::string& g) {
        std::string r = ToLowerAscii(g);
        if (!r.empty() && r.front() != '{') r = "{" + r;
        if (!r.empty() && r.back() != '}')  r += "}";
        return r;
    }

    bool SetDword(const std::string& keyPath, const std::string& valName, uint32_t v) {
#ifdef _WIN32
        HKEY h = NULL;
        if (RegCreateKeyExW(m_hRoot, Utf8ToW(keyPath).c_str(), 0, NULL, 0, KEY_WRITE, NULL, &h, NULL) != ERROR_SUCCESS)
            return false;
        LONG rc = RegSetValueExW(h, Utf8ToW(valName).c_str(), 0, REG_DWORD, (const BYTE*)&v, sizeof(v));
        RegCloseKey(h);
        return rc == ERROR_SUCCESS;
#else
        hive_node_h n = Navigate(keyPath, true);
        if (!n) return false;
        hive_set_value sv{ (char*)valName.c_str(), hive_t_REG_DWORD, 4, (char*)&v };
        return hivex_node_set_value(m_hive, n, &sv, 0) == 0;
#endif
    }

    bool SetBinary(const std::string& keyPath, const std::string& valName, const uint8_t* data, size_t len) {
#ifdef _WIN32
        HKEY h = NULL;
        if (RegCreateKeyExW(m_hRoot, Utf8ToW(keyPath).c_str(), 0, NULL, 0, KEY_WRITE, NULL, &h, NULL) != ERROR_SUCCESS)
            return false;
        LONG rc = RegSetValueExW(h, Utf8ToW(valName).c_str(), 0, REG_BINARY, data, (DWORD)len);
        RegCloseKey(h);
        return rc == ERROR_SUCCESS;
#else
        hive_node_h n = Navigate(keyPath, true);
        if (!n) return false;
        hive_set_value sv{ (char*)valName.c_str(), hive_t_REG_BINARY, len, (char*)data };
        return hivex_node_set_value(m_hive, n, &sv, 0) == 0;
#endif
    }

    bool SetSz(const std::string& keyPath, const std::string& valName, const std::string& s) {
#ifdef _WIN32
        HKEY h = NULL;
        if (RegCreateKeyExW(m_hRoot, Utf8ToW(keyPath).c_str(), 0, NULL, 0, KEY_WRITE, NULL, &h, NULL) != ERROR_SUCCESS)
            return false;
        std::wstring ws = Utf8ToW(s);
        LONG rc = RegSetValueExW(h, Utf8ToW(valName).c_str(), 0, REG_SZ,
                                 (const BYTE*)ws.c_str(), (DWORD)((ws.size() + 1) * sizeof(wchar_t)));
        RegCloseKey(h);
        return rc == ERROR_SUCCESS;
#else
        hive_node_h n = Navigate(keyPath, true);
        if (!n) return false;
        std::vector<uint8_t> u16((s.size() + 1) * 2, 0);
        for (size_t i = 0; i < s.size(); ++i) u16[i * 2] = (uint8_t)s[i];
        hive_set_value sv{ (char*)valName.c_str(), hive_t_REG_SZ, u16.size(), (char*)u16.data() };
        return hivex_node_set_value(m_hive, n, &sv, 0) == 0;
#endif
    }

    bool SetMultiSz(const std::string& keyPath, const std::string& valName, const std::vector<std::string>& vals) {
#ifdef _WIN32
        HKEY h = NULL;
        if (RegCreateKeyExW(m_hRoot, Utf8ToW(keyPath).c_str(), 0, NULL, 0, KEY_WRITE, NULL, &h, NULL) != ERROR_SUCCESS)
            return false;
        std::vector<wchar_t> buf;
        for (const auto& s : vals) {
            std::wstring ws = Utf8ToW(s);
            buf.insert(buf.end(), ws.begin(), ws.end());
            buf.push_back(L'\0');
        }
        buf.push_back(L'\0');
        LONG rc = RegSetValueExW(h, Utf8ToW(valName).c_str(), 0, REG_MULTI_SZ,
                                 (const BYTE*)buf.data(), (DWORD)(buf.size() * sizeof(wchar_t)));
        RegCloseKey(h);
        return rc == ERROR_SUCCESS;
#else
        hive_node_h n = Navigate(keyPath, true);
        if (!n) return false;
        std::vector<uint8_t> u16;
        for (const auto& s : vals) {
            for (char c : s) { u16.push_back((uint8_t)c); u16.push_back(0); }
            u16.push_back(0); u16.push_back(0);
        }
        u16.push_back(0); u16.push_back(0);
        hive_set_value sv{ (char*)valName.c_str(), hive_t_REG_MULTI_SZ, u16.size(), (char*)u16.data() };
        return hivex_node_set_value(m_hive, n, &sv, 0) == 0;
#endif
    }

    bool DeleteSubKey(const std::string& keyPath) {
#ifdef _WIN32
        return RegDeleteTreeW(m_hRoot, Utf8ToW(keyPath).c_str()) == ERROR_SUCCESS;
#else
        hive_node_h n = Navigate(keyPath, false);
        if (!n) return false;
        return hivex_node_delete_child(m_hive, n) == 0;
#endif
    }

    std::vector<std::string> ListSubKeys(const std::string& keyPath) {
        std::vector<std::string> res;
#ifdef _WIN32
        HKEY h = NULL;
        if (RegOpenKeyExW(m_hRoot, Utf8ToW(keyPath).c_str(), 0, KEY_READ, &h) != ERROR_SUCCESS) return res;
        wchar_t name[256];
        for (DWORD idx = 0; ; ++idx) {
            DWORD cch = 256;
            if (RegEnumKeyExW(h, idx, name, &cch, NULL, NULL, NULL, NULL) != ERROR_SUCCESS) break;
            res.push_back(WToUtf8(name));
        }
        RegCloseKey(h);
#else
        hive_node_h n = Navigate(keyPath, false);
        if (!n) return res;
        hive_node_h* ch = hivex_node_children(m_hive, n);
        if (ch) {
            for (size_t i = 0; ch[i]; ++i) {
                char* nm = hivex_node_name(m_hive, ch[i]);
                if (nm) { res.push_back(nm); free(nm); }
            }
            free(ch);
        }
#endif
        return res;
    }

    uint32_t ReadDword(const std::string& keyPath, const std::string& valName) {
#ifdef _WIN32
        DWORD v = 0, cb = sizeof(v);
        RegGetValueW(m_hRoot, Utf8ToW(keyPath).c_str(), Utf8ToW(valName).c_str(), RRF_RT_REG_DWORD, NULL, &v, &cb);
        return v;
#else
        hive_node_h n = Navigate(keyPath, false);
        if (!n) return 0;
        hive_value_h vh = hivex_node_get_value(m_hive, n, valName.c_str());
        return vh ? (uint32_t)hivex_value_dword(m_hive, vh) : 0;
#endif
    }

    std::string ReadSz(const std::string& keyPath, const std::string& valName) {
#ifdef _WIN32
        wchar_t buf[512] = {};
        DWORD cb = sizeof(buf);
        if (RegGetValueW(m_hRoot, Utf8ToW(keyPath).c_str(), Utf8ToW(valName).c_str(), RRF_RT_REG_SZ, NULL, buf, &cb) == ERROR_SUCCESS)
            return WToUtf8(buf);
        return "";
#else
        hive_node_h n = Navigate(keyPath, false);
        if (!n) return "";
        hive_value_h vh = hivex_node_get_value(m_hive, n, valName.c_str());
        if (!vh) return "";
        char* s = hivex_value_string(m_hive, vh);
        std::string r = s ? s : "";
        if (s) free(s);
        return r;
#endif
    }

    std::vector<std::string> ReadMultiSz(const std::string& keyPath, const std::string& valName) {
        std::vector<std::string> out;
#ifdef _WIN32
        HKEY h = NULL;
        if (RegOpenKeyExW(m_hRoot, Utf8ToW(keyPath).c_str(), 0, KEY_READ, &h) != ERROR_SUCCESS) return out;
        DWORD type = 0, cb = 0;
        if (RegQueryValueExW(h, Utf8ToW(valName).c_str(), NULL, &type, NULL, &cb) == ERROR_SUCCESS &&
            type == REG_MULTI_SZ && cb > 0) {
            std::vector<wchar_t> buf((cb / sizeof(wchar_t)) + 2, L'\0');
            if (RegQueryValueExW(h, Utf8ToW(valName).c_str(), NULL, &type, (LPBYTE)buf.data(), &cb) == ERROR_SUCCESS) {
                const wchar_t* p = buf.data();
                while (*p) {
                    out.push_back(WToUtf8(p));
                    p += wcslen(p) + 1;
                }
            }
        }
        RegCloseKey(h);
#else
        hive_node_h n = Navigate(keyPath, false);
        if (!n) return out;
        hive_value_h vh = hivex_node_get_value(m_hive, n, valName.c_str());
        if (!vh) return out;
        char** ms = hivex_value_multiple_strings(m_hive, vh);
        if (ms) {
            for (size_t i = 0; ms[i]; ++i) {
                if (ms[i][0] != '\0') out.push_back(ms[i]);
                free(ms[i]);
            }
            free(ms);
        }
#endif
        return out;
    }

    std::vector<uint8_t> ReadBinary(const std::string& keyPath, const std::string& valName) {
        std::vector<uint8_t> out;
#ifdef _WIN32
        HKEY h = NULL;
        if (RegOpenKeyExW(m_hRoot, Utf8ToW(keyPath).c_str(), 0, KEY_READ, &h) != ERROR_SUCCESS) return out;
        DWORD type = 0, cb = 0;
        if (RegQueryValueExW(h, Utf8ToW(valName).c_str(), NULL, &type, NULL, &cb) == ERROR_SUCCESS && cb > 0) {
            out.resize(cb);
            if (RegQueryValueExW(h, Utf8ToW(valName).c_str(), NULL, &type, out.data(), &cb) != ERROR_SUCCESS)
                out.clear();
        }
        RegCloseKey(h);
#else
        hive_node_h n = Navigate(keyPath, false);
        if (!n) return out;
        hive_value_h vh = hivex_node_get_value(m_hive, n, valName.c_str());
        if (!vh) return out;
        hive_type t = hive_t_REG_NONE;
        size_t len = 0;
        char* raw = hivex_value_value(m_hive, vh, &t, &len);
        if (raw) {
            out.assign((const uint8_t*)raw, (const uint8_t*)raw + len);
            free(raw);
        }
#endif
        return out;
    }

    bool CopyRawElement(const std::string& srcKeyPath, const std::string& dstKeyPath) {
#ifdef _WIN32
        HKEY hs = NULL;
        if (RegOpenKeyExW(m_hRoot, Utf8ToW(srcKeyPath).c_str(), 0, KEY_READ, &hs) != ERROR_SUCCESS) return false;
        DWORD type = 0, cb = 0;
        LONG rc = RegQueryValueExW(hs, L"Element", NULL, &type, NULL, &cb);
        std::vector<uint8_t> buf(cb);
        if (rc == ERROR_SUCCESS && cb > 0) rc = RegQueryValueExW(hs, L"Element", NULL, &type, buf.data(), &cb);
        RegCloseKey(hs);
        if (rc != ERROR_SUCCESS) return false;
        HKEY hd = NULL;
        if (RegCreateKeyExW(m_hRoot, Utf8ToW(dstKeyPath).c_str(), 0, NULL, 0, KEY_WRITE, NULL, &hd, NULL) != ERROR_SUCCESS)
            return false;
        rc = RegSetValueExW(hd, L"Element", 0, type, buf.data(), cb);
        RegCloseKey(hd);
        return rc == ERROR_SUCCESS;
#else
        hive_node_h ns = Navigate(srcKeyPath, false);
        if (!ns) return false;
        hive_value_h vh = hivex_node_get_value(m_hive, ns, "Element");
        if (!vh) return false;
        hive_type t = hive_t_REG_NONE;
        size_t len = 0;
        char* raw = hivex_value_value(m_hive, vh, &t, &len);
        if (!raw) return false;
        hive_node_h nd = Navigate(dstKeyPath, true);
        bool ok = false;
        if (nd) {
            hive_set_value sv{ (char*)"Element", t, len, raw };
            ok = (hivex_node_set_value(m_hive, nd, &sv, 0) == 0);
        }
        free(raw);
        return ok;
#endif
    }

    std::string ReadElementFormatted(const std::string& keyPath, const std::string& elemHex) {
        char fmt = (elemHex.size() >= 2) ? elemHex[1] : '2';
#ifdef _WIN32
        HKEY h = NULL;
        if (RegOpenKeyExW(m_hRoot, Utf8ToW(keyPath).c_str(), 0, KEY_READ, &h) != ERROR_SUCCESS) return "";
        DWORD type = 0, cb = 0;
        RegQueryValueExW(h, L"Element", NULL, &type, NULL, &cb);
        std::vector<uint8_t> raw(cb + 4, 0);
        if (cb > 0) RegQueryValueExW(h, L"Element", NULL, &type, raw.data(), &cb);
        RegCloseKey(h);
        if (type == REG_SZ) return WToUtf8((const wchar_t*)raw.data());
        if (type == REG_MULTI_SZ) {
            std::string joined;
            const wchar_t* p = (const wchar_t*)raw.data();
            while (*p) {
                if (!joined.empty()) joined += ", ";
                joined += BcdGuidFriendlyAlias(WToUtf8(p));
                p += wcslen(p) + 1;
            }
            return joined;
        }
        if (type == REG_BINARY) {
            if (fmt == '1') return DescribeBcdDeviceBytes(raw.data(), cb);
            if (fmt == '6' && cb >= 1) return raw[0] ? "Yes" : "No";
            if (fmt == '5' && cb >= 8) {
                uint64_t val = ReadLe64(raw.data());
                if (ToLowerAscii(elemHex) == "250000c2") return (val == 0) ? "Legacy (F8)" : "Standard (Metro)";
                if (ToLowerAscii(elemHex) == "25000080") return (val == 0) ? "Minimal" : (val == 1 ? "Network" : "DsRepair");
                char b[64];
                snprintf(b, sizeof(b), "%llu", (unsigned long long)val);
                return b;
            }
        }
        return "(binary)";
#else
        hive_node_h n = Navigate(keyPath, false);
        if (!n) return "";
        hive_value_h vh = hivex_node_get_value(m_hive, n, "Element");
        if (!vh) return "";
        hive_type t = hive_t_REG_NONE;
        size_t len = 0;
        char* raw = hivex_value_value(m_hive, vh, &t, &len);
        if (!raw) return "";
        std::string res;
        if (t == hive_t_REG_SZ) {
            char* s = hivex_value_string(m_hive, vh);
            if (s) { res = (fmt == '3') ? BcdGuidFriendlyAlias(s) : std::string(s); free(s); }
        } else if (t == hive_t_REG_MULTI_SZ) {
            char** ms = hivex_value_multiple_strings(m_hive, vh);
            if (ms) {
                for (size_t i = 0; ms[i]; ++i) {
                    if (ms[i][0] != '\0') {
                        if (!res.empty()) res += ", ";
                        res += BcdGuidFriendlyAlias(ms[i]);
                    }
                    free(ms[i]);
                }
                free(ms);
            }
        } else if (t == hive_t_REG_BINARY) {
            if (fmt == '1') res = DescribeBcdDeviceBytes((const uint8_t*)raw, len);
            else if (fmt == '6' && len >= 1) res = raw[0] ? "Yes" : "No";
            else if (fmt == '5' && len >= 8) {
                uint64_t val = ReadLe64((const uint8_t*)raw);
                if (ToLowerAscii(elemHex) == "250000c2") res = (val == 0) ? "Legacy (F8)" : "Standard (Metro)";
                else if (ToLowerAscii(elemHex) == "25000080") res = (val == 0) ? "Minimal" : (val == 1 ? "Network" : "DsRepair");
                else {
                    char b[64];
                    snprintf(b, sizeof(b), "%llu", (unsigned long long)val);
                    res = b;
                }
            } else {
                res = "(binary)";
            }
        }
        free(raw);
        return res;
#endif
    }
};

// ============================================================================
// EasyBCD / BOOTICE Store Backup & Restore (verifies valid regf header)
// ============================================================================
static inline bool BackupBcdStoreFile(const std::string& srcPath, const std::string& dstPath, std::string& outErr) {
    FILE* fi = fopen(srcPath.c_str(), "rb");
    if (!fi) { outErr = "Cannot open source BCD store: " + srcPath; return false; }
    std::vector<uint8_t> data;
    uint8_t buf[16384];
    size_t n = 0;
    while ((n = fread(buf, 1, sizeof(buf), fi)) > 0) data.insert(data.end(), buf, buf + n);
    fclose(fi);
    if (data.size() < 4096 || memcmp(data.data(), "regf", 4) != 0) {
        outErr = "Source file is not a valid Windows regf BCD hive: " + srcPath;
        return false;
    }
    FILE* fo = fopen(dstPath.c_str(), "wb");
    if (!fo) { outErr = "Cannot write backup file: " + dstPath; return false; }
    bool ok = (fwrite(data.data(), 1, data.size(), fo) == data.size());
    fflush(fo);
    fclose(fo);
    if (!ok) outErr = "Short write creating BCD backup: " + dstPath;
    return ok;
}

static inline bool RestoreBcdStoreFile(const std::string& bakPath, const std::string& dstPath, std::string& outErr) {
    return BackupBcdStoreFile(bakPath, dstPath, outErr);
}

#ifdef _WIN32
// ============================================================================
// BOOTICE-style UEFI NVRAM Boot Entry Inspector (stock kernel32.dll only!)
// Reads EFI Global Variable BootCurrent, BootOrder, and Boot0000..BootFFFF.
// ============================================================================
static inline std::string ListUefiNvramBootEntriesWin32() {
    HANDLE hTok = NULL;
    if (OpenProcessToken(GetCurrentProcess(), TOKEN_ADJUST_PRIVILEGES | TOKEN_QUERY, &hTok)) {
        LUID luid = {};
        if (LookupPrivilegeValueW(NULL, SE_SYSTEM_ENVIRONMENT_NAME, &luid)) {
            TOKEN_PRIVILEGES tp = {};
            tp.PrivilegeCount = 1;
            tp.Privileges[0].Luid = luid;
            tp.Privileges[0].Attributes = SE_PRIVILEGE_ENABLED;
            AdjustTokenPrivileges(hTok, FALSE, &tp, sizeof(tp), NULL, NULL);
        }
        CloseHandle(hTok);
    }

    const wchar_t* kEfiGlobalGuid = L"{8BE4DF61-93CA-11D2-AA0D-00E098032B8C}";
    uint16_t bootOrder[128] = {};
    DWORD cbOrder = GetFirmwareEnvironmentVariableW(L"BootOrder", kEfiGlobalGuid, bootOrder, sizeof(bootOrder));
    if (cbOrder == 0) {
        DWORD err = GetLastError();
        if (err == ERROR_INVALID_FUNCTION) {
            return "UEFI NVRAM Inspection: System is booted in Legacy BIOS mode (UEFI firmware variables unavailable).\r\n"
                   "Tip: Boot in UEFI mode (OVMF / modern PC) to view and audit UEFI NVRAM BootOrder entries.";
        }
        char msg[256];
        snprintf(msg, sizeof(msg),
                 "UEFI NVRAM Inspection: Could not read BootOrder (Win32 error %lu). Run as Administrator on a UEFI system.",
                 (unsigned long)err);
        return msg;
    }

    uint16_t bootCurrent = 0xFFFF;
    DWORD cbCur = GetFirmwareEnvironmentVariableW(L"BootCurrent", kEfiGlobalGuid, &bootCurrent, sizeof(bootCurrent));

    std::string out = "=== UEFI NVRAM Firmware Boot Entries (BOOTICE-style) ===\r\n";
    if (cbCur == 2) {
        char curLn[64];
        snprintf(curLn, sizeof(curLn), "BootCurrent : Boot%04X\r\n", (unsigned)bootCurrent);
        out += curLn;
    }
    DWORD count = cbOrder / 2;
    char hdr[64];
    snprintf(hdr, sizeof(hdr), "BootOrder   : %lu entries\r\n\r\n", (unsigned long)count);
    out += hdr;

    for (DWORD i = 0; i < count; ++i) {
        wchar_t varName[16];
        swprintf(varName, 16, L"Boot%04X", (unsigned)bootOrder[i]);
        uint8_t optBuf[2048] = {};
        DWORD cbOpt = GetFirmwareEnvironmentVariableW(varName, kEfiGlobalGuid, optBuf, sizeof(optBuf));
        if (cbOpt < 8) {
            char ln[96];
            snprintf(ln, sizeof(ln), "  [%2lu] Boot%04X  (unreadable)\r\n", (unsigned long)(i + 1), (unsigned)bootOrder[i]);
            out += ln;
            continue;
        }
        uint32_t attrs = ReadLe32(optBuf);
        bool active = (attrs & 0x00000001u) != 0;
        std::string desc = ReadUtf16LeAscii(optBuf + 6, cbOpt - 6);
        char ln[320];
        snprintf(ln, sizeof(ln), "  [%2lu] Boot%04X  %-8s%s  %s\r\n",
                 (unsigned long)(i + 1),
                 (unsigned)bootOrder[i],
                 active ? "[ACTIVE]" : "[HIDDEN]",
                 (cbCur == 2 && bootOrder[i] == bootCurrent) ? " *CURRENT*" : "",
                 desc.c_str());
        out += ln;
    }
    return out;
}
#endif // _WIN32

// Helper: parse a host partition spec ("E:", "gpt:<disk>:<part>", "mbr:<sig>:<off>", or "boot")
static inline BcdPartitionLocator ParsePartitionSpec(const std::string& spec) {
    BcdPartitionLocator loc;
    std::string lo = ToLowerAscii(spec);
    if (lo.empty() || lo == "boot") return loc;
    if (lo.rfind("partition=", 0) == 0) {
        return ParsePartitionSpec(spec.substr(10));
    }
    if (lo.rfind("gpt:", 0) == 0) {
        size_t c2 = spec.find(':', 4);
        if (c2 != std::string::npos) {
            loc.valid = true;
            loc.isGpt = true;
            loc.diskGuid = spec.substr(4, c2 - 4);
            loc.partGuid = spec.substr(c2 + 1);
        }
        return loc;
    }
    if (lo.rfind("mbr:", 0) == 0) {
        size_t c2 = spec.find(':', 4);
        if (c2 != std::string::npos) {
            loc.valid = true;
            loc.isGpt = false;
            loc.mbrSignature = (uint32_t)strtoul(spec.substr(4, c2 - 4).c_str(), nullptr, 0);
            loc.partOffset   = strtoull(spec.substr(c2 + 1).c_str(), nullptr, 0);
        }
        return loc;
    }
#ifdef _WIN32
    if (spec.size() >= 2 && spec[1] == ':') {
        std::wstring ws(spec.begin(), spec.end());
        return QueryWin32VolumeLocator(ws);
    }
#endif
    return loc;
}

// ============================================================================
// High-level `NativeBcdEdit`: CLI-compatible C++ `bcdedit` + EasyBCD/BOOTICE CLI!
// Supports:
//   /createstore <path>
//   /uefi-enum                                          (Windows UEFI NVRAM list)
//   /store <path> /enum [all | {id}]
//   /store <path> /backup <dstPath> | /restore <bakPath>
//   /store <path> /set <id> <element> <value>
//   /store <path> /deletevalue <id> <element>
//   /store <path> /default <id> | /timeout <sec> | /displayorder <id1> ...
//   /store <path> /moveup <id> | /movedown <id>
//   /store <path> /clone <id> "<newDesc>"
//   /store <path> /addwin "<desc>" <partSpec> [uefi|bios] [winpe]
//   /store <path> /addvhd "<desc>" <hostPartSpec> <vhdPath> [uefi|bios]
//   /store <path> /addwim "<desc>" <hostPartSpec> <wimPath> [sdiPath] [uefi|bios]
//   /store <path> /create [{guid}] /d "<desc>" [/application osloader|bootapp]
//   /store <path> /delete <id> | /remove <id>
// ============================================================================
static inline int RunNativeBcdEdit(const std::vector<std::string>& args, LogCallback onLog) {
    auto log = [&](const std::string& s) { if (onLog) onLog(s); };
    if (args.empty()) {
        log("Native bcdedit + EasyBCD/BOOTICE (C++17) usage: /createstore <path> | /uefi-enum | /store <path> [/enum | /set | /deletevalue | /default | /timeout | /addwin | /addvhd | /addwim | /moveup | /movedown | /clone | /remove | /backup | /restore]");
        return 1;
    }

    std::string storePath;
    std::vector<std::string> rem;
    for (size_t i = 0; i < args.size(); ++i) {
        std::string lo = ToLowerAscii(args[i]);
        if (lo == "/store" && i + 1 < args.size()) {
            storePath = args[++i];
        } else if (lo == "/createstore" && i + 1 < args.size()) {
            std::string outPath = args[++i];
            if (WriteEmptyBcdHiveFile(outPath)) {
                log("[OK] Created new BCD store: " + outPath);
                return 0;
            }
            log("[ERR] Failed to create BCD store: " + outPath);
            return 1;
        } else if (lo == "/uefi-enum") {
#ifdef _WIN32
            log(ListUefiNvramBootEntriesWin32());
            return 0;
#else
            log("[INFO] /uefi-enum inspects live Windows UEFI NVRAM firmware variables (run on Windows).");
            return 0;
#endif
        } else {
            rem.push_back(args[i]);
        }
    }

    if (storePath.empty()) {
        log("[ERR] Native bcdedit requires /store <bcd_path> (or /createstore <bcd_path>)");
        return 1;
    }
    if (rem.empty()) rem.push_back("/enum");

    std::string verb = ToLowerAscii(rem[0]);
    if (verb == "/backup" && rem.size() >= 2) {
        std::string err;
        bool ok = BackupBcdStoreFile(storePath, rem[1], err);
        log(ok ? ("[OK] Backed up BCD store -> " + rem[1]) : ("[ERR] " + err));
        return ok ? 0 : 1;
    }
    if (verb == "/restore" && rem.size() >= 2) {
        std::string err;
        bool ok = RestoreBcdStoreFile(rem[1], storePath, err);
        log(ok ? ("[OK] Restored BCD store from " + rem[1] + " -> " + storePath) : ("[ERR] " + err));
        return ok ? 0 : 1;
    }

    bool needWrite = (verb != "/enum");
    BcdStore bcd;
    if (!bcd.Open(storePath, needWrite)) {
        log("[ERR] Could not open BCD store: " + storePath);
        return 1;
    }

    if (verb == "/enum") {
        std::string filt = (rem.size() >= 2) ? rem[1] : "all";
        std::string txt = bcd.EnumerateText(filt);
        bcd.Close();
        log(txt.empty() ? "(BCD store has no objects)" : txt);
        return 0;
    }

    if (verb == "/timeout" && rem.size() >= 2) {
        uint64_t sec = strtoull(rem[1].c_str(), nullptr, 10);
        bool ok = bcd.SetElementInt64(kBcdGuidBootMgr, "25000004", sec) && bcd.CommitAndClose();
        log(ok ? ("[OK] Set {bootmgr} timeout = " + std::to_string(sec)) : "[ERR] Failed to set timeout");
        return ok ? 0 : 1;
    }

    if (verb == "/default" && rem.size() >= 2) {
        std::string g = bcd.ResolveObjectAlias(rem[1]);
        bool ok = bcd.SetElementSz(kBcdGuidBootMgr, "23000003", g) && bcd.CommitAndClose();
        log(ok ? ("[OK] Set {bootmgr} default = " + g) : "[ERR] Failed to set default");
        return ok ? 0 : 1;
    }

    if (verb == "/displayorder" && rem.size() >= 2) {
        std::vector<std::string> ids;
        for (size_t i = 1; i < rem.size(); ++i) ids.push_back(bcd.ResolveObjectAlias(rem[i]));
        bool ok = bcd.SetElementMultiSz(kBcdGuidBootMgr, "24000001", ids) && bcd.CommitAndClose();
        log(ok ? "[OK] Updated {bootmgr} displayorder" : "[ERR] Failed to update displayorder");
        return ok ? 0 : 1;
    }

    if ((verb == "/moveup" || verb == "/movedown") && rem.size() >= 2) {
        int delta = (verb == "/moveup") ? -1 : 1;
        bool ok = bcd.MoveEntryInDisplayOrder(rem[1], delta) && bcd.CommitAndClose();
        log(ok ? ("[OK] Moved entry " + rem[1] + (delta < 0 ? " UP" : " DOWN") + " in boot menu")
               : ("[ERR] Cannot move entry " + rem[1] + " further"));
        return ok ? 0 : 1;
    }

    if (verb == "/clone" && rem.size() >= 2) {
        std::string newDesc = (rem.size() >= 3) ? rem[2] : "";
        std::string ng = bcd.CloneEntry(rem[1], newDesc);
        bool ok = !ng.empty() && bcd.CommitAndClose();
        log(ok ? ("[OK] Cloned " + rem[1] + " -> " + ng) : ("[ERR] Failed to clone " + rem[1]));
        return ok ? 0 : 1;
    }

    if (verb == "/addwin" && rem.size() >= 3) {
        bool isUefi = true, isWinPe = false;
        for (size_t i = 3; i < rem.size(); ++i) {
            std::string lo = ToLowerAscii(rem[i]);
            if (lo == "bios") isUefi = false;
            else if (lo == "winpe") isWinPe = true;
        }
        auto loc = ParsePartitionSpec(rem[2]);
        std::string ng = bcd.AddWindowsOrWinPeEntry(rem[1], loc, isUefi, isWinPe, false);
        bool ok = !ng.empty() && bcd.CommitAndClose();
        log(ok ? ("[OK] Added " + std::string(isWinPe ? "WinPE" : "Windows") + " boot entry " + ng + " (" + rem[1] + ")")
               : "[ERR] Failed to add Windows entry");
        return ok ? 0 : 1;
    }

    if (verb == "/addvhd" && rem.size() >= 4) {
        bool isUefi = (rem.size() < 5 || ToLowerAscii(rem[4]) != "bios");
        auto loc = ParsePartitionSpec(rem[2]);
        std::string ng = bcd.AddVhdBootEntry(rem[1], loc, rem[3], isUefi, false);
        bool ok = !ng.empty() && bcd.CommitAndClose();
        log(ok ? ("[OK] Added Native VHD/VHDX boot entry " + ng + " -> vhd=" + NormalizeBcdFilePath(rem[3]))
               : "[ERR] Failed to add VHD entry");
        return ok ? 0 : 1;
    }

    if (verb == "/addwim" && rem.size() >= 4) {
        std::string sdi = "\\Boot\\boot.sdi";
        bool isUefi = true;
        for (size_t i = 4; i < rem.size(); ++i) {
            std::string lo = ToLowerAscii(rem[i]);
            if (lo == "bios") isUefi = false;
            else if (lo == "uefi") isUefi = true;
            else sdi = rem[i];
        }
        auto loc = ParsePartitionSpec(rem[2]);
        std::string ng = bcd.AddWimRamdiskBootEntry(rem[1], loc, rem[3], sdi, isUefi, false);
        bool ok = !ng.empty() && bcd.CommitAndClose();
        log(ok ? ("[OK] Added WIM RAMDisk boot entry " + ng + " -> ramdisk=" + NormalizeBcdFilePath(rem[3]))
               : "[ERR] Failed to add WIM RAMDisk entry");
        return ok ? 0 : 1;
    }

    if (verb == "/remove" && rem.size() >= 2) {
        bool ok = bcd.RemoveEntryFromBootMenu(rem[1]) && bcd.CommitAndClose();
        log(ok ? ("[OK] Removed boot menu entry " + rem[1]) : ("[ERR] Failed to remove " + rem[1]));
        return ok ? 0 : 1;
    }

    if (verb == "/delete" && rem.size() >= 2) {
        std::string g = bcd.ResolveObjectAlias(rem[1]);
        bool ok = bcd.DeleteObject(g) && bcd.CommitAndClose();
        log(ok ? ("[OK] Deleted BCD object " + g) : ("[ERR] Failed to delete " + g));
        return ok ? 0 : 1;
    }

    if (verb == "/deletevalue" && rem.size() >= 3) {
        std::string g = bcd.ResolveObjectAlias(rem[1]);
        std::string elemHex; uint8_t fmt = 0;
        if (!ResolveBcdElement(rem[2], elemHex, fmt)) {
            bcd.Close();
            log("[ERR] Unknown BCD element: " + rem[2]);
            return 1;
        }
        bool ok = bcd.DeleteElement(g, elemHex) && bcd.CommitAndClose();
        log(ok ? ("[OK] Deleted " + rem[2] + " from " + g) : "[ERR] DeleteElement failed");
        return ok ? 0 : 1;
    }

    if (verb == "/create") {
        std::string guid;
        std::string desc = "Windows Boot Entry";
        uint32_t objType = 0x10200003u; // osloader default
        for (size_t i = 1; i < rem.size(); ++i) {
            std::string lo = ToLowerAscii(rem[i]);
            if (lo == "/d" && i + 1 < rem.size()) desc = rem[++i];
            else if (lo == "/application" && i + 1 < rem.size()) {
                std::string app = ToLowerAscii(rem[++i]);
                if (app == "bootmgr") objType = 0x10100002u;
                else if (app == "osloader") objType = 0x10200003u;
                else objType = 0x10200005u;
            } else if (!rem[i].empty() && rem[i][0] == '{') {
                guid = bcd.ResolveObjectAlias(rem[i]);
            }
        }
        if (guid.empty()) {
            uint8_t rawG[16];
            GenerateRandomGuidLe(rawG);
            guid = FormatGuidLe(rawG, true);
        }
        bool ok = bcd.EnsureObject(guid, objType) &&
                  bcd.SetElementSz(guid, "12000004", desc) &&
                  bcd.CommitAndClose();
        log(ok ? ("[OK] The entry " + guid + " was successfully created.") : "[ERR] Failed creating BCD entry");
        return ok ? 0 : 1;
    }

    if (verb == "/set" && rem.size() >= 4) {
        std::string g = bcd.ResolveObjectAlias(rem[1]);
        std::string elemHex; uint8_t fmt = 0;
        if (!ResolveBcdElement(rem[2], elemHex, fmt)) {
            bcd.Close();
            log("[ERR] Unknown BCD element: " + rem[2]);
            return 1;
        }
        std::string val = rem[3];
        bool ok = false;
        if (fmt == 6) {
            std::string lv = ToLowerAscii(val);
            bool b = (lv == "yes" || lv == "on" || lv == "true" || lv == "1");
            ok = bcd.SetElementBool(g, elemHex, b);
        } else if (fmt == 5) {
            std::string lv = ToLowerAscii(val);
            uint64_t n = 0;
            if (lv == "optin" || lv == "legacy" || lv == "minimal" || lv == "default") n = 0;
            else if (lv == "optout" || lv == "standard" || lv == "network" || lv == "forceenable") n = 1;
            else if (lv == "alwaysoff" || lv == "dsrepair" || lv == "forcedisable") n = 2;
            else if (lv == "alwayson") n = 3;
            else n = strtoull(val.c_str(), nullptr, 0);
            ok = bcd.SetElementInt64(g, elemHex, n);
        } else if (fmt == 4) {
            std::vector<std::string> list;
            for (size_t i = 3; i < rem.size(); ++i) list.push_back(bcd.ResolveObjectAlias(rem[i]));
            ok = bcd.SetElementMultiSz(g, elemHex, list);
        } else if (fmt == 3) {
            ok = bcd.SetElementSz(g, elemHex, bcd.ResolveObjectAlias(val));
        } else if (fmt == 1) {
            std::string lv = ToLowerAscii(val);
            if (lv == "boot") {
                auto b = BuildBootBcdDevice();
                ok = bcd.SetElementBinary(g, elemHex, b.data(), b.size());
            } else if (lv.rfind("partition=", 0) == 0) {
                auto loc = ParsePartitionSpec(val.substr(10));
                if (loc.valid) {
                    auto b = BuildBcdDeviceFromLocator(loc);
                    ok = bcd.SetElementBinary(g, elemHex, b.data(), b.size());
                }
            } else if (lv.rfind("vhd=[", 0) == 0) {
                size_t rb = val.find(']');
                if (rb != std::string::npos) {
                    auto loc = ParsePartitionSpec(val.substr(5, rb - 5));
                    auto b = BuildVhdBcdDevice(loc, val.substr(rb + 1));
                    ok = bcd.SetElementBinary(g, elemHex, b.data(), b.size());
                }
            } else if (lv.rfind("ramdisk=[", 0) == 0) {
                size_t rb = val.find(']');
                if (rb != std::string::npos) {
                    auto loc = ParsePartitionSpec(val.substr(9, rb - 9));
                    std::string rest = val.substr(rb + 1);
                    size_t comma = rest.find(',');
                    std::string wimP = (comma != std::string::npos) ? rest.substr(0, comma) : rest;
                    std::string optG = (comma != std::string::npos) ? rest.substr(comma + 1) : kBcdGuidRamdiskOpt;
                    auto b = BuildRamdiskBcdDevice(loc, wimP, optG);
                    ok = bcd.SetElementBinary(g, elemHex, b.data(), b.size());
                }
            }
        } else {
            ok = bcd.SetElementSz(g, elemHex, val);
        }
        if (ok) ok = bcd.CommitAndClose();
        else bcd.Close();
        log(ok ? ("[OK] Set " + g + " " + rem[2] + " = " + val) : ("[ERR] Failed setting " + rem[2]));
        return ok ? 0 : 1;
    }

    bcd.Close();
    log("[ERR] Unsupported bcdedit verb: " + verb);
    return 1;
}

// ============================================================================
// High-level `PopulateFlatBootBcdStore`: builds a complete, UEFI or BIOS bootable BCD
// store using our pure C++ BcdStore (creates hive from scratch if needed!)
// ============================================================================
struct FlatBootBcdConfig {
    std::string bcdFilePath;
    BcdPartitionLocator espLocator;
    BcdPartitionLocator osLocator;
    bool        isUefi            = true;
    std::string winloadPath       = "\\Windows\\System32\\winload.efi";
    std::string systemRoot        = "\\Windows";
    std::string description       = "Windows PE (Persistent Disk)";
    std::string locale            = "en-US";
    bool        winpeMode         = true;
    bool        detectHal         = true;
    bool        noIntegrityChecks = false;
    bool        testSigning       = false;
    bool        legacyBootMenu    = false;
    bool        disableHypervisor = false;
    bool        kernelDebug       = false;
    bool        verboseSos        = false;
    bool        bootLog           = false;
    uint64_t    timeoutSec        = 0;
};

static inline bool PopulateFlatBootBcdStore(const FlatBootBcdConfig& cfg, LogCallback onLog) {
    auto log = [&](const std::string& s) { if (onLog) onLog(s); };
    // Create clean empty BCD hive from scratch if file doesn't exist yet
    FILE* chk = fopen(cfg.bcdFilePath.c_str(), "rb");
    if (!chk) {
        if (!WriteEmptyBcdHiveFile(cfg.bcdFilePath)) {
            log("[ERR] Failed to synthesize empty BCD hive at " + cfg.bcdFilePath);
            return false;
        }
        log("[OK] Synthesized clean BCD regf hive from scratch: " + cfg.bcdFilePath);
    } else {
        fclose(chk);
    }

    BcdStore bcd;
    if (!bcd.Open(cfg.bcdFilePath, true)) {
        log("[ERR] Could not open BCD hive for writing: " + cfg.bcdFilePath);
        return false;
    }

    auto espDev = BuildBcdDeviceFromLocator(cfg.espLocator);
    auto osDev  = BuildBcdDeviceFromLocator(cfg.osLocator);
    std::string bootMgrPath = cfg.isUefi ? "\\EFI\\Microsoft\\Boot\\bootmgfw.efi" : "\\bootmgr";

    // 1. {bootmgr}
    bcd.EnsureObject(kBcdGuidBootMgr, 0x10100002u);
    bcd.SetElementBinary(kBcdGuidBootMgr, "11000001", espDev.data(), espDev.size());
    bcd.SetElementSz(kBcdGuidBootMgr,     "12000002", bootMgrPath);
    bcd.SetElementSz(kBcdGuidBootMgr,     "12000004", "Windows Boot Manager");
    bcd.SetElementSz(kBcdGuidBootMgr,     "12000005", cfg.locale);
    bcd.SetElementMultiSz(kBcdGuidBootMgr,"14000006", { kBcdGuidGlobalSet });
    bcd.SetElementSz(kBcdGuidBootMgr,     "23000003", kBcdGuidDefaultOs);
    bcd.SetElementMultiSz(kBcdGuidBootMgr,"24000001", { kBcdGuidDefaultOs });
    bcd.SetElementInt64(kBcdGuidBootMgr,  "25000004", cfg.timeoutSec);

    // 2. {globalsettings} & {bootloadersettings}
    bcd.EnsureObject(kBcdGuidGlobalSet, 0x20100000u);
    bcd.SetElementMultiSz(kBcdGuidGlobalSet, "14000006", { kBcdGuidDbgSet, kBcdGuidEmsSet, kBcdGuidBadMem });
    bcd.EnsureObject(kBcdGuidBootLdrSet, 0x20200003u);
    bcd.SetElementMultiSz(kBcdGuidBootLdrSet, "14000006", { kBcdGuidGlobalSet });
    bcd.EnsureObject(kBcdGuidDbgSet, 0x20100000u);
    bcd.EnsureObject(kBcdGuidEmsSet, 0x20100000u);
    bcd.EnsureObject(kBcdGuidBadMem, 0x20100000u);

    // 3. {default} OS Loader
    bcd.EnsureObject(kBcdGuidDefaultOs, 0x10200003u);
    bcd.SetElementBinary(kBcdGuidDefaultOs, "11000001", osDev.data(), osDev.size());
    bcd.SetElementBinary(kBcdGuidDefaultOs, "21000001", osDev.data(), osDev.size());
    bcd.SetElementSz(kBcdGuidDefaultOs,     "12000002", cfg.winloadPath);
    bcd.SetElementSz(kBcdGuidDefaultOs,     "12000004", cfg.description);
    bcd.SetElementSz(kBcdGuidDefaultOs,     "12000005", cfg.locale);
    bcd.SetElementMultiSz(kBcdGuidDefaultOs,"14000006", { kBcdGuidBootLdrSet });
    bcd.SetElementSz(kBcdGuidDefaultOs,     "22000002", cfg.systemRoot);
    bcd.SetElementBool(kBcdGuidDefaultOs,   "16000048", cfg.noIntegrityChecks);
    bcd.SetElementBool(kBcdGuidDefaultOs,   "16000049", cfg.testSigning);
    bcd.SetElementBool(kBcdGuidDefaultOs,   "26000010", cfg.detectHal);
    bcd.SetElementBool(kBcdGuidDefaultOs,   "26000022", cfg.winpeMode);
    bcd.SetElementInt64(kBcdGuidDefaultOs,  "25000020", 0u); // nx = OptIn
    if (cfg.legacyBootMenu)    bcd.SetElementInt64(kBcdGuidDefaultOs, "250000c2", 0u); // Legacy F8 menu
    if (cfg.disableHypervisor) bcd.SetElementInt64(kBcdGuidDefaultOs, "250000f0", 0u); // hypervisorlaunchtype = Off
    if (cfg.kernelDebug)       bcd.SetElementBool(kBcdGuidDefaultOs,  "260000a0", true);
    if (cfg.verboseSos)        bcd.SetElementBool(kBcdGuidDefaultOs,  "26000090", true);
    if (cfg.bootLog)           bcd.SetElementBool(kBcdGuidDefaultOs,  "26000091", true);

    bool ok = bcd.CommitAndClose();
    if (ok) {
        std::string flags = "winpe=" + std::string(cfg.winpeMode ? "yes" : "no") +
                            ", detecthal=" + (cfg.detectHal ? "yes" : "no");
        if (cfg.testSigning)       flags += ", testsigning=yes";
        if (cfg.noIntegrityChecks) flags += ", nointegritychecks=yes";
        if (cfg.legacyBootMenu)    flags += ", bootmenupolicy=Legacy";
        if (cfg.disableHypervisor) flags += ", hypervisor=Off";
        if (cfg.kernelDebug)       flags += ", debug=yes";
        if (cfg.verboseSos)        flags += ", sos=yes";
        if (cfg.bootLog)           flags += ", bootlog=yes";
        log("[OK] Native C++ BCD populated (" + std::string(cfg.isUefi ? "UEFI" : "BIOS") +
            ", loader=" + cfg.winloadPath + ", " + flags + ")");
    }
    return ok;
}

#ifdef _WIN32
// ============================================================================
// Pure Win32 C++ `NativeBcdBoot` — replaces `bcdboot.exe` completely!
// Copies UEFI (bootmgfw.efi -> EFI\Microsoft\Boot + EFI\Boot\bootx64/ia32.efi + Fonts)
// and/or BIOS (bootmgr + Boot\BCD + NT60 bootsect) and generates BCD stores natively
// via Win32 Registry + Volume/Disk IOCTLs (with slim-WinPE ISO fallback!).
// ============================================================================
struct NativeBcdBootOptions {
    std::wstring winDir;            // e.g. L"V:\\Windows"
    std::wstring espDrive;          // e.g. L"W:"
    std::wstring isoFallbackRoot;   // optional extracted ISO root for slim WinPEs (Xemom1)
    std::string  firmwareMode = "ALL"; // "UEFI", "BIOS", "ALL"
    std::string  description  = "Windows PE (Persistent Disk)";
    std::string  locale       = "en-US";
    bool         winpeMode    = true;
    int          archCode     = 9; // 9=x64, 0=x86, 12=ARM64
    // Optional kernel & boot flags (Test Mode, Integrity Checks, Legacy F8, Hypervisor, etc.)
    bool         testSigning       = false;
    bool         noIntegrityChecks = false;
    bool         legacyBootMenu    = false;
    bool         detectHal         = true;
    bool         disableHypervisor = false;
    bool         kernelDebug       = false;
    bool         verboseSos        = false;
    bool         bootLog           = false;
    uint64_t     timeoutSec        = 0;
};

static inline void EnsureDirRecursiveW(const std::wstring& dir) {
    for (size_t i = 3; i < dir.size(); ++i) {
        if (dir[i] == L'\\' || dir[i] == L'/') {
            CreateDirectoryW(dir.substr(0, i).c_str(), NULL);
        }
    }
    CreateDirectoryW(dir.c_str(), NULL);
}

static inline bool CopyDirFilesIfExistW(const std::wstring& srcDir, const std::wstring& dstDir) {
    DWORD a = GetFileAttributesW(srcDir.c_str());
    if (a == INVALID_FILE_ATTRIBUTES || !(a & FILE_ATTRIBUTE_DIRECTORY)) return false;
    EnsureDirRecursiveW(dstDir);
    WIN32_FIND_DATAW fd;
    HANDLE h = FindFirstFileW((srcDir + L"\\*").c_str(), &fd);
    if (h == INVALID_HANDLE_VALUE) return false;
    int copied = 0;
    do {
        if (fd.dwFileAttributes & FILE_ATTRIBUTE_DIRECTORY) continue;
        if (CopyFileW((srcDir + L"\\" + fd.cFileName).c_str(),
                      (dstDir + L"\\" + fd.cFileName).c_str(), FALSE)) {
            ++copied;
        }
    } while (FindNextFileW(h, &fd));
    FindClose(h);
    return copied > 0;
}

static inline bool RunNativeBcdBootWin32(const NativeBcdBootOptions& opt, LogCallback onLog) {
    auto log = [&](const std::string& s) { if (onLog) onLog(s); };
    auto fileOk = [](const std::wstring& p) -> bool {
        DWORD a = GetFileAttributesW(p.c_str());
        return a != INVALID_FILE_ATTRIBUTES && !(a & FILE_ATTRIBUTE_DIRECTORY);
    };
    auto toUtf8 = [](const std::wstring& w) -> std::string {
        int n = WideCharToMultiByte(CP_UTF8, 0, w.c_str(), -1, NULL, 0, NULL, NULL);
        if (n <= 0) return "";
        std::string s(n - 1, '\0');
        WideCharToMultiByte(CP_UTF8, 0, w.c_str(), -1, &s[0], n, NULL, NULL);
        return s;
    };

    std::wstring winDir = opt.winDir;
    while (winDir.size() > 3 && (winDir.back() == L'\\' || winDir.back() == L'/')) winDir.pop_back();
    std::wstring esp = opt.espDrive;
    if (esp.size() >= 2 && esp[1] == L':') esp = esp.substr(0, 2);

    std::string fw = ToLowerAscii(opt.firmwareMode);
    bool doUefi = (fw == "uefi" || fw == "all");
    bool doBios = (fw == "bios" || fw == "all");

    BcdPartitionLocator espLoc = QueryWin32VolumeLocator(esp);
    BcdPartitionLocator osLoc  = QueryWin32VolumeLocator(winDir.substr(0, 2));
    if (!espLoc.valid) log("[WARN] Could not query GPT/MBR geometry for ESP " + toUtf8(esp) + " (falling back to boot device)");
    if (!osLoc.valid)  log("[WARN] Could not query GPT/MBR geometry for OS " + toUtf8(winDir.substr(0, 2)));

    // Auto-detect real architecture from winload if available
    int arch = opt.archCode;
    std::wstring winloadEfiPath = L"\\Windows\\System32\\winload.efi";
    if (!fileOk(winDir + L"\\System32\\winload.efi") && fileOk(winDir + L"\\System32\\Boot\\winload.efi")) {
        winloadEfiPath = L"\\Windows\\System32\\Boot\\winload.efi";
    }
    std::wstring winloadBiosPath = L"\\Windows\\System32\\winload.exe";
    if (!fileOk(winDir + L"\\System32\\winload.exe") && fileOk(winDir + L"\\System32\\Boot\\winload.exe")) {
        winloadBiosPath = L"\\Windows\\System32\\Boot\\winload.exe";
    }

    bool anyOk = false;

    // --- 1. UEFI Boot Setup ---
    if (doUefi) {
        std::vector<std::wstring> efiSrcs = {
            winDir + L"\\Boot\\EFI\\bootmgfw.efi",
            winDir + L"\\Boot\\EFI\\bootx64.efi",
        };
        if (!opt.isoFallbackRoot.empty()) {
            efiSrcs.push_back(opt.isoFallbackRoot + L"\\efi\\microsoft\\boot\\bootmgfw.efi");
            efiSrcs.push_back(opt.isoFallbackRoot + L"\\efi\\boot\\bootx64.efi");
            efiSrcs.push_back(opt.isoFallbackRoot + L"\\efi\\boot\\bootia32.efi");
            efiSrcs.push_back(opt.isoFallbackRoot + L"\\bootmgr.efi");
        }
        // Fallback: host C:\Windows\Boot\EFI\bootmgfw.efi (same trick Windows bcdboot uses)
        wchar_t hostWin[MAX_PATH] = {};
        if (GetWindowsDirectoryW(hostWin, MAX_PATH) > 0) {
            efiSrcs.push_back(std::wstring(hostWin) + L"\\Boot\\EFI\\bootmgfw.efi");
        }

        std::wstring foundBootmgfw;
        for (const auto& c : efiSrcs) {
            if (fileOk(c)) { foundBootmgfw = c; break; }
        }

        if (!foundBootmgfw.empty()) {
            std::wstring msBootDir  = esp + L"\\EFI\\Microsoft\\Boot";
            std::wstring efiBootDir = esp + L"\\EFI\\Boot";
            EnsureDirRecursiveW(msBootDir);
            EnsureDirRecursiveW(efiBootDir);

            const wchar_t* fallbackEfiName = (arch == 0) ? L"bootia32.efi" : (arch == 12 ? L"bootaa64.efi" : L"bootx64.efi");
            CopyFileW(foundBootmgfw.c_str(), (msBootDir + L"\\bootmgfw.efi").c_str(), FALSE);
            CopyFileW(foundBootmgfw.c_str(), (efiBootDir + L"\\" + fallbackEfiName).c_str(), FALSE);
            CopyDirFilesIfExistW(winDir + L"\\Boot\\Fonts", msBootDir + L"\\Fonts");
            CopyDirFilesIfExistW(winDir + L"\\Boot\\EFI\\en-US", msBootDir + L"\\en-US");

            // Seed BCD from BCD-Template if present (optional — PopulateFlatBootBcdStore synthesizes fresh regf if absent!)
            std::wstring bcdOut = msBootDir + L"\\BCD";
            std::wstring tmpl = winDir + L"\\System32\\config\\BCD-Template";
            if (fileOk(tmpl)) CopyFileW(tmpl.c_str(), bcdOut.c_str(), FALSE);
            else DeleteFileW(bcdOut.c_str());

            FlatBootBcdConfig cfg;
            cfg.bcdFilePath       = toUtf8(bcdOut);
            cfg.espLocator        = espLoc;
            cfg.osLocator         = osLoc;
            cfg.isUefi            = true;
            cfg.winloadPath       = toUtf8(winloadEfiPath);
            cfg.description       = opt.description;
            cfg.locale            = opt.locale;
            cfg.winpeMode         = opt.winpeMode;
            cfg.testSigning       = opt.testSigning;
            cfg.noIntegrityChecks = opt.noIntegrityChecks;
            cfg.legacyBootMenu    = opt.legacyBootMenu;
            cfg.detectHal         = opt.detectHal;
            cfg.disableHypervisor = opt.disableHypervisor;
            cfg.kernelDebug       = opt.kernelDebug;
            cfg.verboseSos        = opt.verboseSos;
            cfg.bootLog           = opt.bootLog;
            cfg.timeoutSec        = opt.timeoutSec;
            if (PopulateFlatBootBcdStore(cfg, onLog)) {
                log("[OK] Native C++ bcdboot deployed UEFI boot files & BCD -> " + toUtf8(esp) + "\\EFI\\Microsoft\\Boot\\BCD");
                anyOk = true;
            }
        } else {
            log("[WARN] Native bcdboot: bootmgfw.efi not found for UEFI target");
        }
    }

    // --- 2. Legacy BIOS Boot Setup ---
    if (doBios) {
        std::vector<std::wstring> biosSrcs = {
            winDir + L"\\Boot\\PCAT\\bootmgr",
        };
        if (!opt.isoFallbackRoot.empty()) {
            biosSrcs.push_back(opt.isoFallbackRoot + L"\\bootmgr");
        }
        wchar_t hostWin[MAX_PATH] = {};
        if (GetWindowsDirectoryW(hostWin, MAX_PATH) > 0) {
            biosSrcs.push_back(std::wstring(hostWin) + L"\\Boot\\PCAT\\bootmgr");
        }

        std::wstring foundBootmgr;
        for (const auto& c : biosSrcs) {
            if (fileOk(c)) { foundBootmgr = c; break; }
        }

        if (!foundBootmgr.empty()) {
            std::wstring bootDir = esp + L"\\Boot";
            EnsureDirRecursiveW(bootDir);
            CopyFileW(foundBootmgr.c_str(), (esp + L"\\bootmgr").c_str(), FALSE);
            CopyDirFilesIfExistW(winDir + L"\\Boot\\Fonts", bootDir + L"\\Fonts");
            CopyDirFilesIfExistW(winDir + L"\\Boot\\PCAT\\en-US", bootDir + L"\\en-US");

            std::wstring bcdOut = bootDir + L"\\BCD";
            std::wstring tmpl = winDir + L"\\System32\\config\\BCD-Template";
            if (fileOk(tmpl)) CopyFileW(tmpl.c_str(), bcdOut.c_str(), FALSE);
            else DeleteFileW(bcdOut.c_str());

            FlatBootBcdConfig cfg;
            cfg.bcdFilePath       = toUtf8(bcdOut);
            cfg.espLocator        = espLoc;
            cfg.osLocator         = osLoc;
            cfg.isUefi            = false;
            cfg.winloadPath       = toUtf8(winloadBiosPath);
            cfg.description       = opt.description;
            cfg.locale            = opt.locale;
            cfg.winpeMode         = opt.winpeMode;
            cfg.testSigning       = opt.testSigning;
            cfg.noIntegrityChecks = opt.noIntegrityChecks;
            cfg.legacyBootMenu    = opt.legacyBootMenu;
            cfg.detectHal         = opt.detectHal;
            cfg.disableHypervisor = opt.disableHypervisor;
            cfg.kernelDebug       = opt.kernelDebug;
            cfg.verboseSos        = opt.verboseSos;
            cfg.bootLog           = opt.bootLog;
            cfg.timeoutSec        = opt.timeoutSec;
            if (PopulateFlatBootBcdStore(cfg, onLog)) {
                std::string bsLog;
                ApplyBootsectNt60(toUtf8(esp), !espLoc.isGpt, bsLog);
                log("[OK] Native C++ bcdboot deployed BIOS bootmgr & BCD -> " + toUtf8(esp) + "\\Boot\\BCD (" + bsLog + ")");
                anyOk = true;
            }
        }
    }

    return anyOk;
}
#endif // _WIN32

} // namespace bootutil
} // namespace winpe
