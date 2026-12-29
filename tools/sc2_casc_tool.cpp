/* Optional read-only CASC inspection utility. Build with upstream CascLib. */
#include <CascLib.h>
#include <cctype>
#include <cstdio>
#include <filesystem>
#include <fstream>
#include <iostream>
#include <set>
#include <string>
#include <cstring>
#include <vector>

static bool sc2_casc_open(char const *path, HANDLE *storage) {
    CASC_OPEN_STORAGE_ARGS args{};
    args.Size = sizeof(args);
    args.szLocalPath = path;
    return CascOpenStorageEx(nullptr, &args, false, storage);
}

static int sc2_casc_copy(HANDLE storage, char const *path, std::ostream &output,
                         bool require_content) {
    HANDLE file = nullptr;
    if (!CascOpenFile(storage, path, 0, CASC_OPEN_BY_NAME, &file)) {
        std::fprintf(stderr, "CASC file open failed (%lu): %s\n",
                     static_cast<unsigned long>(GetCascError()), path);
        return 3;
    }
    ULONGLONG remaining = 0;
    if (!CascGetFileSize64(file, &remaining) || (require_content && !remaining)) {
        std::fprintf(stderr, "CASC file size query failed or file is empty (%lu): %s\n",
                     static_cast<unsigned long>(GetCascError()), path);
        CascCloseFile(file);
        return 4;
    }
    std::vector<unsigned char> buffer(1024 * 1024);
    while (remaining) {
        DWORD requested = static_cast<DWORD>(remaining > buffer.size() ? buffer.size() : remaining);
        DWORD read = 0;
        if (!CascReadFile(file, buffer.data(), requested, &read) || !read) {
            std::fprintf(stderr, "CASC file read failed (%lu): %s\n",
                         static_cast<unsigned long>(GetCascError()), path);
            CascCloseFile(file);
            return 4;
        }
        output.write(reinterpret_cast<char const *>(buffer.data()), read);
        if (!output) {
            std::fprintf(stderr, "output write failed: %s\n", path);
            CascCloseFile(file);
            return 5;
        }
        remaining -= read;
    }
    CascCloseFile(file);
    return 0;
}

static int sc2_casc_cat(HANDLE storage, char const *path) {
    return sc2_casc_copy(storage, path, std::cout, false);
}

static int sc2_casc_export(HANDLE storage, char const *prefix_arg, char const *out_dir) {
    std::string prefix = prefix_arg;
    for (char &ch : prefix) if (ch == '/') ch = '\\';
    std::string mask = prefix + "\\gamedata\\*.xml";
    CASC_FIND_DATA data{};
    HANDLE find = CascFindFirstFile(storage, mask.c_str(), &data, nullptr);
    if (!find) {
        std::fprintf(stderr, "CASC listing failed (%lu): %s\n",
                     static_cast<unsigned long>(GetCascError()), mask.c_str());
        return 3;
    }
    std::filesystem::path out(out_dir);
    if (std::filesystem::exists(out) && !std::filesystem::is_empty(out)) {
        std::fprintf(stderr, "export output must be new or empty: %s\n", out.string().c_str());
        CascFindClose(find);
        return 5;
    }
    std::filesystem::create_directories(out / "GameData");
    unsigned count = 0;
    do {
        std::string virtual_path = data.szFileName;
        for (char &ch : virtual_path) if (ch == '\\') ch = '/';
        std::string prefix_path = prefix;
        for (char &ch : prefix_path) if (ch == '\\') ch = '/';
        std::string file_prefix = prefix_path + "/gamedata/";
        if (virtual_path.rfind(file_prefix, 0) != 0) {
            std::fprintf(stderr, "unexpected catalog path: %s\n", data.szFileName);
            CascFindClose(find);
            return 5;
        }
        std::string relative = virtual_path.substr(file_prefix.size());
        if (relative.empty() || relative.find('/') != std::string::npos) {
            std::fprintf(stderr, "unexpected nested GameData path: %s\n", data.szFileName);
            CascFindClose(find);
            return 5;
        }
        std::filesystem::path dest = out / "GameData" / relative;
        if (std::filesystem::exists(dest)) {
            std::fprintf(stderr, "refusing to overwrite exported file: %s\n", dest.string().c_str());
            CascFindClose(find);
            return 5;
        }
        std::ofstream output(dest, std::ios::binary);
        if (!output) {
            std::fprintf(stderr, "cannot write audit file: %s\n", dest.string().c_str());
            CascFindClose(find);
            return 5;
        }
        int copy_result = sc2_casc_copy(storage, data.szFileName, output, true);
        output.flush();
        bool write_failed = !output;
        output.close();
        if (copy_result || write_failed || output.fail()) {
            std::error_code remove_error;
            std::filesystem::remove(dest, remove_error);
            CascFindClose(find);
            if (write_failed || output.fail()) std::fprintf(stderr, "output flush/close failed: %s\n", dest.string().c_str());
            return copy_result ? copy_result : 5;
        }
        ++count;
    } while (CascFindNextFile(find, &data));
    CascFindClose(find);
    if (!count) {
        std::fprintf(stderr, "no GameData XML files matched: %s\n", mask.c_str());
        return 3;
    }
    std::fprintf(stderr, "exported %u GameData XML files\n", count);
    return 0;
}

