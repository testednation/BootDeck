// iso_wim_auto.h - Zero-dependency ISO-9660/Joliet/UDF + WIM/ESD Auto-Detector
// and Automatic BIOS/UEFI Boot Configurator for BootDeck Beginner WinSetup Mode.
// Works on Windows 7-11 (native virtdisk.dll ISO mount + pure C++ ISO fallback +
// automatic hidden-ESP discovery & scoped auto-mount) and Linux (POSIX ISO/WIM inspection).
#pragma once

#include <stdint.h>
#include <stdio.h>
#include <string.h>
#include <algorithm>
#include <string>
#include <vector>
#include "patcher_core.h"
#include "gpt_mbr.h"
#include "bcd_utils.h"
#include "win_diskpart.h"
#include "winnt_setup.h"

namespace winpe {
namespace easy {

enum class InstallKind {
    Unknown = 0,
    WinPE = 1,          // WinPE 7-11 / HBCD / Strelec / Xemom1 / XPE / ADK -> Persistent Flat-Boot
    RegularWindows = 2, // Regular Windows 7-11 Client / Server -> WinNTSetup Full OS
};

struct IsoExtent {
    uint64_t byteOffset = 0;
    uint64_t byteLength = 0;
};

struct IsoFileEntry {
    std::string relPath;     // e.g. "sources/install.wim" or "W8PE/64.wim"
    std::string fileName;    // e.g. "install.wim"
    uint64_t    sizeBytes = 0;
    std::vector<IsoExtent> extents;
};

struct DiscoveredOsImage {
    InstallKind kind = InstallKind::Unknown;
    bool        fromIso = false;
    std::string sourcePath;      // Original .iso / .wim / .esd path
    std::string wimRelPath;      // Relative path inside ISO (or empty if standalone WIM/ESD)
    IsoFileEntry isoEntry;       // Populated when fromIso == true (for direct pure-C++ fallback)
    int         imageIndex = 1;
    std::string name;
    std::string description;
    std::string editionId;
    std::string installType;
    std::string osLabel;
    std::string distroLabel;
    std::string archLabel;
    int         archCode = 9;
    uint32_t    verBuild = 0;
    uint64_t    unpackedBytes = 0;
    uint64_t    wimFileBytes = 0;
    bool        supportsUefi = true;
    bool        supportsCompactOs = true;
    bool        isSolidEsd = false;
    std::string displayLabel;    // Friendly beginner dropdown text
};

struct SourceAnalysis {
    bool        valid = false;
    bool        isIso = false;
    std::string sourcePath;
    std::string fsType;          // "UDF", "Joliet", "ISO-9660", "WIM", "ESD"
    std::string error;
    std::vector<DiscoveredOsImage> images;
    int         recommendedIdx = 0;
};

// ============================================================================
// Pure C++ ISO-9660 / Joliet + UDF 1.02/2.01 Scanner & Stream Extractor
// Supports official Microsoft Win7-11 ISOs (UDF) and WinPE ISOs (Joliet/ISO9660/UDF)
// ============================================================================
class IsoImageReader {
public:
    static inline uint16_t Rd16(const uint8_t* p) {
        return (uint16_t)(p[0] | ((uint16_t)p[1] << 8));
    }
    static inline uint32_t Rd32(const uint8_t* p) {
        return (uint32_t)p[0] | ((uint32_t)p[1] << 8) | ((uint32_t)p[2] << 16) | ((uint32_t)p[3] << 24);
    }
    static inline uint64_t Rd64(const uint8_t* p) {
        return (uint64_t)Rd32(p) | ((uint64_t)Rd32(p + 4) << 32);
    }
    static inline bool Seek64(FILE* f, uint64_t off) {
#ifdef _WIN32
        return _fseeki64(f, (int64_t)off, SEEK_SET) == 0;
#else
        return fseeko(f, (off_t)off, SEEK_SET) == 0;
#endif
    }
    static inline uint64_t FileSize64(FILE* f) {
#ifdef _WIN32
        _fseeki64(f, 0, SEEK_END);
        return (uint64_t)_ftelli64(f);
#else
        fseeko(f, 0, SEEK_END);
        return (uint64_t)ftello(f);
#endif
    }

    static inline std::string Utf16BeToUtf8(const uint8_t* p, size_t bytes) {
        std::string out;
        for (size_t i = 0; i + 1 < bytes; i += 2) {
            uint16_t ch = (uint16_t)(((uint16_t)p[i] << 8) | p[i + 1]);
            if (ch == 0) break;
            if (ch < 0x80) out.push_back((char)ch);
            else if (ch < 0x800) {
                out.push_back((char)(0xC0 | (ch >> 6)));
                out.push_back((char)(0x80 | (ch & 0x3F)));
            } else {
                out.push_back((char)(0xE0 | (ch >> 12)));
                out.push_back((char)(0x80 | ((ch >> 6) & 0x3F)));
                out.push_back((char)(0x80 | (ch & 0x3F)));
            }
        }
        return out;
    }

    static inline std::string DecodeUdfDchars(const uint8_t* p, size_t len) {
        if (len == 0) return "";
        uint8_t comp = p[0];
        if (comp == 8) {
            std::string s;
            for (size_t i = 1; i < len && p[i] != 0; ++i) s.push_back((char)p[i]);
            return s;
        }
        if (comp == 16 && len >= 3) {
            return Utf16BeToUtf8(p + 1, len - 1);
        }
        return "";
    }

    static inline bool IsWimOrEsdName(const std::string& name) {
        std::string lo = ToLowerAscii(name);
        return (lo.size() > 4 &&
                (lo.substr(lo.size() - 4) == ".wim" ||
                 lo.substr(lo.size() - 4) == ".esd"));
    }

    static inline bool ScanIso9660Tree(
        FILE* f, uint64_t isoBytes, uint32_t dirLba, uint32_t dirLen,
        bool isJoliet, const std::string& prefix, int depth,
        std::vector<IsoFileEntry>& out)
    {
        if (depth > 5 || dirLen == 0 || dirLen > 4 * 1024 * 1024) return false;
        uint64_t off = (uint64_t)dirLba * 2048ULL;
        if (off + dirLen > isoBytes) return false;

        std::vector<uint8_t> buf(dirLen);
        if (!Seek64(f, off) || fread(buf.data(), 1, dirLen, f) != dirLen) return false;

        size_t pos = 0;
        while (pos < buf.size()) {
            uint8_t recLen = buf[pos];
            if (recLen == 0) {
                // Advance to next 2048-byte sector boundary
                size_t nextSec = ((pos / 2048) + 1) * 2048;
                if (nextSec <= pos || nextSec >= buf.size()) break;
                pos = nextSec;
                continue;
            }
            if (pos + recLen > buf.size() || recLen < 34) break;
            uint32_t extLba = Rd32(&buf[pos + 2]);
            uint32_t dataLen = Rd32(&buf[pos + 10]);
            uint8_t flags = buf[pos + 25];
            uint8_t nameLen = buf[pos + 32];
            if (33 + nameLen <= recLen) {
                bool isDot = (nameLen == 1 && (buf[pos + 33] == 0x00 || buf[pos + 33] == 0x01));
                if (!isDot) {
                    std::string name;
                    if (isJoliet) name = Utf16BeToUtf8(&buf[pos + 33], nameLen);
                    else name.assign(reinterpret_cast<const char*>(&buf[pos + 33]), nameLen);
                    // Strip ISO-9660 ";1" version suffix
                    size_t semi = name.find(';');
                    if (semi != std::string::npos) name.resize(semi);
                    while (!name.empty() && name.back() == '.') name.pop_back();

                    if (!name.empty()) {
                        std::string full = prefix.empty() ? name : (prefix + "/" + name);
                        if (flags & 0x02) {
                            ScanIso9660Tree(f, isoBytes, extLba, dataLen, isJoliet, full, depth + 1, out);
                        } else if (IsWimOrEsdName(name) && dataLen > 208) {
                            IsoFileEntry fe;
                            fe.relPath = full;
                            fe.fileName = name;
                            fe.sizeBytes = dataLen;
                            fe.extents.push_back({ (uint64_t)extLba * 2048ULL, (uint64_t)dataLen });
                            out.push_back(fe);
                        }
                    }
                }
            }
            pos += recLen;
        }
        return true;
    }

    struct UdfCtx {
        FILE*    f = nullptr;
        uint64_t isoBytes = 0;
        uint32_t blockSize = 2048;
        uint32_t partStartSec = 0;
    };

