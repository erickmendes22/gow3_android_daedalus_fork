// SPDX-License-Identifier: GPL-2.0-or-later
#pragma once
#include <cstdio>
#include <cstdlib>
#include <filesystem>
#include <fstream>
#include <string>
#include <vector>

namespace Gow109 {
namespace fs = std::filesystem;
inline bool Bucket(const fs::path& path) {
    const auto name = path.filename().string();
    return name.size() == 64 && name.find_first_not_of("0123456789abcdef") == std::string::npos;
}

// Each bucket owns one permutation numbering. Never merge two buckets or
// include pipeline binaries. WriteVector publishes new blobs by rename.
template<class Profile>
inline size_t Seed(const fs::path& runtime, const Profile& active) {
    std::error_code ec;
    const auto bucket = runtime.parent_path();
    const auto root = bucket.parent_path();
    if (runtime.filename() != "runtime" || root.filename() != "gpu-r106" ||
        !Bucket(bucket)) return 0;
    const auto target = runtime / "cache/CUSA07408";
    // Offline attempts can leave an empty database directory. On Android
    // rename can atomically replace it, but never a populated directory.
    if (fs::exists(target,ec) && (fs::is_symlink(target,ec) ||
        !fs::is_directory(target,ec) || !fs::is_empty(target,ec))) return 0;
    if (ec) return 0;
    fs::path donor;
    size_t most = 0;
    for (fs::directory_iterator it(root,ec), end; !ec && it != end; it.increment(ec)) {
        const auto path = it->path();
        if (path == bucket || !Bucket(path) || it->is_symlink(ec)) continue;
        const auto dir = path / "runtime/cache/CUSA07408";
        std::error_code err;
        if (fs::file_size(dir / "profile.bin",err) != sizeof(Profile) || err) continue;
        Profile saved{};
        std::ifstream file(dir / "profile.bin",std::ios::binary);
        if (!file.read(reinterpret_cast<char*>(&saved),sizeof(saved)) || saved != active) continue;
        size_t keys = 0, meta = 0, spv = 0;
        for (fs::directory_iterator i(dir,err), last; !err && i != last; i.increment(err)) {
            auto ext = i->path().extension();
            keys += ext == ".key";
            meta += ext == ".meta";
            spv += ext == ".spv";
        }
        if (!err && keys > most && meta && spv) { donor = dir; most = keys; }
    }
    if (!most || ec) {
        std::fprintf(stderr,"GOW111 seed no compatible donor error=%d\n",ec.value());
        return 0;
    }
    fs::create_directories(target.parent_path(),ec);
    if (ec) return 0;
    auto stage = target.parent_path() / ".gow109-seed";
    if (!fs::create_directory(stage,ec)) return 0;
    for (fs::directory_iterator it(donor,ec), end; !ec && it != end; it.increment(ec)) {
        const auto path = it->path();
        const auto ext = path.extension();
        if (path.filename() != "profile.bin" && ext != ".spv" && ext != ".meta" && ext != ".key") continue;
        if (it->is_symlink(ec) || !it->is_regular_file(ec) || !it->file_size(ec) || ec) {
            ec = std::make_error_code(std::errc::invalid_argument);
            break;
        }
        fs::create_hard_link(path,stage / path.filename(),ec);
        if (ec == std::errc::operation_not_permitted || ec == std::errc::permission_denied ||
            ec == std::errc::operation_not_supported || ec == std::errc::cross_device_link)
            fs::copy_file(path,stage / path.filename(),fs::copy_options::none,ec);
        if (ec) break;
    }
    if (!ec) fs::rename(stage,target,ec);
    if (ec) {
        std::fprintf(stderr,"GOW111 seed publish failed error=%d\n",ec.value());
        fs::remove_all(stage,ec);
        return 0;
    }
    return most;
}
}
