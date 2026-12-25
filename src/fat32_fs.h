// fat32_fs.h - Pure C++17 FAT32 Formatter & VFAT Long-File-Name Filesystem Writer/Reader
// Zero external dependencies (replaces mkfs.vfat, mmd, and mcopy for UEFI ESP creation).
// Compliant with Microsoft FAT32 Spec (FATGEN103) & UEFI 2.10 FAT32 ESP requirements.
#pragma once

#include <stdint.h>
#include <stddef.h>
#include <stdio.h>
#include <string.h>
#include <ctype.h>
#include <string>
#include <vector>
#include <algorithm>
#include "gpt_mbr.h"

namespace winpe {
namespace bootutil {

class Fat32Volume {
public:
    static constexpr uint32_t kEoc      = 0x0FFFFFFFu;
    static constexpr uint32_t kEocMin   = 0x0FFFFFF8u;
    static constexpr uint32_t kSectorSz = 512u;

    bool FormatImageFile(const std::string& path, uint64_t totalSectors, const std::string& label = "ESP") {
        if (totalSectors < 66600ULL) return false; // FAT32 requires >= 65525 data clusters
        if (!CreateRawDiskFile(path, totalSectors * kSectorSz)) return false;
        return FormatInPlace(path, 0, totalSectors, label);
    }