static int sc2_casc_export_mask(HANDLE storage, char const *mask, char const *out_dir) {
    CASC_FIND_DATA data{};
    HANDLE find = CascFindFirstFile(storage, mask, &data, nullptr);
    if (!find) {
        std::fprintf(stderr, "CASC listing failed (%lu): %s\n",
                     static_cast<unsigned long>(GetCascError()), mask);
        return 3;
    }
    std::filesystem::path out(out_dir);
    if (std::filesystem::exists(out) && !std::filesystem::is_empty(out)) {
        std::fprintf(stderr, "export output must be new or empty: %s\n", out.string().c_str());
        CascFindClose(find);
        return 5;
    }
    std::filesystem::create_directories(out);
    unsigned count = 0;
    do {
        std::string virtual_path = data.szFileName;
        for (char &ch : virtual_path) if (ch == '\\') ch = '/';
        std::filesystem::path relative(virtual_path);
        if (relative.empty() || relative.is_absolute()) {
            std::fprintf(stderr, "unexpected virtual path: %s\n", data.szFileName);
            CascFindClose(find);
            return 5;
        }
        for (auto const &part : relative) {
            if (part == "..") {
                std::fprintf(stderr, "unsafe virtual path: %s\n", data.szFileName);
                CascFindClose(find);
                return 5;
            }
        }
        std::filesystem::path dest = out / relative;
        if (std::filesystem::exists(dest)) {
            std::fprintf(stderr, "refusing to overwrite exported file: %s\n", dest.string().c_str());
            CascFindClose(find);
            return 5;
        }
        std::filesystem::create_directories(dest.parent_path());
        std::ofstream output(dest, std::ios::binary);
        if (!output) {
            CascFindClose(find);
            std::fprintf(stderr, "cannot write audit file: %s\n", dest.string().c_str());
            return 5;
        }
        int copy_result = sc2_casc_copy(storage, data.szFileName, output, true);
        output.flush();
        bool write_failed = !output;
        output.close();
        if (copy_result || write_failed || output.fail()) {
            std::error_code remove_error;
            std::filesystem::remove(dest, remove_error);
            CascFindClose(find);
            if (write_failed || output.fail()) std::fprintf(stderr, "output flush/close failed: %s\n", dest.string().c_str());
            return copy_result ? copy_result : 5;
        }
        ++count;
    } while (CascFindNextFile(find, &data));
    CascFindClose(find);
    if (!count) {
        std::fprintf(stderr, "no files matched: %s\n", mask);
        return 3;
    }
    std::fprintf(stderr, "exported %u files\n", count);
    return 0;
}