    static inline bool ReadUdfFileEntryExtents(
        const UdfCtx& u, uint32_t icbBlock,
        uint8_t& outFileType, uint64_t& outInfoLen,
        std::vector<IsoExtent>& outExtents, std::vector<uint8_t>& outInline)
    {
        uint64_t feOff = (uint64_t)(u.partStartSec + icbBlock) * u.blockSize;
        if (feOff + u.blockSize > u.isoBytes) return false;
        std::vector<uint8_t> sec(u.blockSize);
        if (!Seek64(u.f, feOff) || fread(sec.data(), 1, u.blockSize, u.f) != u.blockSize) return false;

        uint16_t tagId = Rd16(sec.data());
        if (tagId != 261 && tagId != 266) return false; // FE (261) or EFE (266)
        outFileType = sec[16 + 11]; // ICBTag.FileType (4=dir, 5=file)
        uint16_t icbFlags = Rd16(&sec[16 + 18]);
        uint16_t adType = icbFlags & 0x07;
        outInfoLen = Rd64(&sec[56]);

        uint32_t lEa = 0, lAd = 0;
        size_t adBase = 0;
        if (tagId == 261) {
            lEa = Rd32(&sec[168]);
            lAd = Rd32(&sec[172]);
            adBase = 176 + lEa;
        } else {
            lEa = Rd32(&sec[208]);
            lAd = Rd32(&sec[212]);
            adBase = 216 + lEa;
        }
        if (adBase > sec.size() || adBase + lAd > sec.size()) return false;

        outExtents.clear();
        outInline.clear();
        if (adType == 3) {
            outInline.assign(sec.begin() + adBase, sec.begin() + adBase + lAd);
            return true;
        } else if (adType == 0) { // Short AD (8 bytes)
            for (size_t i = 0; i + 8 <= lAd; i += 8) {
                uint32_t rawLen = Rd32(&sec[adBase + i]);
                uint32_t pos = Rd32(&sec[adBase + i + 4]);
                uint32_t len = rawLen & 0x3FFFFFFFu;
                uint8_t extType = (uint8_t)(rawLen >> 30);
                if (len == 0) continue;
                if (extType == 0) {
                    outExtents.push_back({ (uint64_t)(u.partStartSec + pos) * u.blockSize, len });
                }
            }
            return true;
        } else if (adType == 1) { // Long AD (16 bytes)
            for (size_t i = 0; i + 16 <= lAd; i += 16) {
                uint32_t rawLen = Rd32(&sec[adBase + i]);
                uint32_t pos = Rd32(&sec[adBase + i + 4]);
                uint32_t len = rawLen & 0x3FFFFFFFu;
                uint8_t extType = (uint8_t)(rawLen >> 30);
                if (len == 0) continue;
                if (extType == 0) {
                    outExtents.push_back({ (uint64_t)(u.partStartSec + pos) * u.blockSize, len });
                }
            }
            return true;
        }
        return false;
    }

    static inline void ScanUdfDir(
        const UdfCtx& u, uint32_t dirIcb, const std::string& prefix, int depth,
        std::vector<IsoFileEntry>& out)
    {
        if (depth > 5) return;
        uint8_t ftype = 0;
        uint64_t infoLen = 0;
        std::vector<IsoExtent> exts;
        std::vector<uint8_t> data;
        if (!ReadUdfFileEntryExtents(u, dirIcb, ftype, infoLen, exts, data) || ftype != 4) return;

        if (data.empty() && !exts.empty() && infoLen > 0 && infoLen < 8 * 1024 * 1024) {
            data.resize((size_t)infoLen);
            size_t got = 0;
            for (const auto& e : exts) {
                size_t toRd = (size_t)std::min<uint64_t>(e.byteLength, data.size() - got);
                if (toRd == 0) break;
                if (!Seek64(u.f, e.byteOffset) || fread(data.data() + got, 1, toRd, u.f) != toRd) break;
                got += toRd;
            }
            data.resize(got);
        }

        size_t pos = 0;
        while (pos + 38 <= data.size()) {
            uint16_t tagId = Rd16(&data[pos]);
            if (tagId != 257) break; // File Identifier Descriptor
            uint8_t chars = data[pos + 18];
            uint8_t lFi = data[pos + 19];
            uint32_t childIcb = Rd32(&data[pos + 20 + 4]); // LongAD.ExtentLocation.LogicalBlockNumber
            uint16_t lIu = Rd16(&data[pos + 36]);
            size_t fiStart = pos + 38 + lIu;
            size_t recLen = ((38 + (size_t)lIu + (size_t)lFi) + 3) & ~size_t(3);
            if (fiStart + lFi > data.size() || recLen == 0) break;

            bool isDeleted = (chars & 0x04) != 0;
            bool isParent  = (chars & 0x08) != 0;
            bool isDir     = (chars & 0x02) != 0;
            if (!isDeleted && !isParent && lFi > 1) {
                std::string name = DecodeUdfDchars(&data[fiStart], lFi);
                if (!name.empty()) {
                    std::string full = prefix.empty() ? name : (prefix + "/" + name);
                    if (isDir) {
                        ScanUdfDir(u, childIcb, full, depth + 1, out);
                    } else if (IsWimOrEsdName(name)) {
                        uint8_t cfType = 0;
                        uint64_t cLen = 0;
                        std::vector<IsoExtent> cExts;
                        std::vector<uint8_t> cInl;
                        if (ReadUdfFileEntryExtents(u, childIcb, cfType, cLen, cExts, cInl) &&
                            cfType == 5 && cLen > 208 && !cExts.empty())
                        {
                            IsoFileEntry fe;
                            fe.relPath = full;
                            fe.fileName = name;
                            fe.sizeBytes = cLen;
                            fe.extents = cExts;
                            out.push_back(fe);
                        }
                    }
                }
            }
            pos += recLen;
        }
    }

    static inline bool ScanUdf(FILE* f, uint64_t isoBytes, std::vector<IsoFileEntry>& out) {
        if (isoBytes < 260ULL * 2048ULL) return false;
        uint8_t avdp[2048] = {};
        if (!Seek64(f, 256ULL * 2048ULL) || fread(avdp, 1, 2048, f) != 2048) return false;
        if (Rd16(avdp) != 2) return false; // AVDP tag == 2

        uint32_t mvdsLen = Rd32(&avdp[16]);
        uint32_t mvdsLoc = Rd32(&avdp[20]);
        if (mvdsLen == 0 || mvdsLen > 256 * 2048) return false;

        UdfCtx u;
        u.f = f;
        u.isoBytes = isoBytes;
        bool hasPart = false, hasLvd = false;
        uint32_t fsdBlock = 0;

        uint32_t secs = (mvdsLen + 2047) / 2048;
        for (uint32_t s = 0; s < secs; ++s) {
            uint8_t sec[2048] = {};
            uint64_t off = (uint64_t)(mvdsLoc + s) * 2048ULL;
            if (off + 2048 > isoBytes || !Seek64(f, off) || fread(sec, 1, 2048, f) != 2048) break;
            uint16_t tagId = Rd16(sec);
            if (tagId == 8) break; // Terminating Descriptor
            if (tagId == 5) {      // Partition Descriptor
                u.partStartSec = Rd32(&sec[188]);
                hasPart = true;
            } else if (tagId == 6) { // Logical Volume Descriptor
                uint32_t bs = Rd32(&sec[212]);
                if (bs == 2048) u.blockSize = bs;
                fsdBlock = Rd32(&sec[248 + 4]); // LogicalVolumeContentsUse LongAD.ExtentLocation.LogicalBlockNumber
                hasLvd = true;
            }
        }
        if (!hasPart || !hasLvd) return false;

        // Read File Set Descriptor (tag 256)
        uint8_t fsd[2048] = {};
        uint64_t fsdOff = (uint64_t)(u.partStartSec + fsdBlock) * u.blockSize;
        if (fsdOff + 2048 > isoBytes || !Seek64(f, fsdOff) || fread(fsd, 1, 2048, f) != 2048) return false;
        if (Rd16(fsd) != 256) return false;

        uint32_t rootIcb = Rd32(&fsd[400 + 4]); // RootDirectoryICB LongAD
        ScanUdfDir(u, rootIcb, "", 0, out);
        return !out.empty();
    }

