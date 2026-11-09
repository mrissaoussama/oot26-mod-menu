#include "sdfs.hpp"
#include "log.hpp"
#include <nn/fs.hpp>

namespace nn::fs {
    Result DeleteFile(char const* path);
}

namespace oot::sdfs {

    namespace {
        int s_Mounted; /* 0 not tried, 1 ok, -1 failed */
        nn::fs::DirectoryEntry s_Entries[64];
    }

    bool Ready() {
        if (s_Mounted == 0) {
            Result r = nn::fs::MountSdCardForDebug("sd");
            s_Mounted = R_SUCCEEDED(r) ? 1 : -1;
            Line l; l << "[oottools] sd mount result="; l.Hex(r);
            if (s_Mounted == 1) {
                nn::fs::CreateDirectory("sd:/oottools");
                nn::fs::CreateDirectory(TasDir);
            }
        }
        return s_Mounted == 1;
    }

    bool Exists(const char* path) {
        if (!Ready()) return false;
        nn::fs::FileHandle h{};
        if (R_FAILED(nn::fs::OpenFile(&h, path, nn::fs::OpenMode_Read))) return false;
        nn::fs::CloseFile(h);
        return true;
    }

    s64 ReadAll(const char* path, void* buf, u64 size) {
        if (!Ready()) return -1;
        nn::fs::FileHandle h{};
        if (R_FAILED(nn::fs::OpenFile(&h, path, nn::fs::OpenMode_Read))) return -1;
        long fileSize = 0;
        s64 result = -1;
        if (R_SUCCEEDED(nn::fs::GetFileSize(&fileSize, h))) {
            u64 n = static_cast<u64>(fileSize) < size ? static_cast<u64>(fileSize) : size;
            if (R_SUCCEEDED(nn::fs::ReadFile(h, 0, buf, n))) result = static_cast<s64>(n);
        }
        nn::fs::CloseFile(h);
        return result;
    }

    s64 ReadAt(const char* path, u64 offset, void* buf, u64 size) {
        if (!Ready()) return -1;
        nn::fs::FileHandle h{};
        if (R_FAILED(nn::fs::OpenFile(&h, path, nn::fs::OpenMode_Read))) return -1;
        long fileSize = 0;
        s64 result = -1;
        if (R_SUCCEEDED(nn::fs::GetFileSize(&fileSize, h)) && offset <= static_cast<u64>(fileSize)) {
            u64 left = static_cast<u64>(fileSize) - offset;
            u64 n = left < size ? left : size;
            if (R_SUCCEEDED(nn::fs::ReadFile(h, static_cast<s64>(offset), buf, n))) result = static_cast<s64>(n);
        }
        nn::fs::CloseFile(h);
        return result;
    }

    bool WriteAll(const char* path, const void* data, u64 size) {
        if (!Ready()) return false;
        nn::fs::DeleteFile(path);
        if (R_FAILED(nn::fs::CreateFile(path, static_cast<s64>(size)))) return false;
        nn::fs::FileHandle h{};
        if (R_FAILED(nn::fs::OpenFile(&h, path, nn::fs::OpenMode_Write))) return false;
        bool ok = R_SUCCEEDED(nn::fs::WriteFile(h, 0, data, size, nn::fs::WriteOption::CreateOption(nn::fs::WriteOptionFlag_Flush)));
        nn::fs::CloseFile(h);
        return ok;
    }

    int List(const char* dir, char (*out)[64], int max) {
        if (!Ready()) return -1;
        nn::fs::DirectoryHandle h{};
        if (R_FAILED(nn::fs::OpenDirectory(&h, dir, nn::fs::OpenDirectoryMode_File))) return -1;
        s64 count = 0;
        int n = 0;
        if (R_SUCCEEDED(nn::fs::ReadDirectory(&count, s_Entries, h, 64))) {
            for (s64 i = 0; i < count && n < max; i++) {
                int k = 0;
                for (; k < 63 && s_Entries[i].m_Name[k]; k++) out[n][k] = s_Entries[i].m_Name[k];
                out[n][k] = 0;
                n++;
            }
        }
        nn::fs::CloseDirectory(h);
        return n;
    }

}