    // Format a FAT32 partition either at byteOffset=0 (standalone esp.img) or inside a full disk image!
    bool FormatInPlace(const std::string& path, uint64_t baseOffsetBytes, uint64_t totalSectors, const std::string& label = "ESP") {
        if (totalSectors < 66600ULL) return false;
        Close();
        m_path = path;
        m_baseOffset = baseOffsetBytes;
        m_file = fopen(path.c_str(), "r+b");
        if (!m_file) return false;

        // Choose sectors-per-cluster so clusterCount >= 65525 (strict FAT32 per Microsoft FATGEN103)
        // <= 64 MiB: spc=1 (512B); 64..512 MiB: spc=2 (1 KiB -> 100 MiB = ~101k clusters); >512 MiB: spc=8 (4 KiB)
        uint8_t spc = 1;
        if (totalSectors >= 135000ULL && totalSectors <= 1048576ULL) spc = 2;
        else if (totalSectors > 1048576ULL && totalSectors <= 16777216ULL) spc = 8;
        else if (totalSectors > 16777216ULL) spc = 16;

        uint16_t rsvdSec = 32;
        uint8_t  numFats = 2;
        uint32_t totalSec32 = (uint32_t)std::min<uint64_t>(totalSectors, 0xFFFFFFFFULL);

        // Compute FATSz32 iteratively (exact FATGEN103 formula)
        uint32_t tmpVal1 = totalSec32 - rsvdSec;
        uint32_t tmpVal2 = (256u * spc + numFats) / 2u;
        uint32_t fatSz   = (tmpVal1 + tmpVal2 - 1u) / tmpVal2;
        uint32_t dataSec = totalSec32 - (rsvdSec + numFats * fatSz);
        uint32_t totalClusters = dataSec / spc;
        if (totalClusters < 65525u) {
            spc = 1;
            tmpVal2 = (256u * spc + numFats) / 2u;
            fatSz   = (tmpVal1 + tmpVal2 - 1u) / tmpVal2;
            dataSec = totalSec32 - (rsvdSec + numFats * fatSz);
            totalClusters = dataSec / spc;
            if (totalClusters < 65525u) { Close(); return false; }
        }

        m_spc           = spc;
        m_rsvdSec       = rsvdSec;
        m_numFats       = numFats;
        m_fatSz         = fatSz;
        m_rootCluster   = 2;
        m_totalClusters = totalClusters;
        m_firstDataSec  = rsvdSec + numFats * fatSz;
        m_nextFreeClus  = 3;
        m_freeClusCount = totalClusters - 1; // cluster 2 used by root dir

        // 1. Build Boot Sector (BPB + EBPB)
        uint8_t bpb[512] = {};
        bpb[0] = 0xEB; bpb[1] = 0x58; bpb[2] = 0x90;
        memcpy(bpb + 3, "MSDOS5.0", 8);
        WriteLe16(bpb + 11, kSectorSz);
        bpb[13] = spc;
        WriteLe16(bpb + 14, rsvdSec);
        bpb[16] = numFats;
        WriteLe16(bpb + 17, 0);          // RootEntCnt = 0 for FAT32
        WriteLe16(bpb + 19, 0);          // TotSec16 = 0
        bpb[21] = 0xF8;                  // Fixed media
        WriteLe16(bpb + 22, 0);          // FATSz16 = 0
        WriteLe16(bpb + 24, 63);         // SecPerTrk
        WriteLe16(bpb + 26, 255);        // NumHeads
        WriteLe32(bpb + 28, (uint32_t)(baseOffsetBytes / kSectorSz)); // HiddSec
        WriteLe32(bpb + 32, totalSec32);
        WriteLe32(bpb + 36, fatSz);
        WriteLe16(bpb + 40, 0);          // ExtFlags
        WriteLe16(bpb + 42, 0);          // FSVer 0.0
        WriteLe32(bpb + 44, m_rootCluster);
        WriteLe16(bpb + 48, 1);          // FSInfo sector
        WriteLe16(bpb + 50, 6);          // BkBootSec
        bpb[64] = 0x80;                  // DrvNum
        bpb[66] = 0x29;                  // Extended boot sig
        WriteLe32(bpb + 67, 0x57504532u); // VolID
        char volLab[11];
        memset(volLab, ' ', 11);
        for (size_t i = 0; i < label.size() && i < 11; ++i) volLab[i] = (char)toupper((unsigned char)label[i]);
        memcpy(bpb + 71, volLab, 11);
        memcpy(bpb + 82, "FAT32   ", 8);
        bpb[510] = 0x55;
        bpb[511] = 0xAA;

        // Zero reserved area, FAT1, FAT2, and root cluster
        std::vector<uint8_t> zeros(64 * 1024, 0);
        uint64_t zeroBytes = (uint64_t)(m_firstDataSec + spc) * kSectorSz;
        SeekPartition(0);
        while (zeroBytes > 0) {
            size_t chunk = (size_t)std::min<uint64_t>(zeroBytes, zeros.size());
            if (fwrite(zeros.data(), 1, chunk, m_file) != chunk) { Close(); return false; }
            zeroBytes -= chunk;
        }

        // Write Boot Sector (LBA 0) & Backup Boot Sector (LBA 6)
        WriteSector(0, bpb);
        WriteSector(6, bpb);

        // Write FSInfo (LBA 1) & Backup FSInfo (LBA 7)
        FlushFsInfo();

        // Initialize FAT1 & FAT2 entries 0, 1, 2
        SetFatEntry(0, 0x0FFFFFF8u);
        SetFatEntry(1, 0x0FFFFFFFu);
        SetFatEntry(2, kEoc);

        // Write Volume Label directory entry in root cluster 2
        if (!label.empty()) {
            std::vector<uint8_t> rootBuf(ClusterBytes(), 0);
            memcpy(rootBuf.data(), volLab, 11);
            rootBuf[11] = 0x08; // ATTR_VOLUME_ID
            WriteCluster(m_rootCluster, rootBuf.data());
        }

        fflush(m_file);
        m_open = true;
        return true;
    }

    bool OpenExisting(const std::string& path, uint64_t baseOffsetBytes = 0) {
        Close();
        m_path = path;
        m_baseOffset = baseOffsetBytes;
        m_file = fopen(path.c_str(), "r+b");
        if (!m_file) return false;

        uint8_t bpb[512];
        if (!ReadSector(0, bpb) || memcmp(bpb + 82, "FAT32   ", 8) != 0) {
            Close();
            return false;
        }
        m_spc           = bpb[13];
        m_rsvdSec       = ReadLe16(bpb + 14);
        m_numFats       = bpb[16];
        m_fatSz         = ReadLe32(bpb + 36);
        m_rootCluster   = ReadLe32(bpb + 44);
        uint32_t totSec = ReadLe32(bpb + 32);
        m_firstDataSec  = m_rsvdSec + (uint32_t)m_numFats * m_fatSz;
        m_totalClusters = (totSec - m_firstDataSec) / m_spc;
        m_nextFreeClus  = 3;
        m_freeClusCount = 0xFFFFFFFFu;
        m_open = true;
        return true;
    }

    void Close() {
        if (m_file) {
            if (m_open) FlushFsInfo();
            fflush(m_file);
            fclose(m_file);
            m_file = nullptr;
        }
        m_open = false;
    }