    static inline bool ListWimFilesInIso(
        const std::string& isoPath,
        std::vector<IsoFileEntry>& outFiles,
        std::string& outFsType,
        std::string& outErr)
    {
        outFiles.clear();
        FILE* f = fopen(isoPath.c_str(), "rb");
        if (!f) { outErr = "Cannot open ISO file: " + isoPath; return false; }
        uint64_t isoBytes = FileSize64(f);
        if (isoBytes < 20ULL * 2048ULL) { fclose(f); outErr = "File too small to be a valid ISO image."; return false; }

        // 1. Prefer UDF 1.02/2.01 (Microsoft Windows 7/8/10/11 ISOs store real files in UDF)
        if (ScanUdf(f, isoBytes, outFiles) && !outFiles.empty()) {
            outFsType = "UDF";
            fclose(f);
            return true;
        }

        // 2. Scan ISO-9660 Primary & Joliet Supplementary Volume Descriptors (sector 16+)
        bool hasPvd = false, hasJoliet = false;
        uint32_t pvdRootLba = 0, pvdRootLen = 0;
        uint32_t jolRootLba = 0, jolRootLen = 0;
        for (uint32_t s = 16; s < 48; ++s) {
            uint8_t vd[2048] = {};
            if (!Seek64(f, (uint64_t)s * 2048ULL) || fread(vd, 1, 2048, f) != 2048) break;
            if (memcmp(vd + 1, "CD001", 5) != 0) break;
            uint8_t vtype = vd[0];
            if (vtype == 255) break;
            if (vtype == 1 && !hasPvd) {
                pvdRootLba = Rd32(&vd[156 + 2]);
                pvdRootLen = Rd32(&vd[156 + 10]);
                hasPvd = true;
            } else if (vtype == 2) {
                // Joliet escape sequences: %/@, %/C, %/E
                if (vd[88] == 0x25 && vd[89] == 0x2F && (vd[90] == 0x40 || vd[90] == 0x43 || vd[90] == 0x45)) {
                    jolRootLba = Rd32(&vd[156 + 2]);
                    jolRootLen = Rd32(&vd[156 + 10]);
                    hasJoliet = true;
                }
            }
        }

        if (hasJoliet) {
            ScanIso9660Tree(f, isoBytes, jolRootLba, jolRootLen, true, "", 0, outFiles);
            if (!outFiles.empty()) { outFsType = "Joliet"; fclose(f); return true; }
        }
        if (hasPvd) {
            ScanIso9660Tree(f, isoBytes, pvdRootLba, pvdRootLen, false, "", 0, outFiles);
            if (!outFiles.empty()) { outFsType = "ISO-9660"; fclose(f); return true; }
        }

        fclose(f);
        outErr = "No .wim or .esd Windows/WinPE images found inside this ISO.";
        return false;
    }

