#include <iostream>
#include <vector>
#include <string>
#include <filesystem>

namespace fs = std::filesystem;

#define scast static_cast
#define rcast reinterpret_cast


#include <Windows.h>


#define   FLAG_Copied         0x80
typedef   unsigned char       ubyte;
typedef   unsigned short      uword;

uword lzrwkh_decompress_chunk(ubyte* Source, ubyte* Dest, uword SourceSize)
{
    uword     X = 3;
    uword     Y = 0;
    uword     Pos, Size, K;
    uword     Command = (Source[1] << 8) + Source[2];
    ubyte     Bit = 16;
    if (Source[0] == FLAG_Copied)
    {
        //for (Y = 1; Y < SourceSize; Dest[Y - 1] = Source[Y++]);
        memcpy(Dest, Source + 1, SourceSize - 1);
        return(SourceSize - 1);
    }
    for (; X < SourceSize;)
    {
        if (Bit == 0)
        {
            Command = (Source[X++] << 8);
            Command += Source[X++];
            Bit = 16;
        }
        if (Command & 0x8000)
        {
            Pos = (Source[X++] << 4);
            Pos += (Source[X] >> 4);
            if (Pos)
            {
                Size = (Source[X++] & 0x0f) + 3;
                for (K = 0; K < Size; K++)
                    Dest[Y + K] = Dest[Y - Pos + K];
                Y += Size;
            } else {
                Size = (Source[X++] << 8);
                Size += Source[X++] + 16;
                for (K = 0; K < Size; Dest[Y + K++] =
                    Source[X]);
                X++;
                Y += Size;
            }
        } else Dest[Y++] = Source[X++];
        Command <<= 1;
        Bit--;
    }
    return(Y);
}

size_t lzrwkh_decompress(const uint8_t* compressed, uint8_t* decompressed, const size_t compressedSize) {
    size_t srcPos = 0;
    size_t dstSize = 0;
    while (srcPos < compressedSize) {
        const uint16_t chunkSize = *rcast<const uint16_t*>(compressed + srcPos);
        srcPos += sizeof(uint16_t);
        dstSize += lzrwkh_decompress_chunk((uint8_t*)compressed + srcPos, decompressed + dstSize, chunkSize);
        srcPos += chunkSize;
    }
    return dstSize;
}

constexpr uint64_t kMagicKRTEZ = 0x7A6574726B;
constexpr uint64_t kMagicKRTEK = 0x6B6574726B;

#pragma pack(push, 1)
struct KRTEKPakHeader {
    uint64_t    magic;
    uint32_t    tocOffset;
    uint32_t    tocSize;
    uint32_t    compressionLevel;
};

struct KRTEKTocRecord {      // 128 bytes each
    char        name[120];
    uint32_t    offset;
    uint32_t    size;
};
#pragma pack(pop)


struct MappedWinFile {
    HANDLE          hFile;
    HANDLE          hMemory;
    size_t          size;
    const uint8_t*  ptr;
};

// WinApi is weird and sometimes can return you a null handle instead of invalid
constexpr bool WinHandleValid(HANDLE h) {
    return h && INVALID_HANDLE_VALUE != h;
}

inline void WinHandleClose(HANDLE& h) {
    if (WinHandleValid(h)) {
        ::CloseHandle(h);
        h = INVALID_HANDLE_VALUE;
    }
}

static bool MapWinFile(const fs::path& path, MappedWinFile& outFile) {
    bool result = false;

    HANDLE hFile, hMemory = INVALID_HANDLE_VALUE;
    hFile = ::CreateFileW(path.wstring().c_str(), GENERIC_READ, FILE_SHARE_READ, nullptr, OPEN_EXISTING, FILE_ATTRIBUTE_NORMAL, nullptr);

    if (WinHandleValid(hFile)) {
        LARGE_INTEGER length;
        ::GetFileSizeEx(hFile, &length);

        hMemory = ::CreateFileMappingW(hFile, nullptr, PAGE_READONLY, length.HighPart, length.LowPart, nullptr);
        if (WinHandleValid(hMemory)) {
            const uint8_t* data = rcast<uint8_t*>(::MapViewOfFile(hMemory, FILE_MAP_READ, 0, 0, length.QuadPart));
            if (data) {
                outFile.hFile = hFile;
                outFile.hMemory = hMemory;
                outFile.size = length.QuadPart;
                outFile.ptr = data;

                result = true;
            }
        }
    }

    if (!result) {
        WinHandleClose(hMemory);
        WinHandleClose(hFile);
    }

    return result;
}

static void UnmapWinFile(MappedWinFile& file) {
    if (file.ptr) {
        ::UnmapViewOfFile(file.ptr);
        file.ptr = nullptr;
    }

    WinHandleClose(file.hMemory);
    WinHandleClose(file.hFile);

    file.size = 0;
}

static bool DumpToWinFile(const fs::path& path, const void* data, const size_t dataLength) {
    bool result = false;

    HANDLE hFile = ::CreateFileW(path.wstring().c_str(), GENERIC_WRITE, FILE_SHARE_WRITE, nullptr, CREATE_ALWAYS, FILE_ATTRIBUTE_NORMAL, nullptr);
    if (WinHandleValid(hFile)) {
        const DWORD bytesToWrite = scast<DWORD>(dataLength);
        DWORD bytesWritten = 0;
        result = ::WriteFile(hFile, data, bytesToWrite, &bytesWritten, nullptr) && (bytesWritten == bytesToWrite);
        ::CloseHandle(hFile);
    }

    return result;
}


int wmain(int argc, wchar_t** argv) {
    fs::path inputPack(argv[1]);
    fs::path outputPath(argv[2]);

    MappedWinFile file;
    if (MapWinFile(inputPack, file)) {

        fs::create_directories(outputPath);

        const KRTEKPakHeader* hdr = rcast<const KRTEKPakHeader*>(file.ptr);
        const KRTEKTocRecord* toc = rcast<const KRTEKTocRecord*>(file.ptr + hdr->tocOffset);

        const bool isCompressed = (hdr->magic == kMagicKRTEZ);
        if (isCompressed) {
            std::wcout << L"Archive is KRTEZ, compressed" << std::endl;
        } else {
            std::wcout << L"Archive is KRTEK, uncompressed" << std::endl;
        }

        const size_t numTocRecords = hdr->tocSize / sizeof(KRTEKTocRecord);
        for (size_t i = 0; i < numTocRecords; ++i) {
            fs::path fileName(toc[i].name);

            if (!isCompressed) {
                std::wcout << L"Extracting " << fileName << ",  size = " << toc[i].size << " bytes" << std::endl;
                DumpToWinFile(outputPath / fileName, file.ptr + toc[i].offset, toc[i].size);
            } else {
                const uint8_t* compressed = file.ptr + toc[i].offset;
                const uint32_t decompressedSize = rcast<const uint32_t*>(compressed)[1];

                std::wcout << L"Extracting " << fileName << ", comp = " << toc[i].size << ",  decomp = " << decompressedSize << std::endl;

                std::vector<uint8_t> decompressed(decompressedSize);
                lzrwkh_decompress(compressed + sizeof(uint32_t[2]), decompressed.data(), toc[i].size - sizeof(uint32_t[2]));
                DumpToWinFile(outputPath / fileName, decompressed.data(), decompressed.size());
            }
        }

        UnmapWinFile(file);
    }

    return 0;
}