    ~Fat32Volume() { Close(); }

    bool MkdirP(const std::string& path) {
        if (!m_open) return false;
        auto parts = SplitPath(path);
        uint32_t cur = m_rootCluster;
        for (const std::string& name : parts) {
            DirEntryFound found;
            if (FindInDir(cur, name, found)) {
                if (!(found.attr & 0x10)) return false; // file exists with same name
                cur = found.firstCluster;
            } else {
                uint32_t newClus = AllocCluster();
                if (newClus == 0) return false;
                size_t cb = ClusterBytes();
                if (cb < 64) return false;
                // Initialize "." and ".." entries
                std::vector<uint8_t> clusBuf(cb, 0);
                // "."
                memset(clusBuf.data() + 0, ' ', 11);
                clusBuf[0] = '.';
                clusBuf[11] = 0x10;
                WriteLe16(clusBuf.data() + 20, (uint16_t)(newClus >> 16));
                WriteLe16(clusBuf.data() + 26, (uint16_t)(newClus & 0xFFFF));
                // ".."
                memset(clusBuf.data() + 32, ' ', 11);
                clusBuf[32] = '.'; clusBuf[33] = '.';
                clusBuf[32 + 11] = 0x10;
                uint32_t parentClus = (cur == m_rootCluster) ? 0u : cur;
                WriteLe16(clusBuf.data() + 32 + 20, (uint16_t)(parentClus >> 16));
                WriteLe16(clusBuf.data() + 32 + 26, (uint16_t)(parentClus & 0xFFFF));
                WriteCluster(newClus, clusBuf.data());
                if (!AddDirEntry(cur, name, 0x10, newClus, 0)) return false;
                cur = newClus;
            }
        }
        fflush(m_file);
        return true;
    }

    bool WriteFile(const std::string& path, const uint8_t* data, size_t len) {
        if (!m_open) return false;
        auto parts = SplitPath(path);
        if (parts.empty()) return false;
        std::string fileName = parts.back();
        parts.pop_back();

        uint32_t dirClus = m_rootCluster;
        for (const std::string& d : parts) {
            DirEntryFound f;
            if (!FindInDir(dirClus, d, f)) {
                // Auto-create parent directories
                std::string sub;
                for (const std::string& p : parts) sub += "/" + p;
                if (!MkdirP(sub)) return false;
                if (!FindInDir(dirClus, d, f)) return false;
            }
            dirClus = f.firstCluster;
        }

        // If file already exists, delete its old entry + free its cluster chain
        DirEntryFound existing;
        if (FindInDir(dirClus, fileName, existing)) {
            if (existing.attr & 0x10) return false;
            DeleteEntryInDir(dirClus, existing);
            if (existing.firstCluster >= 2) FreeClusterChain(existing.firstCluster);
        }

        uint32_t firstClus = 0;
        if (len > 0) {
            size_t clusBytes = ClusterBytes();
            size_t numClus = (len + clusBytes - 1) / clusBytes;
            uint32_t prevClus = 0;
            std::vector<uint8_t> buf(clusBytes, 0);
            for (size_t i = 0; i < numClus; ++i) {
                uint32_t c = AllocCluster();
                if (c == 0) return false;
                if (firstClus == 0) firstClus = c;
                if (prevClus != 0) SetFatEntry(prevClus, c);
                prevClus = c;
                size_t off = i * clusBytes;
                size_t chunk = std::min(clusBytes, len - off);
                memset(buf.data(), 0, clusBytes);
                memcpy(buf.data(), data + off, chunk);
                WriteCluster(c, buf.data());
            }
        }

        bool ok = AddDirEntry(dirClus, fileName, 0x20 /*ATTR_ARCHIVE*/, firstClus, (uint32_t)len);
        FlushFsInfo();
        fflush(m_file);
        return ok;
    }

    bool CopyHostFile(const std::string& hostPath, const std::string& fatPath) {
        FILE* f = fopen(hostPath.c_str(), "rb");
        if (!f) return false;
        uint64_t sz = TellFileSize64(f);
        SeekFile64(f, 0);
        std::vector<uint8_t> data((size_t)sz);
        if (sz > 0 && fread(data.data(), 1, (size_t)sz, f) != (size_t)sz) {
            fclose(f);
            return false;
        }
        fclose(f);
        return WriteFile(fatPath, data.data(), data.size());
    }

