// wim_parser.h - Zero-dependency WIM/ESD binary header & XML metadata parser
// Works identically on Windows (Win32) and Linux (POSIX).
#pragma once

#include <stdint.h>
#include <stdio.h>
#include <string.h>
#include <string>
#include <vector>

namespace winpe {

#pragma pack(push, 1)
struct WimResHdr {
    uint8_t  sizeAndFlags[8]; // 56-bit size (LE) + 8-bit flags
    int64_t  offset;
    int64_t  originalSize;

    uint64_t size() const {
        uint64_t v = 0;
        for (int i = 0; i < 7; i++) v |= ((uint64_t)sizeAndFlags[i]) << (i * 8);
        return v;
    }
    uint8_t flags() const { return sizeAndFlags[7]; }
};

struct WimHeader {
    char      imageTag[8];       // "MSWIM\0\0\0" or "WLPWM\0\0\0"
    uint32_t  cbSize;            // 208
    uint32_t  dwVersion;         // 0x00010D00 (68864) or 0x00000E00 (3584 ESD)
    uint32_t  dwFlags;
    uint32_t  dwCompressionSize; // chunk size (32768 for LZX/XPRESS, 65536 for LZMS)
    uint8_t   gWIMGuid[16];
    uint16_t  usPartNumber;
    uint16_t  usTotalParts;
    uint32_t  dwImageCount;
    WimResHdr rhOffsetTable;
    WimResHdr rhXmlData;
    WimResHdr rhBootMetadata;
    uint32_t  dwBootIndex;
    WimResHdr rhIntegrity;
    uint8_t   bUnused[60];
};
#pragma pack(pop)

// WIM Header Flags
static constexpr uint32_t WIM_FLAG_COMPRESSION = 0x00000002;
static constexpr uint32_t WIM_FLAG_READONLY    = 0x00000004;
static constexpr uint32_t WIM_FLAG_SPANNED     = 0x00000008;
static constexpr uint32_t WIM_FLAG_RP_FIX      = 0x00000080;
static constexpr uint32_t WIM_FLAG_COMPRESS_XPRESS = 0x00020000;
static constexpr uint32_t WIM_FLAG_COMPRESS_LZX    = 0x00040000;
static constexpr uint32_t WIM_FLAG_COMPRESS_LZMS   = 0x00080000;

struct WimImageEntry {
    int         index = 1;
    std::string name;
    std::string description;
    std::string arch;
    std::string editionId;
    std::string installType;
    std::string versionStr;
    uint64_t    totalBytes = 0;
    uint64_t    hardLinkBytes = 0;
    uint64_t    fileCount = 0;
    uint64_t    dirCount = 0;
};

struct WimInfo {
    bool        valid = false;
    std::string error;
    uint64_t    fileSize = 0;
    uint32_t    version = 0;
    uint32_t    flags = 0;
    uint32_t    chunkSize = 0;
    uint32_t    imageCount = 0;
    uint32_t    bootIndex = 0;
    bool        isSolidEsd = false;
    std::string compressionName;
    std::vector<WimImageEntry> images;
    std::string rawXmlUtf8;
};

static inline std::string ExtractXmlTag(const std::string& xml, const std::string& tag, size_t startPos = 0) {
    std::string open = "<" + tag + ">";
    std::string close = "</" + tag + ">";
    size_t a = xml.find(open, startPos);
    if (a == std::string::npos) return "";
    a += open.size();
    size_t b = xml.find(close, a);
    if (b == std::string::npos) return "";
    return xml.substr(a, b - a);
}

static inline uint64_t ParseU64(const std::string& s) {
    uint64_t v = 0;
    for (char c : s) {
        if (c >= '0' && c <= '9') v = v * 10 + (uint64_t)(c - '0');
    }
    return v;
}

static inline std::string Utf16LeToUtf8(const uint8_t* data, size_t bytes) {
    std::string out;
    out.reserve(bytes / 2);
    size_t start = 0;
    if (bytes >= 2 && data[0] == 0xFF && data[1] == 0xFE) start = 2; // BOM
    for (size_t i = start; i + 1 < bytes; i += 2) {
        uint16_t ch = (uint16_t)(data[i] | (data[i + 1] << 8));
        if (ch == 0) break;
        if (ch < 0x80) {
            out.push_back((char)ch);
        } else if (ch < 0x800) {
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

static inline WimInfo ParseWimFile(const char* path) {
    WimInfo info;
    FILE* f = fopen(path, "rb");
    if (!f) {
        info.error = "Cannot open file";
        return info;
    }
#ifdef _WIN32
    _fseeki64(f, 0, SEEK_END);
    info.fileSize = (uint64_t)_ftelli64(f);
    _fseeki64(f, 0, SEEK_SET);
#else
    fseeko(f, 0, SEEK_END);
    info.fileSize = (uint64_t)ftello(f);
    fseeko(f, 0, SEEK_SET);
#endif

    WimHeader hdr = {};
    if (fread(&hdr, 1, sizeof(hdr), f) != sizeof(hdr)) {
        fclose(f);
        info.error = "File too small for WIM header";
        return info;
    }
    if (memcmp(hdr.imageTag, "MSWIM\0\0\0", 8) != 0 && memcmp(hdr.imageTag, "WLPWM\0\0\0", 8) != 0) {
        fclose(f);
        info.error = "Invalid WIM/ESD signature (expected MSWIM)";
        return info;
    }

    info.valid = true;
    info.version = hdr.dwVersion;
    info.flags = hdr.dwFlags;
    info.chunkSize = hdr.dwCompressionSize;
    info.imageCount = hdr.dwImageCount;
    info.bootIndex = hdr.dwBootIndex;
    info.isSolidEsd = (hdr.dwVersion == 0x00000E00 || (hdr.dwFlags & WIM_FLAG_COMPRESS_LZMS) != 0);

    if (hdr.dwFlags & WIM_FLAG_COMPRESS_LZMS) info.compressionName = "LZMS (Solid / ESD Ultra)";
    else if (hdr.dwFlags & WIM_FLAG_COMPRESS_LZX) info.compressionName = "LZX (Maximum)";
    else if (hdr.dwFlags & WIM_FLAG_COMPRESS_XPRESS) info.compressionName = "XPRESS (Fast)";
    else info.compressionName = "None (Uncompressed)";

    // Read UTF-16LE XML metadata block directly
    uint64_t xmlSz = hdr.rhXmlData.size();
    if (hdr.rhXmlData.offset > 0 && xmlSz > 4 && xmlSz < 16 * 1024 * 1024) {
#ifdef _WIN32
        _fseeki64(f, hdr.rhXmlData.offset, SEEK_SET);
#else
        fseeko(f, (off_t)hdr.rhXmlData.offset, SEEK_SET);
#endif
        std::vector<uint8_t> xmlBuf((size_t)xmlSz);
        if (fread(xmlBuf.data(), 1, (size_t)xmlSz, f) == (size_t)xmlSz) {
            info.rawXmlUtf8 = Utf16LeToUtf8(xmlBuf.data(), xmlBuf.size());
            // Parse <IMAGE INDEX="N"> blocks
            size_t pos = 0;
            while (true) {
                size_t p = info.rawXmlUtf8.find("<IMAGE ", pos);
                if (p == std::string::npos) break;
                size_t endImg = info.rawXmlUtf8.find("</IMAGE>", p);
                if (endImg == std::string::npos) break;
                std::string block = info.rawXmlUtf8.substr(p, endImg - p + 8);
                WimImageEntry e;
                // Extract INDEX="N"
                size_t idxPos = block.find("INDEX=\"");
                if (idxPos != std::string::npos) {
                    e.index = (int)ParseU64(block.substr(idxPos + 7, 4));
                }
                e.name = ExtractXmlTag(block, "NAME");
                e.description = ExtractXmlTag(block, "DESCRIPTION");
                e.editionId = ExtractXmlTag(block, "EDITIONID");
                e.installType = ExtractXmlTag(block, "INSTALLATIONTYPE");
                e.totalBytes = ParseU64(ExtractXmlTag(block, "TOTALBYTES"));
                e.hardLinkBytes = ParseU64(ExtractXmlTag(block, "HARDLINKBYTES"));
                e.fileCount = ParseU64(ExtractXmlTag(block, "FILECOUNT"));
                e.dirCount = ParseU64(ExtractXmlTag(block, "DIRCOUNT"));
                std::string archNum = ExtractXmlTag(block, "ARCH");
                if (archNum == "9") e.arch = "x64 (amd64)";
                else if (archNum == "0") e.arch = "x86 (i386)";
                else if (archNum == "12") e.arch = "ARM64";
                else e.arch = archNum.empty() ? "Unknown" : archNum;

                std::string maj = ExtractXmlTag(block, "MAJOR");
                std::string min = ExtractXmlTag(block, "MINOR");
                std::string bld = ExtractXmlTag(block, "BUILD");
                std::string spb = ExtractXmlTag(block, "SPBUILD");
                if (!maj.empty()) {
                    e.versionStr = maj + "." + min + "." + bld + (spb.empty() ? "" : "." + spb);
                }
                info.images.push_back(e);
                pos = endImg + 8;
            }
        }
    }

    fclose(f);
    return info;
}

} // namespace winpe