static int sc2_casc_export_list(HANDLE storage, char const *list_path, char const *out_dir) {
    std::ifstream list(list_path);
    if (!list) {
        std::fprintf(stderr, "cannot open CASC export list: %s\n", list_path);
        return 2;
    }
    std::filesystem::path out(out_dir);
    if (std::filesystem::exists(out) && !std::filesystem::is_empty(out)) {
        std::fprintf(stderr, "export output must be new or empty: %s\n", out.string().c_str());
        return 5;
    }
    std::filesystem::create_directories(out);
    std::set<std::string> seen;
    unsigned exported = 0;
    unsigned missing = 0;
    std::string line;
    while (std::getline(list, line)) {
        size_t first = line.find_first_not_of(" \t\r\n");
        if (first == std::string::npos || line[first] == '#') continue;
        size_t last = line.find_last_not_of(" \t\r\n");
        std::string relative = line.substr(first, last - first + 1);
        for (char &ch : relative) if (ch == '\\') ch = '/';
        std::filesystem::path relative_path(relative);
        if (relative_path.is_absolute() || relative.rfind("Assets/", 0) != 0) {
            std::fprintf(stderr, "unsafe or non-Assets model path in list: %s\n", relative.c_str());
            return 5;
        }
        for (auto const &part : relative_path) {
            if (part == "..") {
                std::fprintf(stderr, "unsafe model path in list: %s\n", relative.c_str());
                return 5;
            }
        }
        std::string folded = relative;
        for (char &ch : folded) ch = static_cast<char>(std::tolower(static_cast<unsigned char>(ch)));
        if (!seen.insert(folded).second) {
            std::fprintf(stderr, "duplicate model path in list: %s\n", relative.c_str());
            return 5;
        }
        std::string virtual_path = "mods\\liberty.sc2mod\\base.sc2assets\\" + relative;
        for (char &ch : virtual_path) if (ch == '/') ch = '\\';
        std::filesystem::path dest = out / relative_path;
        std::filesystem::create_directories(dest.parent_path());
        int copy_result = 0;
        std::filesystem::path exported_path = dest;
        for (unsigned attempt = 0; attempt < 2; ++attempt) {
            std::string candidate = virtual_path;
            std::filesystem::path candidate_dest = dest;
            if (attempt == 1) {
                if (candidate.size() < 3 || candidate.substr(candidate.size() - 3) != ".m3") break;
                candidate.replace(candidate.size() - 3, 3, ".m3x");
                candidate_dest.replace_extension(".m3x");
            }
            if (std::filesystem::exists(candidate_dest)) {
                std::fprintf(stderr, "refusing to overwrite exported model: %s\n", candidate_dest.string().c_str());
                return 5;
            }
            std::ofstream output(candidate_dest, std::ios::binary);
            if (!output) {
                std::fprintf(stderr, "cannot write model audit file: %s\n", candidate_dest.string().c_str());
                return 5;
            }
            copy_result = sc2_casc_copy(storage, candidate.c_str(), output, true);
            output.flush();
            bool write_failed = !output;
            output.close();
            if (copy_result || write_failed || output.fail()) {
                std::error_code remove_error;
                std::filesystem::remove(candidate_dest, remove_error);
                if (write_failed || output.fail()) {
                    std::fprintf(stderr, "model output flush/close failed: %s\n", candidate_dest.string().c_str());
                    return 5;
                }
                if (copy_result != 3) return copy_result;
                continue;
            }
            exported_path = candidate_dest;
            copy_result = 0;
            break;
        }
        if (copy_result) {
            ++missing;
            std::fprintf(stderr, "missing M3 and M3X model: %s\n", relative.c_str());
            continue;
        }
        ++exported;
        (void)exported_path;
    }
    if (list.bad()) {
        std::fprintf(stderr, "error reading CASC export list: %s\n", list_path);
        return 2;
    }
    if (!seen.size()) {
        std::fprintf(stderr, "CASC export list has no model paths: %s\n", list_path);
        return 3;
    }
    std::fprintf(stderr, "exported %u models; missing %u of %zu requested paths\n",
                 exported, missing, seen.size());
    return missing ? 6 : 0;
}

static int sc2_casc_ls(HANDLE storage, char const *mask) {
    CASC_FIND_DATA data{};
    HANDLE find = CascFindFirstFile(storage, mask, &data, nullptr);
    if (!find) {
        std::fprintf(stderr, "CASC listing failed (%lu): %s\n",
                     static_cast<unsigned long>(GetCascError()), mask);
        return 3;
    }
    do {
        HANDLE file = nullptr;
        ULONGLONG size = 0;
        if (!CascOpenFile(storage, data.szFileName, 0, CASC_OPEN_BY_NAME, &file) ||
            !CascGetFileSize64(file, &size)) {
            std::fprintf(stderr, "CASC file size query failed (%lu): %s\n",
                         static_cast<unsigned long>(GetCascError()), data.szFileName);
            if (file) CascCloseFile(file);
            CascFindClose(find);
            return 4;
        }
        CascCloseFile(file);
        std::printf("%s\t%llu\n", data.szFileName,
                    static_cast<unsigned long long>(size));
    } while (CascFindNextFile(find, &data));
    CascFindClose(find);
    return 0;
}

int main(int argc, char **argv) {
    if ((argc != 4 && argc != 5) || (std::strcmp(argv[2], "cat") && std::strcmp(argv[2], "ls") && std::strcmp(argv[2], "export") && std::strcmp(argv[2], "export-mask") && std::strcmp(argv[2], "export-list")) || ((!std::strcmp(argv[2], "export") || !std::strcmp(argv[2], "export-mask") || !std::strcmp(argv[2], "export-list")) && argc != 5)) {
        std::fprintf(stderr, "usage: sc2_casc_tool ROOT cat VIRTUAL_PATH | ls MASK | export VIRTUAL_PREFIX OUT_DIR | export-mask MASK OUT_DIR | export-list PATHS_FILE OUT_DIR\n");
        return 64;
    }
    HANDLE storage = nullptr;
    if (!sc2_casc_open(argv[1], &storage)) {
        std::fprintf(stderr, "CASC storage open failed (%lu): %s\n",
                     static_cast<unsigned long>(GetCascError()), argv[1]);
        return 2;
    }
    int result = !std::strcmp(argv[2], "cat") ? sc2_casc_cat(storage, argv[3])
        : !std::strcmp(argv[2], "export") ? sc2_casc_export(storage, argv[3], argv[4])
        : !std::strcmp(argv[2], "export-mask") ? sc2_casc_export_mask(storage, argv[3], argv[4])
        : !std::strcmp(argv[2], "export-list") ? sc2_casc_export_list(storage, argv[3], argv[4])
        : sc2_casc_ls(storage, argv[3]);
    CascCloseStorage(storage);
    return result;
}