    bool ReadFile(const std::string& path, std::vector<uint8_t>& out) {
        out.clear();
        if (!m_open) return false;
        auto parts = SplitPath(path);
        if (parts.empty()) return false;
        uint32_t cur = m_rootCluster;
        for (size_t i = 0; i + 1 < parts.size(); ++i) {
            DirEntryFound f;
            if (!FindInDir(cur, parts[i], f) || !(f.attr & 0x10)) return false;
            cur = f.firstCluster;
        }
        DirEntryFound f;
        if (!FindInDir(cur, parts.back(), f) || (f.attr & 0x10)) return false;
        out.reserve(f.fileSize);
        uint32_t c = f.firstCluster;
        size_t rem = f.fileSize;
        std::vector<uint8_t> buf(ClusterBytes());
        while (rem > 0 && c >= 2 && c < kEocMin) {
            ReadCluster(c, buf.data());
            size_t chunk = std::min(rem, buf.size());
            out.insert(out.end(), buf.begin(), buf.begin() + chunk);
            rem -= chunk;
            c = GetFatEntry(c);
        }
        return out.size() == f.fileSize;
    }

private:
    struct DirEntryFound {
        uint8_t  attr         = 0;
        uint32_t firstCluster = 0;
        uint32_t fileSize     = 0;
        uint32_t entryIdx     = 0; // index of short 8.3 entry in linearized dir
        uint32_t lfnStartIdx  = 0; // first LFN entry index (or entryIdx if no LFN)
    };

    std::string m_path;
    FILE*       m_file = nullptr;
    bool        m_open = false;
    uint64_t    m_baseOffset = 0;
    uint8_t     m_spc = 1;
    uint16_t    m_rsvdSec = 32;
    uint8_t     m_numFats = 2;
    uint32_t    m_fatSz = 0;
    uint32_t    m_rootCluster = 2;
    uint32_t    m_firstDataSec = 0;
    uint32_t    m_totalClusters = 0;
    uint32_t    m_nextFreeClus = 3;
    uint32_t    m_freeClusCount = 0;

    size_t ClusterBytes() const { return (size_t)m_spc * kSectorSz; }

    bool SeekPartition(uint64_t relByteOffset) {
        return SeekFile64(m_file, m_baseOffset + relByteOffset);
    }

    bool ReadSector(uint32_t lba, uint8_t buf[512]) {
        return SeekPartition((uint64_t)lba * kSectorSz) && fread(buf, 1, kSectorSz, m_file) == kSectorSz;
    }

    bool WriteSector(uint32_t lba, const uint8_t buf[512]) {
        return SeekPartition((uint64_t)lba * kSectorSz) && fwrite(buf, 1, kSectorSz, m_file) == kSectorSz;
    }

    bool ReadCluster(uint32_t clus, uint8_t* buf) {
        uint64_t lba = m_firstDataSec + (uint64_t)(clus - 2) * m_spc;
        return SeekPartition(lba * kSectorSz) && fread(buf, 1, ClusterBytes(), m_file) == ClusterBytes();
    }

    bool WriteCluster(uint32_t clus, const uint8_t* buf) {
        uint64_t lba = m_firstDataSec + (uint64_t)(clus - 2) * m_spc;
        return SeekPartition(lba * kSectorSz) && fwrite(buf, 1, ClusterBytes(), m_file) == ClusterBytes();
    }

    uint32_t GetFatEntry(uint32_t clus) {
        uint64_t off = (uint64_t)m_rsvdSec * kSectorSz + (uint64_t)clus * 4ULL;
        uint8_t b[4] = {};
        if (!SeekPartition(off) || fread(b, 1, 4, m_file) != 4) return kEoc;
        return ReadLe32(b) & 0x0FFFFFFFu;
    }

    void SetFatEntry(uint32_t clus, uint32_t val) {
        uint8_t b[4];
        WriteLe32(b, val & 0x0FFFFFFFu);
        for (uint8_t f = 0; f < m_numFats; ++f) {
            uint64_t off = (uint64_t)(m_rsvdSec + f * m_fatSz) * kSectorSz + (uint64_t)clus * 4ULL;
            SeekPartition(off);
            fwrite(b, 1, 4, m_file);
        }
    }