    static inline bool ExtractIsoEntryToFile(
        const std::string& isoPath,
        const IsoFileEntry& entry,
        const std::string& dstPath,
        ProgressCallback onProgress,
        int progMin = 5,
        int progMax = 25)
    {
        FILE* in = fopen(isoPath.c_str(), "rb");
        if (!in) return false;
        FILE* out = fopen(dstPath.c_str(), "wb");
        if (!out) { fclose(in); return false; }

        std::vector<uint8_t> buf(1024 * 1024);
        uint64_t written = 0;
        int lastPct = -1;
        bool ok = true;

        for (const auto& ext : entry.extents) {
            uint64_t rem = std::min<uint64_t>(ext.byteLength, entry.sizeBytes - written);
            if (rem == 0) break;
            if (!Seek64(in, ext.byteOffset)) { ok = false; break; }
            while (rem > 0) {
                size_t chunk = (size_t)std::min<uint64_t>(buf.size(), rem);
                if (fread(buf.data(), 1, chunk, in) != chunk || fwrite(buf.data(), 1, chunk, out) != chunk) {
                    ok = false;
                    break;
                }
                written += chunk;
                rem -= chunk;
                if (onProgress && entry.sizeBytes > 0) {
                    int pct = (int)((written * 100ULL) / entry.sizeBytes);
                    if (pct != lastPct && (pct % 5 == 0 || pct == 100)) {
                        lastPct = pct;
                        int mapped = progMin + (pct * (progMax - progMin)) / 100;
                        onProgress(mapped, "Reading " + entry.fileName + " from ISO: " + std::to_string(pct) + "%");
                    }
                }
            }
            if (!ok) break;
        }

        fclose(out);
        fclose(in);
        return ok && written == entry.sizeBytes;
    }
};

// ============================================================================
// Classify WinPE vs Regular Windows + Unified ISO/WIM/ESD Source Analyzer
// ============================================================================
static inline InstallKind ClassifyWimImageKind(const WimImageEntry& img, const std::string& pathHint) {
    std::string it = ToLowerAscii(img.installType);
    std::string nm = ToLowerAscii(img.name + " " + img.description);
    std::string ph = ToLowerAscii(pathHint);
    std::string ed = ToLowerAscii(img.editionId);

    if (it.find("windowspe") != std::string::npos || it == "pe") return InstallKind::WinPE;
    if (it.find("client") != std::string::npos || it.find("server") != std::string::npos) return InstallKind::RegularWindows;

    // Filename & known WinPE distro clues
    if (ph.find("install.wim") != std::string::npos || ph.find("install.esd") != std::string::npos)
        return InstallKind::RegularWindows;
    if (ph.find("boot.wim") != std::string::npos || ph.find("winpe") != std::string::npos ||
        ph.find("hbcd") != std::string::npos || ph.find("strelec") != std::string::npos ||
        ph.find("w8pe") != std::string::npos || ph.find("sstr") != std::string::npos ||
        nm.find("winpe") != std::string::npos || nm.find("windows pe") != std::string::npos ||
        nm.find("hiren") != std::string::npos || nm.find("hbcd") != std::string::npos ||
        nm.find("strelec") != std::string::npos || nm.find("xemom") != std::string::npos ||
        nm.find("phoenixpe") != std::string::npos || nm.find("win10xpe") != std::string::npos ||
        nm.find("win11xpe") != std::string::npos || nm.find("gandalf") != std::string::npos ||
        nm.find("medicat") != std::string::npos)
        return InstallKind::WinPE;

    if (!ed.empty() && (ed.find("core") != std::string::npos || ed.find("professional") != std::string::npos ||
        ed.find("enterprise") != std::string::npos || ed.find("education") != std::string::npos ||
        ed.find("server") != std::string::npos || ed.find("home") != std::string::npos))
        return InstallKind::RegularWindows;

    // Small PE WIM fallback (< 2.2 GB unpacked with no edition)
    if (img.totalBytes > 0 && img.totalBytes < 2200000000ULL && ed.empty())
        return InstallKind::WinPE;

    return InstallKind::RegularWindows;
}

static inline void AppendWimEntriesToAnalysis(
    const WimInfo& wim,
    bool fromIso,
    const std::string& origSourcePath,
    const std::string& wimRelPath,
    const IsoFileEntry* isoEnt,
    std::vector<DiscoveredOsImage>& out)
{
    if (!wim.valid) return;
    std::string hintPath = fromIso ? (origSourcePath + "/" + wimRelPath) : origSourcePath;

    if (wim.images.empty()) {
        // Fallback single-index entry if WIM XML had no <IMAGE> blocks
        DiscoveredOsImage d;
        d.fromIso = fromIso;
        d.sourcePath = origSourcePath;
        d.wimRelPath = wimRelPath;
        if (isoEnt) d.isoEntry = *isoEnt;
        d.imageIndex = 1;
        d.wimFileBytes = wim.fileSize;
        d.isSolidEsd = wim.isSolidEsd;
        auto prof = DetectWinPeProfileFromWim(wim, 1, hintPath);
        d.osLabel = prof.osLabel;
        d.distroLabel = prof.distroLabel;
        d.archLabel = prof.archLabel;
        d.archCode = prof.archCode >= 0 ? prof.archCode : 9;
        d.supportsUefi = prof.supportsUefi;
        d.supportsCompactOs = prof.supportsCompactOs;
        d.kind = (ToLowerAscii(hintPath).find("install.") != std::string::npos)
                 ? InstallKind::RegularWindows : InstallKind::WinPE;
        d.name = fromIso ? wimRelPath : "Image 1";
        d.displayLabel = "[1] " + d.name + " — " + (d.kind == InstallKind::WinPE ? "WinPE (Persistent)" : "Windows OS");
        out.push_back(d);
        return;
    }

    for (const auto& img : wim.images) {
        DiscoveredOsImage d;
        d.fromIso = fromIso;
        d.sourcePath = origSourcePath;
        d.wimRelPath = wimRelPath;
        if (isoEnt) d.isoEntry = *isoEnt;
        d.imageIndex = img.index;
        d.name = img.name.empty() ? img.description : img.name;
        d.description = img.description;
        d.editionId = img.editionId;
        d.installType = img.installType;
        d.archCode = img.archCode >= 0 ? img.archCode : 9;
        d.archLabel = img.arch.empty() ? "x64 (amd64)" : img.arch;
        d.verBuild = img.verBuild;
        d.unpackedBytes = img.totalBytes;
        d.wimFileBytes = wim.fileSize;
        d.isSolidEsd = wim.isSolidEsd;

        auto prof = DetectWinPeProfileFromWim(wim, img.index, hintPath);
        d.osLabel = prof.osLabel;
        d.distroLabel = prof.distroLabel;
        d.supportsUefi = prof.supportsUefi;
        d.supportsCompactOs = prof.supportsCompactOs;
        d.kind = ClassifyWimImageKind(img, hintPath);

        std::string title = !d.name.empty() ? d.name : d.osLabel;
        if (title.size() <= 2 && d.kind == InstallKind::WinPE) {
            title = (d.distroLabel != "Microsoft ADK / Generic WinPE" ? d.distroLabel : d.osLabel);
        }
        std::string shortArch = (d.archCode == 0) ? "x86" : (d.archCode == 12 ? "ARM64" : "x64");
        std::string tag = (d.kind == InstallKind::WinPE) ? "WinPE Persistent" : "Windows OS";
        std::string srcBadge = fromIso ? (" [" + wimRelPath + "]") : "";

        d.displayLabel = "[" + std::to_string(d.imageIndex) + "] " + title + " (" + shortArch +
                         (d.verBuild ? (", Build " + std::to_string(d.verBuild)) : "") +
                         ") — " + tag + srcBadge;
        out.push_back(d);
    }
}

static inline int ScoreDiscoveredImage(const DiscoveredOsImage& d) {
    int s = 0;
    std::string rel = ToLowerAscii(d.wimRelPath);
    if (rel == "sources/install.wim" || rel == "sources/install.esd") s += 1000;
    else if (rel.find("install.wim") != std::string::npos || rel.find("install.esd") != std::string::npos) s += 900;
    else if (rel.find("hbcd") != std::string::npos || rel.find("strelec") != std::string::npos) s += 600;
    else if (rel == "sources/boot.wim") s += 400;
    else if (rel.find("64.wim") != std::string::npos) s += 500;
    if (d.archCode == 9) s += 50; // Prefer x64 by default
    if (d.kind == InstallKind::RegularWindows) s += 100;
    // Slight preference for Pro/Home over Setup boot index 2 on install.wim
    std::string nm = ToLowerAscii(d.name);
    if (nm.find("windows setup") != std::string::npos) s -= 300;
    if (nm.find("pro") != std::string::npos) s += 20;
    return s;
}

static inline SourceAnalysis AnalyzeInstallSource(const std::string& path) {
    SourceAnalysis sa;
    sa.sourcePath = path;
    std::string lo = ToLowerAscii(path);

    if (lo.size() > 4 && lo.substr(lo.size() - 4) == ".iso") {
        sa.isIso = true;
        std::vector<IsoFileEntry> wims;
        if (!IsoImageReader::ListWimFilesInIso(path, wims, sa.fsType, sa.error)) {
            return sa;
        }
        // Sort discovered ISO WIMs so install.wim/esd comes before boot.wim
        std::sort(wims.begin(), wims.end(), [](const IsoFileEntry& a, const IsoFileEntry& b) {
            auto rank = [](const std::string& r) {
                std::string x = ToLowerAscii(r);
                if (x == "sources/install.wim" || x == "sources/install.esd") return 0;
                if (x.find("install.") != std::string::npos) return 1;
                if (x == "sources/boot.wim") return 2;
                if (x.find("64.wim") != std::string::npos) return 3;
                return 4;
            };
            return rank(a.relPath) < rank(b.relPath);
        });

        FILE* f = fopen(path.c_str(), "rb");
        if (!f) { sa.error = "Cannot reopen ISO file"; return sa; }
        for (const auto& we : wims) {
            if (!we.extents.empty()) {
                // Fast in-place WIM XML inspection directly inside the ISO (0 bytes extracted!)
                // Works for contiguous extents (99.9% of ISOs); if fragmented, still read header if first extent >= 208
                WimInfo wi = ParseWimFromStream(f, we.extents[0].byteOffset, we.sizeBytes);
                if (!wi.valid && we.sizeBytes > 208) {
                    // Fallback placeholder entry for fragmented UDF WIM
                    wi.valid = true;
                    wi.fileSize = we.sizeBytes;
                    wi.imageCount = 1;
                }
                AppendWimEntriesToAnalysis(wi, true, path, we.relPath, &we, sa.images);
            }
        }
        fclose(f);
    } else {
        sa.isIso = false;
        WimInfo wi = ParseWimFile(path.c_str());
        if (!wi.valid) {
            sa.error = wi.error.empty() ? "Not a valid .iso, .wim, or .esd file." : wi.error;
            return sa;
        }
        sa.fsType = wi.isSolidEsd ? "ESD" : "WIM";
        AppendWimEntriesToAnalysis(wi, false, path, "", nullptr, sa.images);
    }

    if (sa.images.empty()) {
        sa.error = "No installable Windows or WinPE images were found in this file.";
        return sa;
    }

    sa.valid = true;
    int bestScore = -999999;
    sa.recommendedIdx = 0;
    for (int i = 0; i < (int)sa.images.size(); ++i) {
        int sc = ScoreDiscoveredImage(sa.images[i]);
        if (sc > bestScore) { bestScore = sc; sa.recommendedIdx = i; }
    }
    return sa;
}

#ifdef _WIN32

// ============================================================================
// Windows Automatic BIOS / UEFI Boot Resolver + Hidden ESP Scoped Auto-Mount
// ============================================================================
struct AutoBootPlan {
    bool        valid = false;
    bool        hostIsUefi = true;
    int         targetDiskNum = -1;
    bool        targetIsGpt = false;
    bool        targetIsMbr = false;
    bool        targetIsVhd = false;
    std::string targetFs;           // "NTFS", "FAT32", etc.
    std::string resolvedFirmware;   // "UEFI", "BIOS", or "ALL"
    std::string bootDriveLetter;    // e.g. "S:" if already mounted, or "" if hidden ESP will be auto-mounted
    std::wstring hiddenEspVolGuid;  // e.g. L"\\?\Volume{...}\" when GPT ESP has no drive letter!
    int         espDiskNum = -1;
    uint64_t    espSizeMb = 0;
    bool        usesHostFallbackEsp = false;
    std::string summaryLine;        // Beginner-friendly plain-English plan summary
};

static inline bool IsHostFirmwareUefiWin32() {
    typedef BOOL (WINAPI *PFN_GetFirmwareType)(DWORD*);
    HMODULE hK32 = GetModuleHandleW(L"kernel32.dll");
    if (hK32) {
        FARPROC raw = GetProcAddress(hK32, "GetFirmwareType");
        if (raw) {
            PFN_GetFirmwareType pGetFw = nullptr;
            memcpy(&pGetFw, &raw, sizeof(pGetFw));
            DWORD fwType = 0;
            if (pGetFw(&fwType)) {
                return (fwType == 2); // FirmwareTypeUefi == 2, FirmwareTypeBios == 1
            }
        }
    }
    // Windows 7 fallback: probe UEFI dummy variable
    uint8_t dummy = 0;
    GetFirmwareEnvironmentVariableW(L"", L"{00000000-0000-0000-0000-000000000000}", &dummy, sizeof(dummy));
    return (GetLastError() != ERROR_INVALID_FUNCTION);
}

static inline int GetPhysicalDiskNumberForDriveWin32(wchar_t driveLetter, uint64_t* outStartOff = nullptr) {
    wchar_t devPath[16];
    swprintf(devPath, 16, L"\\\\.\\%c:", driveLetter);
    HANDLE h = CreateFileW(devPath, 0, FILE_SHARE_READ | FILE_SHARE_WRITE, NULL, OPEN_EXISTING, 0, NULL);
    if (h == INVALID_HANDLE_VALUE) {
        h = CreateFileW(devPath, GENERIC_READ, FILE_SHARE_READ | FILE_SHARE_WRITE, NULL, OPEN_EXISTING, 0, NULL);
    }
    if (h == INVALID_HANDLE_VALUE) return -1;
    uint8_t buf[256] = {};
    DWORD ret = 0;
    int diskNum = -1;
    if (DeviceIoControl(h, IOCTL_VOLUME_GET_VOLUME_DISK_EXTENTS, NULL, 0, buf, sizeof(buf), &ret, NULL)) {
        auto* exts = reinterpret_cast<const VOLUME_DISK_EXTENTS*>(buf);
        if (exts->NumberOfDiskExtents >= 1) {
            diskNum = (int)exts->Extents[0].DiskNumber;
            if (outStartOff) *outStartOff = (uint64_t)exts->Extents[0].StartingOffset.QuadPart;
        }
    }
    CloseHandle(h);
    return diskNum;
}

static inline std::string FindDriveLetterForVolumeGuidWin32(const std::wstring& volGuid) {
    wchar_t paths[512] = {};
    DWORD retLen = 0;
    if (GetVolumePathNamesForVolumeNameW(volGuid.c_str(), paths, 512, &retLen)) {
        for (const wchar_t* p = paths; *p; p += wcslen(p) + 1) {
            if (wcslen(p) >= 2 && p[1] == L':') {
                char out[3] = { (char)p[0], ':', 0 };
                return std::string(out);
            }
        }
    }
    return "";
}

static inline bool FindGptEspOnDiskWin32(int diskNum, std::wstring& outVolGuid, std::string& outLetter, uint64_t& outSizeMb) {
    outVolGuid.clear();
    outLetter.clear();
    outSizeMb = 0;
    if (diskNum < 0) return false;

    wchar_t p[64];
    swprintf(p, 64, L"\\\\.\\PhysicalDrive%d", diskNum);
    HANDLE hDisk = CreateFileW(p, GENERIC_READ, FILE_SHARE_READ | FILE_SHARE_WRITE, NULL, OPEN_EXISTING, 0, NULL);
    if (hDisk == INVALID_HANDLE_VALUE) return false;

    std::vector<uint8_t> buf(sizeof(DRIVE_LAYOUT_INFORMATION_EX) + 128 * sizeof(PARTITION_INFORMATION_EX));
    DWORD ret = 0;
    bool found = false;
    uint64_t espOff = 0;
    if (DeviceIoControl(hDisk, IOCTL_DISK_GET_DRIVE_LAYOUT_EX, NULL, 0, buf.data(), (DWORD)buf.size(), &ret, NULL)) {
        auto* lay = reinterpret_cast<const DRIVE_LAYOUT_INFORMATION_EX*>(buf.data());
        if (lay->PartitionStyle == PARTITION_STYLE_GPT) {
            for (DWORD i = 0; i < lay->PartitionCount; ++i) {
                const auto& pe = lay->PartitionEntry[i];
                if (pe.PartitionLength.QuadPart > 0 &&
                    memcmp(&pe.Gpt.PartitionType, &bootutil::kWinGptEfiSystemGuid, sizeof(GUID)) == 0)
                {
                    espOff = (uint64_t)pe.StartingOffset.QuadPart;
                    outSizeMb = (uint64_t)pe.PartitionLength.QuadPart / (1024ULL * 1024ULL);
                    found = true;
                    break;
                }
            }
        }
    }
    CloseHandle(hDisk);
    if (!found) return false;

    // Match (diskNum, espOff) to its Volume GUID
    wchar_t volName[MAX_PATH] = {};
    HANDLE hFind = FindFirstVolumeW(volName, MAX_PATH);
    if (hFind != INVALID_HANDLE_VALUE) {
        do {
            std::wstring v = volName;
            std::wstring vNoSlash = v;
            while (!vNoSlash.empty() && vNoSlash.back() == L'\\') vNoSlash.pop_back();
            HANDLE hv = CreateFileW(vNoSlash.c_str(), 0, FILE_SHARE_READ | FILE_SHARE_WRITE, NULL, OPEN_EXISTING, 0, NULL);
            if (hv != INVALID_HANDLE_VALUE) {
                uint8_t eb[256] = {};
                DWORD er = 0;
                if (DeviceIoControl(hv, IOCTL_VOLUME_GET_VOLUME_DISK_EXTENTS, NULL, 0, eb, sizeof(eb), &er, NULL)) {
                    auto* ex = reinterpret_cast<const VOLUME_DISK_EXTENTS*>(eb);
                    if (ex->NumberOfDiskExtents >= 1 &&
                        (int)ex->Extents[0].DiskNumber == diskNum &&
                        (uint64_t)ex->Extents[0].StartingOffset.QuadPart == espOff)
                    {
                        outVolGuid = v;
                        outLetter = FindDriveLetterForVolumeGuidWin32(v);
                        CloseHandle(hv);
                        break;
                    }
                }
                CloseHandle(hv);
            }
        } while (FindNextVolumeW(hFind, volName, MAX_PATH));
        FindVolumeClose(hFind);
    }
    return !outVolGuid.empty();
}

static inline bool FindActiveMbrPartitionOnDiskWin32(int diskNum, std::string& outLetter, uint64_t& outOff) {
    outLetter.clear();
    outOff = 0;
    if (diskNum < 0) return false;

    wchar_t p[64];
    swprintf(p, 64, L"\\\\.\\PhysicalDrive%d", diskNum);
    HANDLE hDisk = CreateFileW(p, GENERIC_READ, FILE_SHARE_READ | FILE_SHARE_WRITE, NULL, OPEN_EXISTING, 0, NULL);
    if (hDisk == INVALID_HANDLE_VALUE) return false;

    std::vector<uint8_t> buf(sizeof(DRIVE_LAYOUT_INFORMATION_EX) + 16 * sizeof(PARTITION_INFORMATION_EX));
    DWORD ret = 0;
    bool found = false;
    if (DeviceIoControl(hDisk, IOCTL_DISK_GET_DRIVE_LAYOUT_EX, NULL, 0, buf.data(), (DWORD)buf.size(), &ret, NULL)) {
        auto* lay = reinterpret_cast<const DRIVE_LAYOUT_INFORMATION_EX*>(buf.data());
        if (lay->PartitionStyle == PARTITION_STYLE_MBR) {
            for (DWORD i = 0; i < lay->PartitionCount; ++i) {
                const auto& pe = lay->PartitionEntry[i];
                if (pe.PartitionLength.QuadPart > 0 && pe.Mbr.BootIndicator) {
                    outOff = (uint64_t)pe.StartingOffset.QuadPart;
                    found = true;
                    break;
                }
            }
        }
    }
    CloseHandle(hDisk);
    if (!found) return false;

    DWORD mask = GetLogicalDrives();
    for (int i = 0; i < 26; ++i) {
        if (!(mask & (1u << i))) continue;
        uint64_t off = 0;
        int dn = GetPhysicalDiskNumberForDriveWin32((wchar_t)(L'A' + i), &off);
        if (dn == diskNum && off == outOff) {
            char drv[3] = { (char)('A' + i), ':', 0 };
            outLetter = drv;
            return true;
        }
    }
    return false;
}

static inline AutoBootPlan AutoDetectBootPlanWin32(
    const std::string& targetPath,
    bool osSupportsUefi,
    const std::string& fwPref = "AUTO")
{
    AutoBootPlan plan;
    plan.hostIsUefi = IsHostFirmwareUefiWin32();

    std::string lo = ToLowerAscii(targetPath);
    if (lo.size() > 4 && (lo.substr(lo.size() - 4) == ".vhd" || lo.substr(lo.size() - 5) == ".vhdx")) {
        plan.valid = true;
        plan.targetIsVhd = true;
        plan.targetIsGpt = osSupportsUefi;
        plan.targetIsMbr = !osSupportsUefi;
        if (fwPref == "UEFI" || fwPref == "BIOS" || fwPref == "ALL") plan.resolvedFirmware = fwPref;
        else plan.resolvedFirmware = osSupportsUefi ? "ALL" : "BIOS";
        plan.summaryLine = std::string("Auto VHDX: creates ") + (osSupportsUefi ? "GPT (UEFI + BIOS)" : "MBR (Legacy BIOS)") +
                           " virtual disk & configures bootloader automatically.";
        return plan;
    }

    if (targetPath.size() < 2 || targetPath[1] != ':') {
        plan.summaryLine = "Pick a target NTFS drive (e.g. D:\\) or VHDX file to auto-detect BIOS/UEFI boot.";
        return plan;
    }

    wchar_t drvLet = (wchar_t)toupper((unsigned char)targetPath[0]);
    wchar_t root[4] = { drvLet, L':', L'\\', 0 };
    wchar_t fsBuf[32] = {};
    GetVolumeInformationW(root, NULL, 0, NULL, NULL, NULL, fsBuf, 32);
    plan.targetFs = bootutil::DpWToUtf8(fsBuf);

    uint64_t partOff = 0;
    plan.targetDiskNum = GetPhysicalDiskNumberForDriveWin32(drvLet, &partOff);
    if (plan.targetDiskNum >= 0) {
        wchar_t p[64];
        swprintf(p, 64, L"\\\\.\\PhysicalDrive%d", plan.targetDiskNum);
        HANDLE hDisk = CreateFileW(p, GENERIC_READ, FILE_SHARE_READ | FILE_SHARE_WRITE, NULL, OPEN_EXISTING, 0, NULL);
        if (hDisk != INVALID_HANDLE_VALUE) {
            std::vector<uint8_t> buf(sizeof(DRIVE_LAYOUT_INFORMATION_EX) + 16 * sizeof(PARTITION_INFORMATION_EX));
            DWORD ret = 0;
            if (DeviceIoControl(hDisk, IOCTL_DISK_GET_DRIVE_LAYOUT_EX, NULL, 0, buf.data(), (DWORD)buf.size(), &ret, NULL)) {
                auto* lay = reinterpret_cast<const DRIVE_LAYOUT_INFORMATION_EX*>(buf.data());
                plan.targetIsGpt = (lay->PartitionStyle == PARTITION_STYLE_GPT);
                plan.targetIsMbr = (lay->PartitionStyle == PARTITION_STYLE_MBR);
            }
            CloseHandle(hDisk);
        }
    }

    std::string tgtDrv2(1, (char)drvLet);
    tgtDrv2 += ":";

    if (plan.targetIsGpt) {
        std::wstring volGuid;
        std::string espLet;
        uint64_t espMb = 0;
        if (FindGptEspOnDiskWin32(plan.targetDiskNum, volGuid, espLet, espMb)) {
            plan.hiddenEspVolGuid = volGuid;
            plan.bootDriveLetter  = espLet;
            plan.espDiskNum       = plan.targetDiskNum;
            plan.espSizeMb        = espMb;
        } else {
            // Secondary GPT data disk with no ESP -> check SystemDrive's physical disk / Disk 0
            wchar_t sysDrv[MAX_PATH] = {};
            int sysDisk = 0;
            if (GetEnvironmentVariableW(L"SystemDrive", sysDrv, MAX_PATH) >= 2) {
                int sd = GetPhysicalDiskNumberForDriveWin32(sysDrv[0]);
                if (sd >= 0) sysDisk = sd;
            }
            if (FindGptEspOnDiskWin32(sysDisk, volGuid, espLet, espMb)) {
                plan.hiddenEspVolGuid = volGuid;
                plan.bootDriveLetter  = espLet;
                plan.espDiskNum       = sysDisk;
                plan.espSizeMb        = espMb;
                plan.usesHostFallbackEsp = true;
            } else {
                plan.bootDriveLetter = tgtDrv2;
            }
        }
        plan.resolvedFirmware = (fwPref == "AUTO") ? (osSupportsUefi ? "UEFI" : "ALL") : fwPref;
        plan.valid = true;

        if (!plan.bootDriveLetter.empty()) {
            plan.summaryLine = "Auto: GPT Disk " + std::to_string(plan.targetDiskNum) +
                               " (" + (plan.hostIsUefi ? "UEFI PC" : "BIOS PC") + ") -> " +
                               plan.resolvedFirmware + " on ESP " + plan.bootDriveLetter +
                               (plan.espSizeMb ? (" (" + std::to_string(plan.espSizeMb) + " MB FAT32)") : "");
        } else if (!plan.hiddenEspVolGuid.empty()) {
            plan.summaryLine = "Auto: GPT Disk " + std::to_string(plan.targetDiskNum) +
                               " (" + (plan.hostIsUefi ? "UEFI PC" : "BIOS PC") + ") -> " +
                               plan.resolvedFirmware + " on Hidden ESP (" + std::to_string(plan.espSizeMb) +
                               " MB FAT32 on Disk " + std::to_string(plan.espDiskNum) + ", auto-mounted!)";
        } else {
            plan.summaryLine = "Auto: GPT Disk " + std::to_string(plan.targetDiskNum) + " -> " +
                               plan.resolvedFirmware + " on " + tgtDrv2;
        }
    } else if (plan.targetIsMbr) {
        std::string actLet;
        uint64_t actOff = 0;
        if (FindActiveMbrPartitionOnDiskWin32(plan.targetDiskNum, actLet, actOff) && !actLet.empty()) {
            plan.bootDriveLetter = actLet;
        } else {
            plan.bootDriveLetter = tgtDrv2;
        }
        // Check filesystem of boot partition (FAT32 MBR supports UEFI + BIOS simultaneously!)
        wchar_t bRoot[4] = { (wchar_t)plan.bootDriveLetter[0], L':', L'\\', 0 };
        wchar_t bfs[32] = {};
        GetVolumeInformationW(bRoot, NULL, 0, NULL, NULL, NULL, bfs, 32);
        std::string bootFs = ToLowerAscii(bootutil::DpWToUtf8(bfs));

        if (fwPref == "AUTO") {
            if (osSupportsUefi && bootFs.find("fat") != std::string::npos)
                plan.resolvedFirmware = "ALL"; // Universal UEFI + BIOS on FAT32 MBR!
            else
                plan.resolvedFirmware = "BIOS"; // Legacy BIOS NT60 MBR + \Boot\BCD
        } else {
            plan.resolvedFirmware = fwPref;
        }
        plan.valid = true;
        plan.summaryLine = "Auto: MBR Disk " + std::to_string(plan.targetDiskNum) +
                           " (" + (plan.hostIsUefi ? "UEFI PC" : "BIOS PC") + ") -> " +
                           plan.resolvedFirmware + " on Active Partition " + plan.bootDriveLetter +
                           (plan.resolvedFirmware == "ALL" ? " (UEFI + BIOS Dual)" : " (NT60 MBR + \\Boot\\BCD)");
    } else {
        plan.bootDriveLetter = tgtDrv2;
        plan.resolvedFirmware = (fwPref == "AUTO") ? (plan.hostIsUefi && osSupportsUefi ? "ALL" : "BIOS") : fwPref;
        plan.valid = true;
        plan.summaryLine = "Auto: Target " + tgtDrv2 + " (" + (plan.hostIsUefi ? "UEFI PC" : "BIOS PC") +
                           ") -> " + plan.resolvedFirmware + " on " + plan.bootDriveLetter;
    }
    return plan;
}

// RAII helper: temporarily mounts a hidden GPT ESP volume to a free drive letter and unmounts on exit
struct ScopedBootMountWin32 {
    std::string  driveLetter; // e.g. "Z:"
    std::wstring tempMountPt; // e.g. L"Z:\\" if we mounted it ourselves
    bool         ok = false;

