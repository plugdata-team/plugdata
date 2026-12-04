/*
 // Copyright (c) 2025 Timothy Schoen
 // For information on usage and redistribution, and for a DISCLAIMER OF ALL
 // WARRANTIES, see the file, "LICENSE.txt," in this distribution.
 */

#pragma once
#include <fstream>
#include <xz/src/liblzma/api/lzma.h>

#if (defined(__cpp_lib_filesystem) || __has_include(<filesystem>)) && (!defined(__APPLE__) || __ENVIRONMENT_MAC_OS_X_VERSION_MIN_REQUIRED__ >= 101500)
#    include <filesystem>
namespace fs = std::filesystem;
#elif defined(__cpp_lib_experimental_filesystem)
#    include <experimental/filesystem>
namespace fs = std::experimental::filesystem;
#else
#    include <ghc_filesystem/include/ghc/filesystem.hpp>
namespace fs = ghc::filesystem;
#endif

struct Decompress {
    static bool extractXz(uint8_t const* data, int const dataSize, HeapArray<uint8_t>& decompressedData)
    {
        lzma_stream strm = LZMA_STREAM_INIT;
        if (lzma_stream_decoder(&strm, UINT64_MAX, 0) != LZMA_OK) {
            return false;
        }

        strm.next_in = data;
        strm.avail_in = dataSize;

        uint8_t buffer[8192];
        lzma_ret ret;
        do {
            strm.next_out = buffer;
            strm.avail_out = sizeof(buffer);

            ret = lzma_code(&strm, LZMA_FINISH);
            size_t const written = sizeof(buffer) - strm.avail_out;
            decompressedData.insert(decompressedData.end(), buffer, buffer + written);

            if (ret != LZMA_OK && ret != LZMA_STREAM_END) {
                lzma_end(&strm);
                return false;
            }
        } while (ret != LZMA_STREAM_END);

        lzma_end(&strm);
        return true;
    }

    static std::pair<std::string, std::string> parsePaxPathAndLink(uint8_t const* data, size_t size)
    {
        std::string path, linkpath;
        std::string paxData(reinterpret_cast<char const*>(data), size);
        std::istringstream stream(paxData);
        std::string line;

        while (std::getline(stream, line, '\n')) {
            if (line.empty())
                continue;

            // Find the first space to separate length from key=value
            size_t spacePos = line.find(' ');
            if (spacePos == std::string::npos)
                continue;

            // Extract the key=value part
            std::string keyValue = line.substr(spacePos + 1);

            // Find the '=' separator
            size_t equalPos = keyValue.find('=');
            if (equalPos == std::string::npos)
                continue;

            std::string key = keyValue.substr(0, equalPos);
            std::string value = keyValue.substr(equalPos + 1);

            if (key == "path") {
                path = value;
            } else if (key == "linkpath") {
                linkpath = value;
            }
        }

        return { path, linkpath };
    }

    struct MemoryReader {
        uint8_t const* data;
        size_t size;
        size_t position = 0;

        size_t read(uint8_t* dest, size_t const n)
        {
            auto const count = std::min(n, size - position);
            std::memcpy(dest, data + position, count);
            position += count;
            return count;
        }
    };

    // Decompresses on demand, so the whole archive is never in memory at once
    struct XzReader {
        lzma_stream strm = LZMA_STREAM_INIT;
        bool ok;
        bool finished = false;

        XzReader(uint8_t const* data, size_t const size)
        {
            ok = lzma_stream_decoder(&strm, UINT64_MAX, 0) == LZMA_OK;
            strm.next_in = data;
            strm.avail_in = size;
        }

        ~XzReader()
        {
            lzma_end(&strm);
        }

        size_t read(uint8_t* dest, size_t const n)
        {
            strm.next_out = dest;
            strm.avail_out = n;
            while (ok && !finished && strm.avail_out > 0) {
                auto const ret = lzma_code(&strm, LZMA_FINISH);
                if (ret == LZMA_STREAM_END)
                    finished = true;
                else if (ret != LZMA_OK)
                    ok = false;
            }
            return n - strm.avail_out;
        }

        // Decode the rest of the stream, so damage after the tar's end marker still fails
        bool finish()
        {
            uint8_t buffer[8192];
            while (ok && !finished)
                read(buffer, sizeof(buffer));
            return ok;
        }
    };