    uint32_t AllocCluster() {
        uint32_t maxClus = m_totalClusters + 2;
        for (uint32_t pass = 0; pass < 2; ++pass) {
            uint32_t start = (pass == 0) ? m_nextFreeClus : 3;
            uint32_t end   = (pass == 0) ? maxClus : m_nextFreeClus;
            for (uint32_t c = start; c < end; ++c) {
                if (GetFatEntry(c) == 0) {
                    SetFatEntry(c, kEoc);
                    m_nextFreeClus = (c + 1 < maxClus) ? (c + 1) : 3;
                    if (m_freeClusCount != 0xFFFFFFFFu && m_freeClusCount > 0) --m_freeClusCount;
                    return c;
                }
            }
        }
        return 0;
    }

    void FreeClusterChain(uint32_t startClus) {
        uint32_t c = startClus;
        while (c >= 2 && c < kEocMin) {
            uint32_t nxt = GetFatEntry(c);
            SetFatEntry(c, 0);
            if (m_freeClusCount != 0xFFFFFFFFu) ++m_freeClusCount;
            c = nxt;
        }
    }

    void FlushFsInfo() {
        uint8_t fs[512] = {};
        WriteLe32(fs + 0,   0x41615252u); // LeadSig
        WriteLe32(fs + 484, 0x61417272u); // StrucSig
        WriteLe32(fs + 488, m_freeClusCount);
        WriteLe32(fs + 492, m_nextFreeClus);
        WriteLe32(fs + 508, 0xAA550000u); // TrailSig
        WriteSector(1, fs);
        WriteSector(7, fs);
    }

    static std::vector<std::string> SplitPath(const std::string& p) {
        std::vector<std::string> out;
        std::string cur;
        for (char c : p) {
            if (c == '/' || c == '\\') {
                if (!cur.empty()) { out.push_back(cur); cur.clear(); }
            } else {
                cur.push_back(c);
            }
        }
        if (!cur.empty()) out.push_back(cur);
        return out;
    }

    static std::string ToUpperAscii(const std::string& s) {
        std::string r = s;
        for (char& c : r) c = (char)toupper((unsigned char)c);
        return r;
    }

    static uint8_t ShortNameChecksum(const uint8_t name83[11]) {
        uint8_t sum = 0;
        for (int i = 0; i < 11; ++i) {
            sum = (uint8_t)(((sum & 1) ? 0x80 : 0) + (sum >> 1) + name83[i]);
        }
        return sum;
    }

    static bool IsValid83Char(char c) {
        if ((c >= 'A' && c <= 'Z') || (c >= '0' && c <= '9')) return true;
        return strchr("$%'-_@~`!(){}^#&", c) != nullptr;
    }

    static void MakeShortName83(const std::string& name, uint8_t out[11], bool& needsLfn, int tailNum = 1) {
        memset(out, ' ', 11);
        needsLfn = false;

        std::string base, ext;
        size_t dot = name.find_last_of('.');
        if (dot != std::string::npos && dot > 0) {
            base = name.substr(0, dot);
            ext  = name.substr(dot + 1);
            if (name.find('.') != dot) needsLfn = true; // multiple dots
        } else {
            base = name;
        }

        auto clean = [&](const std::string& s, size_t maxLen) -> std::string {
            std::string r;
            for (char ch : s) {
                if (ch >= 'a' && ch <= 'z') { needsLfn = true; ch = (char)toupper((unsigned char)ch); }
                if (ch == ' ' || ch == '.') { needsLfn = true; continue; }
                if (!IsValid83Char(ch)) { needsLfn = true; ch = '_'; }
                r.push_back(ch);
            }
            if (r.size() > maxLen) needsLfn = true;
            return r;
        };

        std::string cBase = clean(base, 8);
        std::string cExt  = clean(ext, 3);
        if (cBase.empty()) { cBase = "FILE"; needsLfn = true; }

        if (cBase.size() > 8 || (needsLfn && (base.size() > 8 || ext.size() > 3 || base.find(' ') != std::string::npos))) {
            char tail[16];
            snprintf(tail, sizeof(tail), "~%d", tailNum);
            size_t tLen = strlen(tail);
            size_t keep = (tLen < 8) ? (8 - tLen) : 1;
            std::string stem = cBase.substr(0, std::min(keep, cBase.size())) + tail;
            memcpy(out, stem.data(), std::min<size_t>(stem.size(), 8));
        } else {
            memcpy(out, cBase.data(), std::min<size_t>(cBase.size(), 8));
        }
        memcpy(out + 8, cExt.data(), std::min<size_t>(cExt.size(), 3));
    }