    bool Acquire(const AutoBootPlan& plan, LogCallback onLog) {
        auto log = [&](const std::string& s) { if (onLog) onLog(s); };
        if (!plan.bootDriveLetter.empty()) {
            driveLetter = plan.bootDriveLetter;
            ok = true;
            return true;
        }
        if (plan.hiddenEspVolGuid.empty()) return false;

        wchar_t let = bootutil::PickFreeDriveLetter(L'Z');
        if (!let) {
            log("[WARN] No free drive letters available to temporarily mount hidden EFI System Partition.");
            return false;
        }
        wchar_t mnt[4] = { let, L':', L'\\', 0 };
        if (!SetVolumeMountPointW(mnt, plan.hiddenEspVolGuid.c_str())) {
            log("[WARN] Could not temporarily mount hidden ESP (error " + std::to_string(GetLastError()) + ")");
            return false;
        }
        tempMountPt = mnt;
        driveLetter = std::string(1, (char)let) + ":";
        ok = true;
        log("[OK] Auto-mounted hidden EFI System Partition -> " + driveLetter + " (will auto-hide after BCD setup)");
        return true;
    }

    void Release(LogCallback onLog = nullptr) {
        if (!tempMountPt.empty()) {
            DeleteVolumeMountPointW(tempMountPt.c_str());
            if (onLog) onLog("[OK] Unmounted temporary ESP drive letter " + driveLetter + " (kept cleanly hidden)");
            tempMountPt.clear();
        }
    }

