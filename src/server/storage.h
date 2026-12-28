#pragma once
#include "game/bay_sync.h"
#include <windows.h>

namespace mc::game::bay {

// Profiles are single filenames in the operator's working directory. No input from peers selects a file.
class Storage {
    HANDLE lock_ = INVALID_HANDLE_VALUE;
    std::string path_;
    std::vector<uint8_t> saved_;
public:
    Storage() = default;
    Storage(const Storage&) = delete;
    Storage& operator=(const Storage&) = delete;
    ~Storage() { if (lock_ != INVALID_HANDLE_VALUE) CloseHandle(lock_); }

    bool Open(const std::string& profile, int& part, Parking& parking) {
        if (profile.empty() || profile.size() > 32 || profile.front() == '-' ||
            profile.find_first_not_of("abcdefghijklmnopqrstuvwxyzABCDEFGHIJKLMNOPQRSTUVWXYZ0123456789_-") != std::string::npos)
            return false;
        path_ = "Mafia2Server-" + profile + ".bay";
        lock_ = CreateFileA((path_ + ".lock").c_str(), GENERIC_WRITE, 0, nullptr, CREATE_NEW,
                            FILE_FLAG_OPEN_REPARSE_POINT | FILE_FLAG_DELETE_ON_CLOSE, nullptr);
        if (lock_ == INVALID_HANDLE_VALUE) return false;
        HANDLE file = CreateFileA(path_.c_str(), GENERIC_READ, FILE_SHARE_READ, nullptr, OPEN_EXISTING,
                                  FILE_FLAG_OPEN_REPARSE_POINT, nullptr);
        if (file == INVALID_HANDLE_VALUE) return GetLastError() == ERROR_FILE_NOT_FOUND;
        uint8_t data[128]{};
        DWORD size = 0;
        BY_HANDLE_FILE_INFORMATION info{};
        const bool ok = GetFileInformationByHandle(file, &info) && !(info.dwFileAttributes & FILE_ATTRIBUTE_REPARSE_POINT) &&
                        ReadFile(file, data, sizeof data, &size, nullptr);
        CloseHandle(file);
        if (!ok || size >= sizeof data) return false;
        net::ByteReader r(data, size);
        if (r.Str(8) != "M2BAY1") return false;
        const int preset = r.U8();
        if (preset < 1 || preset > 6 || !ReadParking(r, parking) || !r.AtEnd()) return false;
        if (!part) part = preset;
        saved_.assign(data, data + size);
        return true;
    }

    bool Save(const Scene& scene) {
        net::ByteWriter w;
        w.Str("M2BAY1");
        w.U8(scene.part);
        WriteParking(w, scene.parked);
        if (w.Buffer() == saved_) return true;
        const auto tmp = path_ + ".tmp-" + std::to_string(GetCurrentProcessId());
        HANDLE file = CreateFileA(tmp.c_str(), GENERIC_WRITE, 0, nullptr, CREATE_NEW, FILE_ATTRIBUTE_NORMAL, nullptr);
        if (file == INVALID_HANDLE_VALUE) return false;
        DWORD written = 0;
        const bool ok = WriteFile(file, w.Data(), static_cast<DWORD>(w.Size()), &written, nullptr) &&
                        written == w.Size() && FlushFileBuffers(file);
        CloseHandle(file);
        if (!ok || !MoveFileExA(tmp.c_str(), path_.c_str(), MOVEFILE_REPLACE_EXISTING | MOVEFILE_WRITE_THROUGH)) {
            DeleteFileA(tmp.c_str());
            return false;
        }
        saved_ = w.Take();
        return true;
    }
};

}  // namespace mc::game::bay