    static std::string Decode83Name(const uint8_t e[32]) {
        std::string b((const char*)e, 8);
        while (!b.empty() && b.back() == ' ') b.pop_back();
        std::string x((const char*)(e + 8), 3);
        while (!x.empty() && x.back() == ' ') x.pop_back();
        return x.empty() ? b : (b + "." + x);
    }

    void ReadDirChain(uint32_t startClus, std::vector<uint32_t>& chain, std::vector<uint8_t>& data) {
        chain.clear();
        data.clear();
        uint32_t c = startClus;
        std::vector<uint8_t> buf(ClusterBytes());
        while (c >= 2 && c < kEocMin) {
            chain.push_back(c);
            ReadCluster(c, buf.data());
            data.insert(data.end(), buf.begin(), buf.end());
            c = GetFatEntry(c);
        }
    }

    void WriteDirChain(const std::vector<uint32_t>& chain, const std::vector<uint8_t>& data) {
        size_t cb = ClusterBytes();
        for (size_t i = 0; i < chain.size(); ++i) {
            WriteCluster(chain[i], data.data() + i * cb);
        }
    }

    bool FindInDir(uint32_t dirClus, const std::string& targetName, DirEntryFound& out) {
        std::vector<uint32_t> chain;
        std::vector<uint8_t> data;
        ReadDirChain(dirClus, chain, data);
        std::string targetUpper = ToUpperAscii(targetName);

        uint32_t totalEntries = (uint32_t)(data.size() / 32);
        std::string lfnAccum;
        uint32_t lfnStart = 0;
        bool inLfn = false;

        for (uint32_t i = 0; i < totalEntries; ++i) {
            const uint8_t* e = data.data() + i * 32;
            if (e[0] == 0x00) break;
            if (e[0] == 0xE5) { inLfn = false; lfnAccum.clear(); continue; }
            if (e[11] == 0x0F) {
                // VFAT LFN entry (stored in reverse sequence order)
                uint8_t seq = e[0];
                if (seq & 0x40) {
                    lfnAccum.clear();
                    lfnStart = i;
                    inLfn = true;
                }
                if (inLfn) {
                    std::string chunk;
                    auto pull = [&](int off, int cnt) {
                        for (int k = 0; k < cnt; ++k) {
                            uint16_t u = ReadLe16(e + off + k * 2);
                            if (u == 0x0000 || u == 0xFFFF) return;
                            chunk.push_back((u < 128) ? (char)u : '?');
                        }
                    };
                    pull(1, 5);
                    pull(14, 6);
                    pull(28, 2);
                    lfnAccum = chunk + lfnAccum;
                }
                continue;
            }
            if (e[11] & 0x08) { inLfn = false; lfnAccum.clear(); continue; } // Volume ID

            std::string shortName = Decode83Name(e);
            std::string matchName = inLfn && !lfnAccum.empty() ? lfnAccum : shortName;
            if (ToUpperAscii(matchName) == targetUpper || ToUpperAscii(shortName) == targetUpper) {
                out.attr         = e[11];
                out.firstCluster = ((uint32_t)ReadLe16(e + 20) << 16) | ReadLe16(e + 26);
                out.fileSize     = ReadLe32(e + 28);
                out.entryIdx     = i;
                out.lfnStartIdx  = inLfn ? lfnStart : i;
                return true;
            }
            inLfn = false;
            lfnAccum.clear();
        }
        return false;
    }

    void DeleteEntryInDir(uint32_t dirClus, const DirEntryFound& f) {
        std::vector<uint32_t> chain;
        std::vector<uint8_t> data;
        ReadDirChain(dirClus, chain, data);
        for (uint32_t i = f.lfnStartIdx; i <= f.entryIdx; ++i) {
            data[i * 32] = 0xE5;
        }
        WriteDirChain(chain, data);
    }