    ~ScopedBootMountWin32() { Release(nullptr); }
};

// RAII helper: mounts .iso natively via stock virtdisk.dll (Win8-11), falls back to pure C++ IsoImageReader
struct ScopedIsoMountWin32 {
    HANDLE       hVdisk = INVALID_HANDLE_VALUE;
    HMODULE      hMod = NULL;
    std::wstring mountedRoot; // e.g. L"F:\\"
    bool         mountedViaVirtDisk = false;

    bool TryMount(const std::wstring& isoPath, LogCallback onLog) {
        auto log = [&](const std::string& s) { if (onLog) onLog(s); };
        hMod = LoadLibraryW(L"virtdisk.dll");
        if (!hMod) return false;

        auto pOpen   = bootutil::GetProcTyped<bootutil::PFN_OpenVirtualDisk>(hMod, "OpenVirtualDisk");
        auto pAttach = bootutil::GetProcTyped<bootutil::PFN_AttachVirtualDisk>(hMod, "AttachVirtualDisk");
        if (!pOpen || !pAttach) { FreeLibrary(hMod); hMod = NULL; return false; }

        DWORD beforeMask = GetLogicalDrives();

        bootutil::WppVirtualStorageType vst = { 1 /*VIRTUAL_STORAGE_TYPE_DEVICE_ISO*/, bootutil::kMsVirtDiskVendorGuid };
        bootutil::WppOpenVdiskParamsV1 op = {};
        op.Version = 1;
        op.RWDepth = 1;
        DWORD rc = pOpen(&vst, isoPath.c_str(), 0x00010000u /*VIRTUAL_DISK_ACCESS_ATTACH_RO*/ | 0x00080000u /*GET_INFO*/,
                         0, &op, &hVdisk);
        if (rc != ERROR_SUCCESS) {
            // Try ACCESS_READ (0x000D0000)
            rc = pOpen(&vst, isoPath.c_str(), 0x000D0000u, 0, &op, &hVdisk);
        }
        if (rc != ERROR_SUCCESS || hVdisk == INVALID_HANDLE_VALUE) {
            hVdisk = INVALID_HANDLE_VALUE;
            FreeLibrary(hMod);
            hMod = NULL;
            return false;
        }

        rc = pAttach(hVdisk, NULL, 0x00000001u /*ATTACH_VIRTUAL_DISK_FLAG_READ_ONLY*/, 0, NULL, NULL);
        if (rc != ERROR_SUCCESS) {
            CloseHandle(hVdisk);
            hVdisk = INVALID_HANDLE_VALUE;
            FreeLibrary(hMod);
            hMod = NULL;
            return false;
        }

        // Wait up to 4 seconds for Windows to assign a CD-ROM drive letter
        for (int attempt = 0; attempt < 20; ++attempt) {
            DWORD nowMask = GetLogicalDrives();
            DWORD diff = nowMask & ~beforeMask;
            if (diff != 0) {
                for (int i = 0; i < 26; ++i) {
                    if (diff & (1u << i)) {
                        wchar_t r[4] = { (wchar_t)(L'A' + i), L':', L'\\', 0 };
                        mountedRoot = r;
                        mountedViaVirtDisk = true;
                        log("[OK] Mounted ISO natively via virtdisk.dll -> " + bootutil::DpWToUtf8(mountedRoot));
                        return true;
                    }
                }
            }
            Sleep(200);
        }

        Release();
        return false;
    }

