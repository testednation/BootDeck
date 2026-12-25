// regf_hive.h - Pure C++17 Minimal Windows Registry Hive (regf) Builder for BCD Stores
// Allows `bcdedit /createstore` and `bcdboot` to synthesize a 100% Microsoft-kernel-valid
// BCD registry hive from scratch even when BCD-Template is completely missing!
#pragma once

#include <stdint.h>
#include <stddef.h>
#include <string.h>
#include <stdio.h>
#include <string>
#include <vector>
#include "gpt_mbr.h"

namespace winpe {
namespace bootutil {

// Synthesizes a minimal valid 8192-byte Windows Registry Hive (`regf` + 1 `hbin`)
// with standard BCD schema:
//   Root ("BCD00000000")
//     |- Description
//     |    |- KeyName (REG_SZ) = "BCD00000000"
//     |    |- System  (REG_DWORD) = 1
//     |    |- TreatAsSystem (REG_DWORD) = 1
//     |- Objects
//
// Compatible with Windows `RegLoadKeyW`, Linux `libhivex`, `bootmgfw.efi`, and `bootmgr`.
static inline std::vector<uint8_t> BuildEmptyBcdHiveBytes() {
    std::vector<uint8_t> hive(8192, 0);
    uint8_t* base = hive.data();
    uint8_t* hbin = hive.data() + 4096;

    // --- 1. HBIN header (32 bytes at offset 0 of hbin, i.e. file offset 4096) ---
    memcpy(hbin + 0, "hbin", 4);
    WriteLe32(hbin + 4, 0u);     // Offset from first hbin
    WriteLe32(hbin + 8, 4096u);  // Size of this hbin

    // Simple linear bump allocator inside this single 4096-byte hbin (8-byte aligned cells)
    uint32_t cursor = 0x20; // right after 32-byte hbin header
    auto allocCell = [&](uint32_t payloadSize) -> uint32_t {
        uint32_t total = (4 + payloadSize + 7) & ~7u;
        uint32_t cellOff = cursor;
        int32_t negSize = -(int32_t)total; // negative size = allocated cell in regf
        WriteLe32(hbin + cellOff, (uint32_t)negSize);
        cursor += total;
        return cellOff;
    };

    // Helper: create a `sk` (security descriptor) cell (shared by all keys)
    // Complete RtlValidRelativeSecurityDescriptor-compliant self-relative SECURITY_DESCRIPTOR:
    //   Header (20B) + Owner S-1-5-18 (12B) + Group S-1-5-18 (12B) + DACL (8B hdr + 2x20B ACEs = 48B) = 92B
    uint8_t sd[92] = {};
    sd[0] = 1;                  // Revision = 1
    WriteLe16(sd + 2, 0x8004u); // SE_SELF_RELATIVE | SE_DACL_PRESENT
    WriteLe32(sd + 4, 20u);     // OffsetOwner = 20
    WriteLe32(sd + 8, 32u);     // OffsetGroup = 32
    WriteLe32(sd + 12, 0u);     // OffsetSacl  = 0
    WriteLe32(sd + 16, 44u);    // OffsetDacl  = 44
    // Owner SID: S-1-5-18 (NT AUTHORITY\SYSTEM)
    const uint8_t sidSystem[12]   = { 1, 1, 0, 0, 0, 0, 0, 5, 18, 0, 0, 0 };
    // Everyone SID: S-1-1-0 (World)
    const uint8_t sidEveryone[12] = { 1, 1, 0, 0, 0, 0, 0, 1,  0, 0, 0, 0 };
    memcpy(sd + 20, sidSystem, 12);
    memcpy(sd + 32, sidSystem, 12);
    // ACL Header at +44 (AclRevision=2, AclSize=48, AceCount=2)
    sd[44] = 2;
    WriteLe16(sd + 46, 48u);
    WriteLe16(sd + 48, 2u);
    // ACE 0 at +52: ACCESS_ALLOWED_ACE (type=0, flags=2 CONTAINER_INHERIT, size=20, mask=0x000F003F KEY_ALL_ACCESS, SYSTEM)
    sd[52] = 0; sd[53] = 0x02; WriteLe16(sd + 54, 20u); WriteLe32(sd + 56, 0x000F003Fu);
    memcpy(sd + 60, sidSystem, 12);
    // ACE 1 at +72: ACCESS_ALLOWED_ACE (type=0, flags=2, size=20, mask=0x000F003F, Everyone)
    sd[72] = 0; sd[73] = 0x02; WriteLe16(sd + 74, 20u); WriteLe32(sd + 76, 0x000F003Fu);
    memcpy(sd + 80, sidEveryone, 12);

    uint32_t skCell = allocCell(20 + sizeof(sd));
    {
        uint8_t* p = hbin + skCell + 4;
        memcpy(p + 0, "sk", 2);
        WriteLe16(p + 2, 0);
        WriteLe32(p + 4, skCell); // Flink -> self
        WriteLe32(p + 8, skCell); // Blink -> self
        WriteLe32(p + 12, 3u);    // ReferenceCount (root + Description + Objects)
        WriteLe32(p + 16, (uint32_t)sizeof(sd));
        memcpy(p + 20, sd, sizeof(sd));
    }

    // Helper: allocate UTF-16LE string data cell
    auto allocSzData = [&](const char* ascii, uint32_t& outByteLen) -> uint32_t {
        size_t len = strlen(ascii);
        outByteLen = (uint32_t)((len + 1) * 2);
        uint32_t c = allocCell(outByteLen);
        uint8_t* p = hbin + c + 4;
        for (size_t i = 0; i < len; ++i) WriteLe16(p + i * 2, (uint16_t)(uint8_t)ascii[i]);
        WriteLe16(p + len * 2, 0);
        return c;
    };

    // Helper: allocate a `vk` (value key) cell
    auto allocVk = [&](const char* name, uint32_t type, uint32_t dataLen, uint32_t dataOrOff, bool inlineData) -> uint32_t {
        uint16_t nlen = (uint16_t)strlen(name);
        uint32_t c = allocCell(20 + nlen);
        uint8_t* p = hbin + c + 4;
        memcpy(p + 0, "vk", 2);
        WriteLe16(p + 2, nlen);
        WriteLe32(p + 4, inlineData ? (dataLen | 0x80000000u) : dataLen);
        WriteLe32(p + 8, dataOrOff);
        WriteLe32(p + 12, type);
        WriteLe16(p + 16, 0x0001u); // ASCII name flag
        WriteLe16(p + 18, 0);
        memcpy(p + 20, name, nlen);
        return c;
    };

    // Helper: allocate a `nk` (named key) cell
    auto allocNk = [&](const char* name, uint16_t flags, uint32_t parentCell,
                       uint32_t subkeyCount, uint32_t subkeyListCell,
                       uint32_t valCount, uint32_t valListCell) -> uint32_t {
        uint16_t nlen = (uint16_t)strlen(name);
        uint32_t c = allocCell(76 + nlen);
        uint8_t* p = hbin + c + 4;
        memcpy(p + 0, "nk", 2);
        WriteLe16(p + 2, flags);
        WriteLe64(p + 4, 0x01DB000000000000ULL); // Windows FILETIME
        WriteLe32(p + 12, 0);                    // AccessBits
        WriteLe32(p + 16, parentCell);
        WriteLe32(p + 20, subkeyCount);
        WriteLe32(p + 24, 0);                    // Volatile subkeys
        WriteLe32(p + 28, subkeyListCell);
        WriteLe32(p + 32, 0xFFFFFFFFu);          // Volatile subkey list
        WriteLe32(p + 36, valCount);
        WriteLe32(p + 40, valListCell);
        WriteLe32(p + 44, skCell);
        WriteLe32(p + 48, 0xFFFFFFFFu);          // Class name cell
        WriteLe32(p + 52, 24u);                  // Max subkey name len
        WriteLe32(p + 56, 0);                    // Max class name len
        WriteLe32(p + 60, 28u);                  // Max value name len
        WriteLe32(p + 64, 24u);                  // Max value data len
        WriteLe32(p + 68, 0);                    // WorkVar
        WriteLe16(p + 72, nlen);
        WriteLe16(p + 74, 0);                    // Class len
        memcpy(p + 76, name, nlen);
        return c;
    };

    // Reserve root nk cell first so children know its offset
    uint32_t rootCell = allocNk("BCD00000000", 0x002Cu /*ROOT|COMP_NAME*/, 0xFFFFFFFFu,
                                2, 0xFFFFFFFFu, 0, 0xFFFFFFFFu);

    // Description values: KeyName="BCD00000000", System=1, TreatAsSystem=1
    uint32_t keyNameLen = 0;
    uint32_t keyNameData = allocSzData("BCD00000000", keyNameLen);
    uint32_t vkKeyName   = allocVk("KeyName",       1 /*REG_SZ*/,    keyNameLen, keyNameData, false);
    uint32_t vkSystem    = allocVk("System",        4 /*REG_DWORD*/, 4,          1u,          true);
    uint32_t vkTreatSys  = allocVk("TreatAsSystem", 4 /*REG_DWORD*/, 4,          1u,          true);

    uint32_t descValList = allocCell(12);
    WriteLe32(hbin + descValList + 4 + 0, vkKeyName);
    WriteLe32(hbin + descValList + 4 + 4, vkSystem);
    WriteLe32(hbin + descValList + 4 + 8, vkTreatSys);

    uint32_t descCell = allocNk("Description", 0x0020u /*COMP_NAME*/, rootCell,
                                0, 0xFFFFFFFFu, 3, descValList);
    uint32_t objsCell = allocNk("Objects",     0x0020u /*COMP_NAME*/, rootCell,
                                0, 0xFFFFFFFFu, 0, 0xFFFFFFFFu);

    // Root subkey list (`lh` hashed leaf, sorted alphabetically: "Description", "Objects")
    auto lhHash = [](const char* s) -> uint32_t {
        uint32_t h = 0;
        while (*s) {
            char c = *s++;
            if (c >= 'a' && c <= 'z') c = (char)(c - 'a' + 'A');
            h = h * 37u + (uint8_t)c;
        }
        return h;
    };
    uint32_t rootSubList = allocCell(4 + 2 * 8);
    {
        uint8_t* p = hbin + rootSubList + 4;
        memcpy(p + 0, "lh", 2);
        WriteLe16(p + 2, 2);
        WriteLe32(p + 4, descCell);
        WriteLe32(p + 8, lhHash("Description"));
        WriteLe32(p + 12, objsCell);
        WriteLe32(p + 16, lhHash("Objects"));
    }
    // Patch root's SubkeyListCell
    WriteLe32(hbin + rootCell + 4 + 28, rootSubList);

    // Trailing free cell covering remainder of 4096-byte hbin (positive size = free cell)
    if (cursor < 4096) {
        WriteLe32(hbin + cursor, 4096u - cursor);
    }

    // --- 2. REGF Base Block Header (4096 bytes at file offset 0) ---
    memcpy(base + 0, "regf", 4);
    WriteLe32(base + 4, 1u);       // PrimarySequenceNumber
    WriteLe32(base + 8, 1u);       // SecondarySequenceNumber (matches => clean hive)
    WriteLe64(base + 12, 0x01DB000000000000ULL);
    WriteLe32(base + 20, 1u);      // MajorVersion = 1
    WriteLe32(base + 24, 3u);      // MinorVersion = 3 (WinXP..Win11 universal)
    WriteLe32(base + 28, 0u);      // FileType = Primary
    WriteLe32(base + 32, 1u);      // FileFormat = Direct memory load
    WriteLe32(base + 36, rootCell);// RootCellOffset (relative to start of hbin)
    WriteLe32(base + 40, 4096u);   // HiveBinsDataSize
    WriteLe32(base + 44, 1u);      // ClusteringFactor
    const char* fileName = "BCD";
    for (size_t i = 0; i < 3; ++i) WriteLe16(base + 48 + i * 2, (uint16_t)(uint8_t)fileName[i]);

    // Base block XOR-32 checksum over first 508 bytes (127 uint32s)
    uint32_t xsum = 0;
    for (int i = 0; i < 127; ++i) xsum ^= ReadLe32(base + i * 4);
    if (xsum == 0xFFFFFFFFu) xsum = 0xFFFFFFFEu;
    if (xsum == 0u) xsum = 1u;
    WriteLe32(base + 508, xsum);

    return hive;
}

static inline bool WriteEmptyBcdHiveFile(const std::string& path) {
    auto bytes = BuildEmptyBcdHiveBytes();
    FILE* f = fopen(path.c_str(), "wb");
    if (!f) return false;
    bool ok = (fwrite(bytes.data(), 1, bytes.size(), f) == bytes.size());
    fflush(f);
    fclose(f);
    return ok;
}

} // namespace bootutil
} // namespace winpe