    bool AddDirEntry(uint32_t dirClus, const std::string& name, uint8_t attr, uint32_t firstClus, uint32_t fileSize) {
        std::vector<uint32_t> chain;
        std::vector<uint8_t> data;
        ReadDirChain(dirClus, chain, data);

        // Generate unique 8.3 short name
        uint8_t short83[11] = {};
        bool needsLfn = false;
        for (int tail = 1; tail < 9999; ++tail) {
            MakeShortName83(name, short83, needsLfn, tail);
            bool clash = false;
            uint32_t tot = (uint32_t)(data.size() / 32);
            for (uint32_t i = 0; i < tot; ++i) {
                const uint8_t* e = data.data() + i * 32;
                if (e[0] == 0x00) break;
                if (e[0] == 0xE5 || e[11] == 0x0F || (e[11] & 0x08)) continue;
                if (memcmp(e, short83, 11) == 0) { clash = true; break; }
            }
            if (!clash) break;
            needsLfn = true;
        }

        // Build contiguous slice of [LFN entries..., 8.3 entry]
        std::vector<uint8_t> block;
        if (needsLfn) {
            uint8_t cksum = ShortNameChecksum(short83);
            std::vector<uint16_t> u16;
            for (char c : name) u16.push_back((uint16_t)(uint8_t)c);
            size_t numLfn = (u16.size() + 12) / 13;
            for (size_t idx = numLfn; idx >= 1; --idx) {
                uint8_t lfn[32];
                memset(lfn, 0xFF, 32);
                lfn[0]  = (uint8_t)(idx | ((idx == numLfn) ? 0x40 : 0x00));
                lfn[11] = 0x0F;
                lfn[12] = 0x00;
                lfn[13] = cksum;
                lfn[26] = 0x00;
                lfn[27] = 0x00;
                size_t base = (idx - 1) * 13;
                auto putChar = [&](int slot, size_t pos) {
                    int off = (slot < 5) ? (1 + slot * 2) : ((slot < 11) ? (14 + (slot - 5) * 2) : (28 + (slot - 11) * 2));
                    if (pos < u16.size()) WriteLe16(lfn + off, u16[pos]);
                    else if (pos == u16.size()) WriteLe16(lfn + off, 0x0000);
                    // else remains 0xFFFF
                };
                for (int s = 0; s < 13; ++s) putChar(s, base + (size_t)s);
                block.insert(block.end(), lfn, lfn + 32);
            }
        }

        // Short 8.3 entry
        uint8_t sfn[32] = {};
        memcpy(sfn, short83, 11);
        sfn[11] = attr;
        // Standard timestamp: 2026-12-25 12:00:00
        uint16_t fatDate = (uint16_t)(((2026 - 1980) << 9) | (12 << 5) | 25);
        uint16_t fatTime = (uint16_t)((12 << 11) | (0 << 5) | 0);
        WriteLe16(sfn + 14, fatTime);
        WriteLe16(sfn + 16, fatDate);
        WriteLe16(sfn + 18, fatDate);
        WriteLe16(sfn + 20, (uint16_t)(firstClus >> 16));
        WriteLe16(sfn + 22, fatTime);
        WriteLe16(sfn + 24, fatDate);
        WriteLe16(sfn + 26, (uint16_t)(firstClus & 0xFFFF));
        WriteLe32(sfn + 28, fileSize);
        block.insert(block.end(), sfn, sfn + 32);

        uint32_t needed = (uint32_t)(block.size() / 32);
        uint32_t tot    = (uint32_t)(data.size() / 32);

        // Find `needed` contiguous free slots (0x00 or 0xE5)
        uint32_t runStart = 0, runLen = 0;
        bool foundSlot = false;
        for (uint32_t i = 0; i < tot; ++i) {
            uint8_t b0 = data[i * 32];
            if (b0 == 0x00 || b0 == 0xE5) {
                if (runLen == 0) runStart = i;
                ++runLen;
                if (runLen >= needed) { foundSlot = true; break; }
            } else {
                runLen = 0;
            }
        }

        if (!foundSlot) {
            // Grow directory by allocating new cluster(s)
            uint32_t newClus = AllocCluster();
            if (newClus == 0) return false;
            SetFatEntry(chain.back(), newClus);
            chain.push_back(newClus);
            runStart = tot;
            data.resize(data.size() + ClusterBytes(), 0);
        }

        memcpy(data.data() + runStart * 32, block.data(), block.size());
        WriteDirChain(chain, data);
        return true;
    }
};

} // namespace bootutil
} // namespace winpe