    void Release() {
        if (hVdisk != INVALID_HANDLE_VALUE) {
            if (hMod) {
                auto pDetach = bootutil::GetProcTyped<bootutil::PFN_DetachVirtualDisk>(hMod, "DetachVirtualDisk");
                if (pDetach) pDetach(hVdisk, 0, 0);
            }
            CloseHandle(hVdisk);
            hVdisk = INVALID_HANDLE_VALUE;
        }
        if (hMod) {
            FreeLibrary(hMod);
            hMod = NULL;
        }
        mountedViaVirtDisk = false;
        mountedRoot.clear();
    }

    ~ScopedIsoMountWin32() { Release(); }
};

// ============================================================================
// Unified Beginner WinSetup Execution Engine (`ExecuteEasyInstallWin32`)
// Handles ANY .iso, .wim, or .esd (WinPE 7-11 OR Regular Windows 7-11)
// with fully automatic BIOS/UEFI bootloader configuration!
// ============================================================================
struct EasyInstallOptions {
    std::string sourcePath;         // .iso, .wim, or .esd
    int         selectedEntryIdx = 0; // Index into SourceAnalysis::images (or -1 to use recommended)
    std::string targetPath;         // Drive letter ("D:\") or ".vhdx" path
    std::string firmwarePref = "AUTO"; // "AUTO", "ALL", "UEFI", "BIOS"
    bool        smartDefaults = true;  // WinPE: persistent disk tweaks | Regular Win: Win11 TPM/MSA/BitLocker bypass + Unattend
    bool        autoConfigureBoot = true;
    bool        compactOs = false;
    int         vhdSizeMb = 0;      // 0 = auto (8192 for WinPE, 30720 for Regular Windows)
    // Bootloader & Kernel Settings (Test Mode, Integrity Checks, Legacy F8, DetectHAL, Hypervisor, Debug, SOS, Boot Log)
    bool        testSigning = false;
    bool        noIntegrityChecks = false;
    bool        legacyBootMenu = false;
    bool        detectHal = true;
    bool        disableHypervisor = false;
    bool        kernelDebug = false;
    bool        verboseSos = false;
    bool        bootLog = false;
};

static inline PatchResult ExecuteEasyInstallWin32(
    const EasyInstallOptions& opt,
    LogCallback onLog,
    ProgressCallback onProgress)
{
    PatchResult res;
    auto log  = [&](const std::string& m) { if (onLog) onLog(m); };
    auto prog = [&](int p, const std::string& s) { if (onProgress) onProgress(p, s); };

    log("=== BootDeck v" WPP_VERSION_STR " — Easy Setup (Auto ISO/WIM + Auto BIOS/UEFI) ===");
    prog(3, "Analyzing source image...");

    SourceAnalysis sa = AnalyzeInstallSource(opt.sourcePath);
    if (!sa.valid || sa.images.empty()) {
        res.summary = sa.error.empty() ? "Invalid or unsupported ISO/WIM/ESD file." : sa.error;
        log("[ERROR] " + res.summary);
        return res;
    }

    int pick = (opt.selectedEntryIdx >= 0 && opt.selectedEntryIdx < (int)sa.images.size())
               ? opt.selectedEntryIdx : sa.recommendedIdx;
    const DiscoveredOsImage& chosen = sa.images[pick];

    log("[INFO] Source Type   : " + std::string(chosen.fromIso ? ("ISO (" + sa.fsType + ") -> " + chosen.wimRelPath) : sa.fsType));
    log("[INFO] Selected OS   : " + chosen.displayLabel);
    log("[INFO] Detected Mode : " + std::string(chosen.kind == InstallKind::WinPE
        ? "WinPE Persistent Flat-Boot (saves files & registry permanently)"
        : "Regular Windows OS (WinNTSetup engine)"));

    // Resolve Auto BIOS/UEFI Boot Plan BEFORE applying
    AutoBootPlan bootPlan = AutoDetectBootPlanWin32(opt.targetPath, chosen.supportsUefi, opt.firmwarePref);
    log("[INFO] Boot Plan     : " + bootPlan.summaryLine);

    // Prepare actual WIM/ESD file path (if ISO: try native virtdisk mount, else pure C++ ISO stream extract)
    ScopedIsoMountWin32 isoMount;
    std::string effectiveWimPath = chosen.sourcePath;
    std::string tempExtractedWim;

    if (chosen.fromIso) {
        prog(6, "Opening ISO image...");
        std::wstring isoW = bootutil::DpUtf8ToW(chosen.sourcePath);
        if (isoMount.TryMount(isoW, onLog)) {
            std::string relWin = chosen.wimRelPath;
            for (char& c : relWin) if (c == '/') c = '\\';
            effectiveWimPath = bootutil::DpWToUtf8(isoMount.mountedRoot) + relWin;
            if (GetFileAttributesW(bootutil::DpUtf8ToW(effectiveWimPath).c_str()) == INVALID_FILE_ATTRIBUTES) {
                log("[WARN] Mounted ISO path not directly readable; switching to built-in C++ ISO reader...");
                isoMount.Release();
            }
        }
        if (!isoMount.mountedViaVirtDisk) {
            log("[INFO] Extracting " + chosen.wimRelPath + " directly via built-in C++ " + sa.fsType + " reader...");
            // Stage temp WIM on target drive (guaranteed to have space!) or %TEMP%
            std::string stageDir;
            if (!bootPlan.targetIsVhd && opt.targetPath.size() >= 2 && opt.targetPath[1] == ':') {
                stageDir = opt.targetPath.substr(0, 2) + "\\";
            } else {
                wchar_t td[MAX_PATH] = {};
                GetTempPathW(MAX_PATH, td);
                stageDir = bootutil::DpWToUtf8(td);
            }
            tempExtractedWim = stageDir + "_bootdeck_iso_stage.wim";
            if (!IsoImageReader::ExtractIsoEntryToFile(chosen.sourcePath, chosen.isoEntry, tempExtractedWim, onProgress, 8, 22)) {
                DeleteFileW(bootutil::DpUtf8ToW(tempExtractedWim).c_str());
                res.summary = "Failed to read " + chosen.wimRelPath + " from ISO image.";
                log("[ERROR] " + res.summary);
                return res;
            }
            effectiveWimPath = tempExtractedWim;
            log("[OK] Staged " + chosen.wimRelPath + " (" + std::to_string(chosen.isoEntry.sizeBytes / (1024ULL * 1024ULL)) + " MB) from ISO");
        }
    }

    // Mount hidden GPT ESP automatically if needed!
    ScopedBootMountWin32 bootMount;
    std::string resolvedBootDrive;
    if (opt.autoConfigureBoot && !bootPlan.targetIsVhd) {
        if (bootMount.Acquire(bootPlan, onLog)) {
            resolvedBootDrive = bootMount.driveLetter;
        } else if (opt.targetPath.size() >= 2 && opt.targetPath[1] == ':') {
            resolvedBootDrive = opt.targetPath.substr(0, 2);
        }
    }

    if (chosen.kind == InstallKind::WinPE) {
        PatchOptions po;
        po.sourcePath           = effectiveWimPath;
        po.targetPath           = opt.targetPath;
        po.wimIndex             = chosen.imageIndex;
        po.targetMode           = bootPlan.targetIsVhd ? InstallTargetMode::CreateBootVhd : InstallTargetMode::ApplyToPartition;
        po.vhdSizeMb            = (opt.vhdSizeMb > 0) ? opt.vhdSizeMb : 8192;
        po.espDrive             = resolvedBootDrive;
        po.disableFbwf          = opt.smartDefaults;
        po.installPersistSvc    = opt.smartDefaults;
        po.enforceBootStorage   = opt.smartDefaults;
        po.mapXDriveCompat      = opt.smartDefaults;
        po.disablePagefile      = opt.smartDefaults;
        po.copyCompanionFolders = opt.smartDefaults;
        po.enableCompactOs      = opt.compactOs;
        po.configureFlatBcd     = (opt.autoConfigureBoot && bootPlan.targetIsVhd);
        po.bcdTestSigning       = opt.testSigning;
        po.bcdNoIntegrityChecks = opt.noIntegrityChecks;
        po.bcdLegacyBootMenu    = opt.legacyBootMenu;
        po.bcdDetectHal         = opt.detectHal;
        po.bcdDisableHypervisor = opt.disableHypervisor;
        po.bcdKernelDebug       = opt.kernelDebug;
        po.bcdVerboseSos        = opt.verboseSos;
        po.bcdBootLog           = opt.bootLog;

        res = ExecuteInstallAndPatch(po, onLog, [&](int pct, const std::string& s) {
            prog(22 + (pct * 65) / 100, s);
        });

        if (res.success && opt.autoConfigureBoot && !bootPlan.targetIsVhd) {
            prog(90, "Auto-configuring " + bootPlan.resolvedFirmware + " bootloader on " + resolvedBootDrive + "...");
            std::wstring targetRoot = bootutil::DpUtf8ToW(opt.targetPath);
            if (targetRoot.size() == 2 && targetRoot[1] == L':') targetRoot += L"\\";
            bootutil::NativeBcdBootOptions bopt;
            bopt.winDir            = targetRoot + L"Windows";
            bopt.espDrive          = bootutil::DpUtf8ToW(resolvedBootDrive);
            bopt.isoFallbackRoot   = isoMount.mountedViaVirtDisk ? isoMount.mountedRoot : L"";
            bopt.firmwareMode      = bootPlan.resolvedFirmware;
            bopt.description       = (chosen.distroLabel != "Microsoft ADK / Generic WinPE" ? chosen.distroLabel : chosen.osLabel) + " (Persistent Disk)";
            bopt.locale            = "en-US";
            bopt.winpeMode         = true;
            bopt.archCode          = chosen.archCode;
            bopt.testSigning       = opt.testSigning;
            bopt.noIntegrityChecks = opt.noIntegrityChecks;
            bopt.legacyBootMenu    = opt.legacyBootMenu;
            bopt.detectHal         = opt.detectHal;
            bopt.disableHypervisor = opt.disableHypervisor;
            bopt.kernelDebug       = opt.kernelDebug;
            bopt.verboseSos        = opt.verboseSos;
            bopt.bootLog           = opt.bootLog;
            if (!bootutil::RunNativeBcdBootWin32(bopt, onLog)) {
                log("[WARN] Auto BIOS/UEFI bootloader step reported missing boot files.");
            }
            res.audit = AuditInstalledTarget(opt.targetPath, true, resolvedBootDrive);
        }
    } else {
        winnt::WinNtSetupOptions wo;
        wo.sourceWim             = effectiveWimPath;
        wo.imageIndex            = chosen.imageIndex;
        wo.installDrive          = opt.targetPath;
        wo.bootDrive             = resolvedBootDrive;
        wo.installToVhd          = bootPlan.targetIsVhd;
        wo.vhdSizeMb             = (opt.vhdSizeMb > 0) ? opt.vhdSizeMb : 30720;
        wo.compactMode           = opt.compactOs ? winnt::CompactMode::Xpress8K : winnt::CompactMode::None;
        wo.firmwareMode          = bootPlan.resolvedFirmware;
        wo.bypassWin11HwChecks   = opt.smartDefaults;
        wo.bypassMsaNro          = opt.smartDefaults;
        wo.disableBitLocker      = opt.smartDefaults;
        wo.classicContextMenu    = opt.smartDefaults;
        wo.showFileExtensions    = opt.smartDefaults;
        wo.useUnattend           = opt.smartDefaults;
        wo.localUsername         = "Admin";
        wo.computerName          = "WIN-BOOTDECK";
        wo.bootOnly              = false;
        wo.configureBoot         = opt.autoConfigureBoot;
        wo.bcdTestSigning        = opt.testSigning;
        wo.bcdNoIntegrityChecks  = opt.noIntegrityChecks;
        wo.bcdLegacyBootMenu     = opt.legacyBootMenu;
        wo.bcdDetectHal          = opt.detectHal;
        wo.bcdDisableHypervisor  = opt.disableHypervisor;
        wo.bcdKernelDebug        = opt.kernelDebug;
        wo.bcdVerboseSos         = opt.verboseSos;
        wo.bcdBootLog            = opt.bootLog;

        res = winnt::ExecuteWinNtSetupWin32(wo, onLog, [&](int pct, const std::string& s) {
            prog(22 + (pct * 75) / 100, s);
        });
    }

    // Cleanup temporary ESP mount, temporary ISO stage file, and virtdisk ISO mount
    bootMount.Release(onLog);
    if (!tempExtractedWim.empty()) {
        DeleteFileW(bootutil::DpUtf8ToW(tempExtractedWim).c_str());
        log("[OK] Cleaned up temporary ISO staging file");
    }
    isoMount.Release();

    if (res.success) {
        prog(100, "Easy Setup Complete — Ready to Boot!");
    }
    return res;
}

#endif // _WIN32

} // namespace easy
} // namespace winpe
