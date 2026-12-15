#pragma once

#include <charconv>
#include <cmath>
#include <algorithm>
#include <vector>
#include <string_view>

namespace source {
namespace fs=std::filesystem;
inline bool local_path(const fs::path& path) {
    return path.is_absolute() && path.root_name().native().size() == 2
        && GetDriveTypeW(path.root_path().c_str()) == DRIVE_FIXED;
}

inline bool plain_path(const fs::path& path) {
    if (!local_path(path)) return false;
    auto current = path.root_path();
    for (const auto& part : path.relative_path()) {
        if (part == L"." || part == L"..") return false;
        current /= part;
        const DWORD attributes = GetFileAttributesW(current.c_str());
        if (attributes == INVALID_FILE_ATTRIBUTES || (attributes & FILE_ATTRIBUTE_REPARSE_POINT))
            return false;
    }
    return true;
}

struct File {
    fs::path path;
    unsigned long long size=0,stamp=0;
    bool load(const fs::path& input) {
        if(!plain_path(input))return false;
        WIN32_FILE_ATTRIBUTE_DATA data{};
        if(!GetFileAttributesExW(input.c_str(),GetFileExInfoStandard,&data) ||
           data.dwFileAttributes & FILE_ATTRIBUTE_DIRECTORY)return false;
        path=input;
        size=(static_cast<unsigned long long>(data.nFileSizeHigh)<<32)|data.nFileSizeLow;
        stamp=(static_cast<unsigned long long>(data.ftLastWriteTime.dwHighDateTime)<<32)|data.ftLastWriteTime.dwLowDateTime;
        return true;
    }
    bool operator==(const File& b) const {
        return size==b.size && stamp==b.stamp && path==b.path;
    }
};
}
