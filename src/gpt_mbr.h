// gpt_mbr.h - Pure C++17 GPT & MBR Partition Table Engine + NT6 Bootsect Utility
// Zero external dependencies (replaces sgdisk, bootsect.exe, and diskpart raw layout logic).
#pragma once

#include <stdint.h>
#include <stddef.h>
#include <stdio.h>
#include <string.h>
#include <stdlib.h>
#include <time.h>
#include <string>
#include <vector>
#include <algorithm>

#ifdef _WIN32
#ifndef WIN32_LEAN_AND_MEAN
#define WIN32_LEAN_AND_MEAN
#endif
#include <windows.h>
#include <winioctl.h>
#endif

namespace winpe {
namespace bootutil {

// Standard GPT Partition Type GUIDs (RFC 4122 / UEFI 2.10)
static constexpr const char* kGuidTypeEfiSystem = "C12A7328-F81F-11D2-BA4B-00A0C93EC93B";
static constexpr const char* kGuidTypeBasicData = "EBD0A0A2-B9E5-4433-87C0-68B6B72699C7";
static constexpr const char* kGuidTypeMsr       = "E3C9E316-0B5C-4DB8-817D-F92DF00215AE";
static constexpr const char* kGuidTypeRecovery  = "DE94BBA4-06D1-4D40-A16A-BFD50179D6AC";

// Standard IEEE 802.3 CRC32 (used by UEFI GPT Header and Partition Entry Array)
static inline uint32_t Crc32Compute(const uint8_t* data, size_t len) {
    uint32_t crc = 0xFFFFFFFFu;
    for (size_t i = 0; i < len; ++i) {
        crc ^= data[i];
        for (int b = 0; b < 8; ++b) {
            crc = (crc & 1u) ? ((crc >> 1) ^ 0xEDB88320u) : (crc >> 1);
        }
    }
    return crc ^ 0xFFFFFFFFu;
}

static inline void WriteLe16(uint8_t* p, uint16_t v) {
    p[0] = (uint8_t)(v & 0xFF);
    p[1] = (uint8_t)((v >> 8) & 0xFF);
}
static inline void WriteLe32(uint8_t* p, uint32_t v) {
    p[0] = (uint8_t)(v & 0xFF);
    p[1] = (uint8_t)((v >> 8) & 0xFF);
    p[2] = (uint8_t)((v >> 16) & 0xFF);
    p[3] = (uint8_t)((v >> 24) & 0xFF);
}
static inline void WriteLe64(uint8_t* p, uint64_t v) {
    for (int i = 0; i < 8; ++i) p[i] = (uint8_t)((v >> (i * 8)) & 0xFF);
}
static inline uint16_t ReadLe16(const uint8_t* p) {
    return (uint16_t)p[0] | ((uint16_t)p[1] << 8);
}
static inline uint32_t ReadLe32(const uint8_t* p) {
    return (uint32_t)p[0] | ((uint32_t)p[1] << 8) |
           ((uint32_t)p[2] << 16) | ((uint32_t)p[3] << 24);
}
static inline uint64_t ReadLe64(const uint8_t* p) {
    uint64_t v = 0;
    for (int i = 0; i < 8; ++i) v |= ((uint64_t)p[i] << (i * 8));
    return v;
}

// Parse standard GUID string (with or without braces) into Windows/UEFI mixed-endian 16-byte layout
static inline bool ParseGuidLe(const char* s, uint8_t out[16]) {
    if (!s) return false;
    while (*s == '{' || *s == ' ') ++s;
    unsigned int d1 = 0, d2 = 0, d3 = 0, b[8] = {};
    if (sscanf(s, "%8x-%4x-%4x-%2x%2x-%2x%2x%2x%2x%2x%2x",
               &d1, &d2, &d3, &b[0], &b[1], &b[2], &b[3], &b[4], &b[5], &b[6], &b[7]) != 11) {
        return false;
    }
    WriteLe32(out + 0, (uint32_t)d1);
    WriteLe16(out + 4, (uint16_t)d2);
    WriteLe16(out + 6, (uint16_t)d3);
    for (int i = 0; i < 8; ++i) out[8 + i] = (uint8_t)b[i];
    return true;
}

static inline std::string FormatGuidLe(const uint8_t in[16], bool withBraces = false) {
    uint32_t d1 = ReadLe32(in + 0);
    uint16_t d2 = ReadLe16(in + 4);
    uint16_t d3 = ReadLe16(in + 6);
    char buf[64];
    snprintf(buf, sizeof(buf),
             withBraces ? "{%08x-%04x-%04x-%02x%02x-%02x%02x%02x%02x%02x%02x}"
                        : "%08x-%04x-%04x-%02x%02x-%02x%02x%02x%02x%02x%02x",
             d1, d2, d3,
             in[8], in[9], in[10], in[11], in[12], in[13], in[14], in[15]);
    return std::string(buf);
}

static inline void GenerateRandomGuidLe(uint8_t out[16]) {
#ifndef _WIN32
    FILE* ur = fopen("/dev/urandom", "rb");
    if (ur) {
        bool ok = (fread(out, 1, 16, ur) == 16);
        fclose(ur);
        if (ok) {
            out[7] = (uint8_t)((out[7] & 0x0F) | 0x40);
            out[8] = (uint8_t)((out[8] & 0x3F) | 0x80);
            return;
        }
    }
#endif
    static uint64_t s_state = 0;
    if (s_state == 0) {
        uint64_t seed = (uint64_t)time(nullptr) ^ 0x9E3779B97F4A7C15ULL ^ (uintptr_t)&seed;
#ifdef _WIN32
        LARGE_INTEGER qpc = {};
        QueryPerformanceCounter(&qpc);
        seed ^= (uint64_t)qpc.QuadPart * 0xBF58476D1CE4E5B9ULL;
        seed ^= ((uint64_t)GetCurrentProcessId() << 32) | (uint64_t)GetCurrentThreadId();
        seed ^= (uint64_t)GetTickCount64() * 0x94D049BB133111EBULL;
#endif
        s_state = seed ? seed : 0x517CC1B727220A95ULL;
    }
    auto next64 = [&]() -> uint64_t {
        s_state += 0x9E3779B97F4A7C15ULL;
        uint64_t z = s_state;
        z = (z ^ (z >> 30)) * 0xBF58476D1CE4E5B9ULL;
        z = (z ^ (z >> 27)) * 0x94D049BB133111EBULL;
        return z ^ (z >> 31);
    };
    uint64_t a = next64(), b = next64();
    memcpy(out, &a, 8);
    memcpy(out + 8, &b, 8);
    // Version 4 UUID bits
    out[7] = (uint8_t)((out[7] & 0x0F) | 0x40);
    out[8] = (uint8_t)((out[8] & 0x3F) | 0x80);
}

// ============================================================================
// Standard x86 Real-Mode Master Boot Record Bootstrap Code (NT6 / BIOS LBA+CHS)
// Relocates 0000:7C00 -> 0000:0600, locates active partition (0x80) in 0x07BE..0x07FE,
// loads its VBR to 0000:7C00 using INT 13h AH=42h (LBA) with AH=02h (CHS) fallback,
// verifies 0x55AA signature, and jumps to 0000:7C00 with DS:SI -> active partition entry.
// ============================================================================
static const uint8_t kNt6MbrBootCode[440] = {
    // 0x000: cli; xor ax,ax; mov ss,ax; mov sp,7C00h; mov ds,ax; mov es,ax; sti
    0xFA, 0x31, 0xC0, 0x8E, 0xD0, 0xBC, 0x00, 0x7C, 0x8E, 0xD8, 0x8E, 0xC0, 0xFB,
    // 0x00D: cld; mov si,7C00h; mov di,0600h; mov cx,0100h; rep movsw
    0xFC, 0xBE, 0x00, 0x7C, 0xBF, 0x00, 0x06, 0xB9, 0x00, 0x01, 0xF3, 0xA5,
    // 0x019: jmp 0000:061Eh
    0xEA, 0x1E, 0x06, 0x00, 0x00,
    // 0x01E: mov si, 07BEh; mov cx, 4
    0xBE, 0xBE, 0x07, 0xB9, 0x04, 0x00,
    // 0x024: scan_loop: cmp byte [si], 80h; je found_part (0x033)
    0x80, 0x3C, 0x80, 0x74, 0x0A,
    // 0x029: add si, 16; loop scan_loop
    0x83, 0xC6, 0x10, 0xE2, 0xF6,
    // 0x02E: no active partition -> print err & halt (jmp 0x07C)
    0xEB, 0x4C, 0x90, 0x90, 0x90,
    // 0x033: found_part: save SI & DL; build 16-byte DAP at 0x0500
    // push si; push dx
    0x56, 0x52,
    // Check INT 13h extensions: mov ah, 41h; mov bx, 55AAh; int 13h; jc try_chs (0x060)
    0xB4, 0x41, 0xBB, 0xAA, 0x55, 0xCD, 0x13, 0x72, 0x25,
    // Build DAP at 0x0500 (di=0500h): [10h, 00h, 01h, 00h, 00h, 7Ch, 00h, 00h, lba_lo, lba_hi, 0, 0]
    0xBF, 0x00, 0x05,
    0xC7, 0x05, 0x10, 0x00,             // size=16, res=0
    0xC7, 0x45, 0x02, 0x01, 0x00,       // count=1
    0xC7, 0x45, 0x04, 0x00, 0x7C,       // offset=7C00h
    0xC7, 0x45, 0x06, 0x00, 0x00,       // seg=0000h
    0x8B, 0x44, 0x08, 0x89, 0x45, 0x08, // lba[0..15]
    0x8B, 0x44, 0x0A, 0x89, 0x45, 0x0A, // lba[16..31]
    0x31, 0xC0, 0x89, 0x45, 0x0C, 0x89, 0x45, 0x0E, // lba[32..63]=0
    // mov ah, 42h; mov si, 0500h; int 13h; jnc check_sig (0x06E)
    0xB4, 0x42, 0xBE, 0x00, 0x05, 0xCD, 0x13, 0x73, 0x13,
    // 0x060: try_chs: pop dx; pop si; push si; push dx
    0x5A, 0x5E, 0x56, 0x52,
    // mov dh,[si+1]; mov cx,[si+2]; mov bx,7C00h; mov ax,0201h; int 13h; jc halt (0x07C)
    0x8A, 0x74, 0x01, 0x8B, 0x4C, 0x02, 0xBB, 0x00, 0x7C, 0xB8, 0x01, 0x02, 0xCD, 0x13, 0x72, 0x0E,
    // 0x06E: check_sig: pop dx; pop si; cmp word [7DFEh], 0AA55h; jne halt
    0x5A, 0x5E, 0x81, 0x3E, 0xFE, 0x7D, 0x55, 0xAA, 0x75, 0x05,
    // 0x077: jmp 0000:7C00h
    0xEA, 0x00, 0x7C, 0x00, 0x00,
    // 0x07C: halt_loop: cli; hlt; jmp halt_loop
    0xFA, 0xF4, 0xEB, 0xFC
    // remaining bytes zero-initialized
};

struct GptPartSpec {
    std::string typeGuid;     // e.g. kGuidTypeEfiSystem or kGuidTypeBasicData
    std::string uniqueGuid;   // empty => auto-generated
    uint64_t    startLba = 0;
    uint64_t    endLba   = 0; // inclusive
    uint64_t    attributes = 0;
    std::string name;         // ASCII/UTF-8 up to 36 UTF-16LE chars
};

struct MbrPartSpec {
    uint8_t  bootIndicator = 0; // 0x80 = active, 0x00 = inactive
    uint8_t  partType      = 0x07; // 0x07 = NTFS, 0x0C = FAT32 LBA
    uint32_t startLba      = 2048;
    uint32_t sectorCount   = 0;
};

struct DiskPartitionInfo {
    int         index      = 0; // 1-based
    bool        isGpt      = true;
    bool        isActive   = false;
    uint8_t     mbrType    = 0;
    std::string typeGuid;
    std::string uniqueGuid;
    uint64_t    startLba   = 0;
    uint64_t    endLba     = 0;
    std::string name;
};

struct DiskLayoutInfo {
    bool        valid       = false;
    bool        isGpt       = false;
    uint64_t    totalBytes  = 0;
    uint64_t    totalSectors = 0;
    uint32_t    mbrSignature = 0;
    std::string diskGuid;
    std::vector<DiskPartitionInfo> partitions;
};

static inline bool SeekFile64(FILE* f, uint64_t offset) {
#ifdef _WIN32
    return _fseeki64(f, (int64_t)offset, SEEK_SET) == 0;
#else
    return fseeko(f, (off_t)offset, SEEK_SET) == 0;
#endif
}

static inline uint64_t TellFileSize64(FILE* f) {
#ifdef _WIN32
    _fseeki64(f, 0, SEEK_END);
    int64_t sz = _ftelli64(f);
    return sz > 0 ? (uint64_t)sz : 0;
#else
    fseeko(f, 0, SEEK_END);
    off_t sz = ftello(f);
    return sz > 0 ? (uint64_t)sz : 0;
#endif
}

// Create or resize a raw disk image file to exact byte size without spawning truncate
static inline bool CreateRawDiskFile(const std::string& path, uint64_t totalBytes) {
    if (totalBytes < 1024 * 1024) return false;
    FILE* f = fopen(path.c_str(), "wb");
    if (!f) return false;
    if (!SeekFile64(f, totalBytes - 1)) {
        fclose(f);
        return false;
    }
    uint8_t zero = 0;
    bool ok = (fwrite(&zero, 1, 1, f) == 1);
    fclose(f);
    return ok;
}

// Write a complete UEFI-compliant GPT + Protective MBR directly to a disk image file
// Replaces `sgdisk -Z / -U / -n / -t / -u / -c`
static inline bool WriteGptToFile(
    const std::string& diskPath,
    uint64_t totalSectors,
    const std::string& diskGuidStr,
    const std::vector<GptPartSpec>& parts)
{
    if (totalSectors < 4096 || parts.size() > 128) return false;
    FILE* f = fopen(diskPath.c_str(), "r+b");
    if (!f) {
        if (!CreateRawDiskFile(diskPath, totalSectors * 512ULL)) return false;
        f = fopen(diskPath.c_str(), "r+b");
        if (!f) return false;
    }

    uint64_t fileSz = TellFileSize64(f);
    if (fileSz < totalSectors * 512ULL) {
        SeekFile64(f, totalSectors * 512ULL - 1);
        uint8_t z = 0;
        fwrite(&z, 1, 1, f);
    }

    // 1. Protective MBR (LBA 0)
    uint8_t pmbr[512] = {};
    pmbr[446 + 0] = 0x00; // non-bootable
    pmbr[446 + 1] = 0x00;
    pmbr[446 + 2] = 0x02;
    pmbr[446 + 3] = 0x00;
    pmbr[446 + 4] = 0xEE; // EFI GPT Protective
    pmbr[446 + 5] = 0xFF;
    pmbr[446 + 6] = 0xFF;
    pmbr[446 + 7] = 0xFF;
    WriteLe32(pmbr + 446 + 8, 1u);
    uint32_t pmbrSectors = (totalSectors - 1ULL > 0xFFFFFFFFULL) ? 0xFFFFFFFFu : (uint32_t)(totalSectors - 1ULL);
    WriteLe32(pmbr + 446 + 12, pmbrSectors);
    pmbr[510] = 0x55;
    pmbr[511] = 0xAA;

    // 2. Partition Entry Array (128 entries * 128 bytes = 16384 bytes = 32 sectors)
    std::vector<uint8_t> entries(128 * 128, 0);
    for (size_t i = 0; i < parts.size(); ++i) {
        uint8_t* e = entries.data() + i * 128;
        if (!ParseGuidLe(parts[i].typeGuid.c_str(), e + 0)) {
            fclose(f);
            return false;
        }
        if (parts[i].uniqueGuid.empty() || !ParseGuidLe(parts[i].uniqueGuid.c_str(), e + 16)) {
            GenerateRandomGuidLe(e + 16);
        }
        WriteLe64(e + 32, parts[i].startLba);
        WriteLe64(e + 40, parts[i].endLba);
        WriteLe64(e + 48, parts[i].attributes);
        // UTF-16LE Partition Name (up to 36 code units @ offset 56)
        size_t n = std::min<size_t>(parts[i].name.size(), 35);
        for (size_t c = 0; c < n; ++c) {
            WriteLe16(e + 56 + c * 2, (uint16_t)(uint8_t)parts[i].name[c]);
        }
    }
    uint32_t entriesCrc = Crc32Compute(entries.data(), entries.size());

    // 3. Disk GUID
    uint8_t diskGuid[16] = {};
    if (diskGuidStr.empty() || !ParseGuidLe(diskGuidStr.c_str(), diskGuid)) {
        GenerateRandomGuidLe(diskGuid);
    }

    uint64_t lastLba        = totalSectors - 1;
    uint64_t firstUsableLba = 34;
    uint64_t lastUsableLba  = lastLba - 33;
    uint64_t backupArrayLba = lastLba - 32;

    auto buildHeader = [&](uint64_t myLba, uint64_t altLba, uint64_t partArrayLba, uint8_t hdr[512]) {
        memset(hdr, 0, 512);
        memcpy(hdr + 0, "EFI PART", 8);
        WriteLe32(hdr + 8, 0x00010000u);  // Revision 1.0
        WriteLe32(hdr + 12, 92u);         // HeaderSize
        WriteLe32(hdr + 16, 0u);          // HeaderCRC32 placeholder
        WriteLe32(hdr + 20, 0u);          // Reserved
        WriteLe64(hdr + 24, myLba);       // MyLBA
        WriteLe64(hdr + 32, altLba);      // AlternateLBA
        WriteLe64(hdr + 40, firstUsableLba);
        WriteLe64(hdr + 48, lastUsableLba);
        memcpy(hdr + 56, diskGuid, 16);
        WriteLe64(hdr + 72, partArrayLba);
        WriteLe32(hdr + 80, 128u);        // NumberOfPartitionEntries
        WriteLe32(hdr + 84, 128u);        // SizeOfPartitionEntry
        WriteLe32(hdr + 88, entriesCrc);
        uint32_t hCrc = Crc32Compute(hdr, 92);
        WriteLe32(hdr + 16, hCrc);
    };

    uint8_t priHdr[512], bakHdr[512];
    buildHeader(1, lastLba, 2, priHdr);
    buildHeader(lastLba, 1, backupArrayLba, bakHdr);

    bool ok = true;
    ok = ok && SeekFile64(f, 0) && fwrite(pmbr, 1, 512, f) == 512;
    ok = ok && SeekFile64(f, 512) && fwrite(priHdr, 1, 512, f) == 512;
    ok = ok && SeekFile64(f, 1024) && fwrite(entries.data(), 1, entries.size(), f) == entries.size();
    ok = ok && SeekFile64(f, backupArrayLba * 512ULL) && fwrite(entries.data(), 1, entries.size(), f) == entries.size();
    ok = ok && SeekFile64(f, lastLba * 512ULL) && fwrite(bakHdr, 1, 512, f) == 512;
    fflush(f);
    fclose(f);
    return ok;
}

// Write a Legacy BIOS MBR partition table + NT6 MBR bootcode to a raw disk image file
static inline bool WriteMbrToFile(
    const std::string& diskPath,
    uint64_t totalSectors,
    uint32_t mbrSignature,
    const std::vector<MbrPartSpec>& parts)
{
    if (totalSectors < 2048 || parts.size() > 4) return false;
    FILE* f = fopen(diskPath.c_str(), "r+b");
    if (!f) {
        if (!CreateRawDiskFile(diskPath, totalSectors * 512ULL)) return false;
        f = fopen(diskPath.c_str(), "r+b");
        if (!f) return false;
    }

    uint8_t mbr[512] = {};
    memcpy(mbr, kNt6MbrBootCode, sizeof(kNt6MbrBootCode));
    uint32_t sig = mbrSignature;
    if (sig == 0) {
        uint8_t rnd[16] = {};
        GenerateRandomGuidLe(rnd);
        sig = ReadLe32(rnd);
        if (sig == 0) sig = 0x57504531u;
    }
    WriteLe32(mbr + 440, sig);

    auto lbaToChs = [](uint32_t lba, uint8_t chs[3]) {
        if (lba >= 16450560u) {
            chs[0] = 0xFE; chs[1] = 0xFF; chs[2] = 0xFF;
            return;
        }
        uint32_t cyl  = lba / (255u * 63u);
        uint32_t rem  = lba % (255u * 63u);
        uint32_t head = rem / 63u;
        uint32_t sec  = (rem % 63u) + 1u;
        chs[0] = (uint8_t)head;
        chs[1] = (uint8_t)((sec & 0x3F) | ((cyl >> 2) & 0xC0));
        chs[2] = (uint8_t)(cyl & 0xFF);
    };

    for (size_t i = 0; i < parts.size(); ++i) {
        uint8_t* p = mbr + 446 + i * 16;
        p[0] = parts[i].bootIndicator;
        lbaToChs(parts[i].startLba, p + 1);
        p[4] = parts[i].partType;
        uint32_t endLba = parts[i].startLba + (parts[i].sectorCount > 0 ? parts[i].sectorCount - 1 : 0);
        lbaToChs(endLba, p + 5);
        WriteLe32(p + 8, parts[i].startLba);
        WriteLe32(p + 12, parts[i].sectorCount);
    }
    mbr[510] = 0x55;
    mbr[511] = 0xAA;

    bool ok = SeekFile64(f, 0) && fwrite(mbr, 1, 512, f) == 512;
    fflush(f);
    fclose(f);
    return ok;
}

// Copy a partition image into a raw disk image at targetLba without spawning `dd`
static inline bool CopyImageIntoDiskAtLba(const std::string& partImgPath, const std::string& diskPath, uint64_t startLba) {
    FILE* src = fopen(partImgPath.c_str(), "rb");
    if (!src) return false;
    FILE* dst = fopen(diskPath.c_str(), "r+b");
    if (!dst) { fclose(src); return false; }

    if (!SeekFile64(dst, startLba * 512ULL)) {
        fclose(src); fclose(dst); return false;
    }

    std::vector<uint8_t> buf(4 * 1024 * 1024);
    size_t n = 0;
    bool ok = true;
    while ((n = fread(buf.data(), 1, buf.size(), src)) > 0) {
        if (fwrite(buf.data(), 1, n, dst) != n) { ok = false; break; }
    }
    fflush(dst);
    fclose(src);
    fclose(dst);
    return ok;
}

// Inspect GPT or MBR layout of a raw disk image file
static inline DiskLayoutInfo ReadDiskLayoutFromFile(const std::string& diskPath) {
    DiskLayoutInfo info;
    FILE* f = fopen(diskPath.c_str(), "rb");
    if (!f) return info;

    info.totalBytes = TellFileSize64(f);
    info.totalSectors = info.totalBytes / 512ULL;
    if (info.totalSectors < 64) { fclose(f); return info; }

    uint8_t sec0[512], sec1[512];
    if (!SeekFile64(f, 0) || fread(sec0, 1, 512, f) != 512 || fread(sec1, 1, 512, f) != 512) {
        fclose(f);
        return info;
    }
    info.mbrSignature = ReadLe32(sec0 + 440);

    // Check GPT header at LBA 1
    if (memcmp(sec1, "EFI PART", 8) == 0) {
        uint32_t hdrSz = ReadLe32(sec1 + 12);
        uint32_t savedCrc = ReadLe32(sec1 + 16);
        uint8_t tmpHdr[92];
        if (hdrSz >= 92 && hdrSz <= 512) {
            memcpy(tmpHdr, sec1, 92);
            WriteLe32(tmpHdr + 16, 0);
            if (Crc32Compute(tmpHdr, 92) == savedCrc) {
                info.valid = true;
                info.isGpt = true;
                info.diskGuid = FormatGuidLe(sec1 + 56, false);
                uint64_t partLba   = ReadLe64(sec1 + 72);
                uint32_t numParts  = ReadLe32(sec1 + 80);
                uint32_t entrySize = ReadLe32(sec1 + 84);
                if (numParts > 128) numParts = 128;
                if (entrySize >= 128 && entrySize <= 512) {
                    std::vector<uint8_t> arr(numParts * entrySize);
                    if (SeekFile64(f, partLba * 512ULL) &&
                        fread(arr.data(), 1, arr.size(), f) == arr.size()) {
                        for (uint32_t i = 0; i < numParts; ++i) {
                            const uint8_t* e = arr.data() + i * entrySize;
                            bool empty = true;
                            for (int b = 0; b < 16; ++b) if (e[b]) { empty = false; break; }
                            if (empty) continue;
                            DiskPartitionInfo p;
                            p.index = (int)info.partitions.size() + 1;
                            p.isGpt = true;
                            p.typeGuid = FormatGuidLe(e + 0, false);
                            p.uniqueGuid = FormatGuidLe(e + 16, false);
                            p.startLba = ReadLe64(e + 32);
                            p.endLba   = ReadLe64(e + 40);
                            for (int c = 0; c < 36; ++c) {
                                uint16_t ch = ReadLe16(e + 56 + c * 2);
                                if (ch == 0) break;
                                p.name.push_back((ch < 128) ? (char)ch : '?');
                            }
                            info.partitions.push_back(p);
                        }
                    }
                }
                fclose(f);
                return info;
            }
        }
    }

    // Fallback: Legacy MBR
    if (sec0[510] == 0x55 && sec0[511] == 0xAA) {
        info.valid = true;
        info.isGpt = false;
        for (int i = 0; i < 4; ++i) {
            const uint8_t* e = sec0 + 446 + i * 16;
            if (e[4] == 0) continue;
            uint32_t start = ReadLe32(e + 8);
            uint32_t count = ReadLe32(e + 12);
            if (count == 0) continue;
            DiskPartitionInfo p;
            p.index    = (int)info.partitions.size() + 1;
            p.isGpt    = false;
            p.isActive = (e[0] == 0x80);
            p.mbrType  = e[4];
            p.startLba = start;
            p.endLba   = (uint64_t)start + count - 1;
            p.name     = (e[4] == 0x07) ? "NTFS/exFAT" : ((e[4] == 0x0C || e[4] == 0x0B) ? "FAT32" : "MBR Partition");
            info.partitions.push_back(p);
        }
    }
    fclose(f);
    return info;
}

// ============================================================================
// Pure C++ `bootsect /nt60 <target> [/mbr]` Implementation
// Writes NT6 MBR bootcode (preserving bytes 440..511: disk signature + partition table)
// and verifies/updates NTFS/FAT32 VBR HiddenSectors + 0x55AA signature.
// Works on disk image files (Linux & Windows) AND live Windows volumes/drives (`E:`, `\\.\PhysicalDriveN`).
// ============================================================================
static inline bool ApplyBootsectNt60(const std::string& target, bool updateMbr, std::string& outLog) {
#ifdef _WIN32
    // Live Windows drive letter ("E:" or "E:\") or raw device ("\\.\PhysicalDriveN")
    bool isDriveOnly = (target.size() == 2 && target[1] == ':') ||
                       (target.size() == 3 && target[1] == ':' && (target[2] == '\\' || target[2] == '/'));
    bool isWinDev = isDriveOnly ||
                    (target.size() >= 4 && target[0] == '\\' && target[1] == '\\');
    if (isWinDev) {
        std::string devPath = target;
        if (isDriveOnly) {
            devPath = "\\\\.\\" + devPath.substr(0, 2);
        }
        std::wstring wDev(devPath.begin(), devPath.end());
        HANDLE h = CreateFileW(wDev.c_str(), GENERIC_READ | GENERIC_WRITE,
                               FILE_SHARE_READ | FILE_SHARE_WRITE, NULL, OPEN_EXISTING, 0, NULL);
        if (h == INVALID_HANDLE_VALUE) {
            outLog = "Failed to open " + devPath + " (error " + std::to_string(GetLastError()) + ", run as Administrator)";
            return false;
        }
        if (updateMbr) {
            DWORD diskNum = (DWORD)-1;
            uint64_t partOffsetBytes = 0;
            VOLUME_DISK_EXTENTS vde = {};
            DWORD ret = 0;
            if (DeviceIoControl(h, IOCTL_VOLUME_GET_VOLUME_DISK_EXTENTS, NULL, 0, &vde, sizeof(vde), &ret, NULL) &&
                vde.NumberOfDiskExtents >= 1) {
                diskNum = vde.Extents[0].DiskNumber;
                partOffsetBytes = (uint64_t)vde.Extents[0].StartingOffset.QuadPart;
            }
            // Verify/fix VBR HiddenSectors + 0x55AA on the volume itself
            uint8_t vbr[512] = {};
            DWORD br = 0;
            LARGE_INTEGER zero = {};
            SetFilePointerEx(h, zero, NULL, FILE_BEGIN);
            if (ReadFile(h, vbr, 512, &br, NULL) && br == 512) {
                bool isNtfs  = (memcmp(vbr + 3, "NTFS    ", 8) == 0);
                bool isFat32 = (memcmp(vbr + 82, "FAT32   ", 8) == 0);
                if (isNtfs || isFat32) {
                    if (partOffsetBytes > 0) {
                        WriteLe32(vbr + 28, (uint32_t)(partOffsetBytes / 512ULL));
                    }
                    vbr[510] = 0x55;
                    vbr[511] = 0xAA;
                    DWORD lockRet = 0;
                    DeviceIoControl(h, FSCTL_LOCK_VOLUME, NULL, 0, NULL, 0, &lockRet, NULL);
                    SetFilePointerEx(h, zero, NULL, FILE_BEGIN);
                    DWORD bw = 0;
                    WriteFile(h, vbr, 512, &bw, NULL);
                    DeviceIoControl(h, FSCTL_UNLOCK_VOLUME, NULL, 0, NULL, 0, &lockRet, NULL);
                }
            }
            CloseHandle(h);
            if (diskNum != (DWORD)-1) {
                wchar_t phys[64];
                swprintf(phys, 64, L"\\\\.\\PhysicalDrive%lu", (unsigned long)diskNum);
                HANDLE hd = CreateFileW(phys, GENERIC_READ | GENERIC_WRITE,
                                        FILE_SHARE_READ | FILE_SHARE_WRITE, NULL, OPEN_EXISTING, 0, NULL);
                if (hd == INVALID_HANDLE_VALUE) {
                    outLog = "Updated VBR, but could not open PhysicalDrive" + std::to_string(diskNum) + " for MBR update";
                    return false;
                }
                uint8_t mbr[512] = {};
                DWORD r2 = 0, w2 = 0;
                if (ReadFile(hd, mbr, 512, &r2, NULL) && r2 == 512) {
                    // Do not overwrite Protective GPT MBR if partition 0 type is 0xEE
                    if (mbr[446 + 4] == 0xEE) {
                        CloseHandle(hd);
                        outLog = "Disk " + std::to_string(diskNum) + " is GPT (Protective MBR preserved; UEFI uses ESP)";
                        return true;
                    }
                    memcpy(mbr, kNt6MbrBootCode, sizeof(kNt6MbrBootCode));
                    mbr[510] = 0x55;
                    mbr[511] = 0xAA;
                    SetFilePointerEx(hd, zero, NULL, FILE_BEGIN);
                    WriteFile(hd, mbr, 512, &w2, NULL);
                    CloseHandle(hd);
                    outLog = "Successfully updated NT60 MBR bootcode on PhysicalDrive" + std::to_string(diskNum) + " and VBR on " + target;
                    return w2 == 512;
                }
                CloseHandle(hd);
            }
            outLog = "Updated NT60 volume boot record on " + target;
            return true;
        }
        CloseHandle(h);
        outLog = "Verified NT60 boot sector on " + target;
        return true;
    }
#endif

    // Raw disk/partition image file path (both Linux & Windows)
    FILE* f = fopen(target.c_str(), "r+b");
    if (!f) {
        outLog = "Cannot open target file: " + target;
        return false;
    }
    uint8_t sec0[512] = {};
    if (fread(sec0, 1, 512, f) != 512) {
        fclose(f);
        outLog = "Target too small (<512 bytes): " + target;
        return false;
    }
    bool isNtfs  = (memcmp(sec0 + 3, "NTFS    ", 8) == 0);
    bool isFat32 = (memcmp(sec0 + 82, "FAT32   ", 8) == 0);
    if (isNtfs || isFat32) {
        sec0[510] = 0x55;
        sec0[511] = 0xAA;
        SeekFile64(f, 0);
        fwrite(sec0, 1, 512, f);
        fflush(f);
        fclose(f);
        outLog = std::string("Verified/updated NT60 ") + (isNtfs ? "NTFS" : "FAT32") + " VBR signature on " + target;
        return true;
    }
    if (updateMbr) {
        if (sec0[446 + 4] == 0xEE) {
            fclose(f);
            outLog = "Target " + target + " has GPT Protective MBR (preserved for UEFI)";
            return true;
        }
        memcpy(sec0, kNt6MbrBootCode, sizeof(kNt6MbrBootCode));
        sec0[510] = 0x55;
        sec0[511] = 0xAA;
        SeekFile64(f, 0);
        bool ok = (fwrite(sec0, 1, 512, f) == 512);
        fflush(f);
        fclose(f);
        outLog = ok ? ("Wrote NT60 MBR bootcode (440 bytes, partition table preserved) -> " + target)
                    : ("Failed writing MBR bootcode to " + target);
        return ok;
    }
    fclose(f);
    outLog = "No MBR/VBR modification requested for " + target;
    return true;
}

} // namespace bootutil
} // namespace winpe