    static bool extractTar(uint8_t const* data, size_t size, File const& destRoot)
    {
        MemoryReader reader { data, size };
        return extractTar(reader, destRoot);
    }

    template<typename Reader>
    static bool extractTar(Reader& reader, File const& destRoot)
    {
        // Convert destination root to fs::path
#if JUCE_WINDOWS
        fs::path destPath(destRoot.getFullPathName().toWideCharPointer());
#else
        fs::path destPath(destRoot.getFullPathName().toStdString());
#endif

        std::string longLinkName;         // For GNU tar @@LongLink entries
        std::string paxPath, paxLinkPath; // For Pax extended headers

        uint8_t header[512];
        HeapArray<uint8_t> buffer(64 * 1024);

        auto const readString = [&reader](std::string& dest, size_t const size) {
            dest.resize(size);
            return reader.read(reinterpret_cast<uint8_t*>(dest.data()), size) == size;
        };
        auto const skip = [&reader, &buffer](size_t size) {
            while (size > 0) {
                auto const chunk = std::min(size, buffer.size());
                if (reader.read(buffer.data(), chunk) != chunk)
                    return false;
                size -= chunk;
            }
            return true;
        };
        auto const paddingFor = [](size_t const fileSize) { return ((fileSize + 511) & ~static_cast<size_t>(511)) - fileSize; };
        size_t constexpr maxMetadataSize = 16 * 1024 * 1024;
        // Octal fields aren't necessarily null-terminated
        auto const parseOctal = [&header](size_t const offset, size_t const length) {
            char field[13] = {};
            std::memcpy(field, header + offset, std::min(length, sizeof(field) - 1));
            return std::strtoull(field, nullptr, 8);
        };

        while (reader.read(header, 512) == 512) {
            if (header[0] == '\0')
                break; // End of archive

            // Get file name - handle both name and prefix fields for long paths
            std::string name;

            if (!longLinkName.empty()) {
                // Use the long name from previous @@LongLink entry
                name = longLinkName;
                longLinkName.clear();
            } else if (!paxPath.empty()) {
                // Use the path from previous Pax header
                name = paxPath;
                paxPath.clear();
            } else {
                // Extract name from header (100 bytes at offset 0)
                char nameField[101] = { 0 };
                std::memcpy(nameField, header, 100);
                name = std::string(nameField);

                // Check if there's a prefix field (155 bytes at offset 345)
                char prefixField[156] = { 0 };
                std::memcpy(prefixField, header + 345, 155);
                std::string prefix(prefixField);

                if (!prefix.empty()) {
                    name = prefix + "/" + name;
                }
            }

            if (name.empty())
                break;

            // Clean up the path
            name.erase(name.find_last_not_of(" \t\n\r\f\v\0") + 1);

            std::string linkTarget;
            if (!paxLinkPath.empty()) {
                // Use linkpath from Pax header
                linkTarget = paxLinkPath;
            } else {
                // Extract linkname from header (100 bytes at offset 157)
                char linkField[101] = { 0 };
                std::memcpy(linkField, header + 157, 100);
                linkTarget = std::string(linkField);
                linkTarget.erase(linkTarget.find_last_not_of(" \t\n\r\f\v\0") + 1);
            }

#if !JUCE_WINDOWS
            // Get file permissions
            auto permissions = fs::perms::none;
            mode_t mode = static_cast<mode_t>(
                parseOctal(100, 8));

            // Convert mode to fs::perms
            if (mode & 0400)
                permissions |= fs::perms::owner_read;
            if (mode & 0200)
                permissions |= fs::perms::owner_write;
            if (mode & 0100)
                permissions |= fs::perms::owner_exec;
            if (mode & 0040)
                permissions |= fs::perms::group_read;
            if (mode & 0020)
                permissions |= fs::perms::group_write;
            if (mode & 0010)
                permissions |= fs::perms::group_exec;
            if (mode & 0004)
                permissions |= fs::perms::others_read;
            if (mode & 0002)
                permissions |= fs::perms::others_write;
            if (mode & 0001)
                permissions |= fs::perms::others_exec;
#endif
            // Get file size (octal)
            size_t fileSize = parseOctal(124, 12);

            // Determine type
            char typeFlag = header[156];

            // Handle GNU tar long link entries
            if (typeFlag == 'L') {
                // This is a @@LongLink entry - read the long filename
                if (fileSize > maxMetadataSize) {
                    if (!skip(fileSize + paddingFor(fileSize)))
                        break; // End of archive
                    continue;
                }
                if (!readString(longLinkName, fileSize) || !skip(paddingFor(fileSize)))
                    break; // End of archive
                // Remove null terminator if present
                if (!longLinkName.empty() && longLinkName.back() == '\0') {
                    longLinkName.pop_back();
                }
                continue;
            }

            // Handle PaxHeaders (POSIX extended headers)
            if (typeFlag == 'x' || name.find("PaxHeaders.") == 0) {
                // Parse path and linkpath from Pax header
                if (fileSize > maxMetadataSize) {
                    if (!skip(fileSize + paddingFor(fileSize)))
                        break; // End of archive
                    continue;
                }
                std::string paxData;
                if (!readString(paxData, fileSize) || !skip(paddingFor(fileSize)))
                    break; // End of archive
                auto [path, linkpath] = parsePaxPathAndLink(reinterpret_cast<uint8_t const*>(paxData.data()), paxData.size());
                paxPath = path;
                paxLinkPath = linkpath;
                continue;
            }

#if JUCE_WINDOWS
            fs::path outPath = destPath / String::fromUTF8(name.c_str()).toWideCharPointer();
#else
            fs::path outPath = destPath / name;
#endif

            size_t dataRead = 0;
            try {
                if (typeFlag == '5') {
                    // Directory
                    fs::create_directories(outPath);
#if !JUCE_WINDOWS
                    fs::permissions(outPath, permissions);
#endif
                } else if (typeFlag == '0' || typeFlag == '\0') {
                    // Regular file
                    fs::create_directories(outPath.parent_path());

                    std::ofstream out(outPath, std::ios::binary);
                    if (!out) {
                        return false;
                    }

                    while (dataRead < fileSize) {
                        auto const chunk = std::min(fileSize - dataRead, buffer.size());
                        auto const count = reader.read(buffer.data(), chunk);
                        out.write(reinterpret_cast<char const*>(buffer.data()), count);
                        dataRead += count;

                        if (count < chunk || !out.good()) {
                            out.close();
                            fs::remove(outPath); // cleanup partial file
                            return false;
                        }
                    }
                    out.close();

#if !JUCE_WINDOWS
                    fs::permissions(outPath, permissions);
#endif
                }
#if !JUCE_WINDOWS
                else if (typeFlag == '2') {
                    // Symbolic link
                    // Ensure parent directory exists
                    fs::create_directories(outPath.parent_path());

                    // Remove existing file/link if it exists
                    if (fs::exists(outPath) || fs::is_symlink(outPath)) {
                        fs::remove(outPath);
                    }

                    // Create symbolic link
                    fs::create_symlink(linkTarget, outPath);
                } else if (typeFlag == '1') {
                    // Hard link
                    // Ensure parent directory exists
                    fs::create_directories(outPath.parent_path());

                    // Convert relative link target to absolute path within the destination
                    fs::path targetPath;
                    if (fs::path(linkTarget).is_relative()) {
                        targetPath = destPath / linkTarget;
                    } else {
                        // For absolute paths in tar, they're relative to the extraction root
                        targetPath = destPath / fs::path(linkTarget).relative_path();
                    }

                    // Remove existing file/link if it exists
                    if (fs::exists(outPath) || fs::is_symlink(outPath)) {
                        fs::remove(outPath);
                    }

                    // Create hard link (only if target exists)
                    if (fs::exists(targetPath)) {
                        fs::create_hard_link(targetPath, outPath);
                    } else {
                    }
                }
#endif
            } catch (fs::filesystem_error const&) {
                // Handle filesystem errors
                return false;
            }

            // Clear pax linkpath after use (path is already cleared above)
            paxLinkPath.clear();

            if (!skip(fileSize - dataRead + paddingFor(fileSize)))
                break; // End of archive
        }
        return true;
    }

    static bool extractTarXz(uint8_t const* data, int const dataSize, File const& destRoot)
    {
        XzReader reader(data, dataSize);
        return extractTar(reader, destRoot) && reader.finish();
    }
};
