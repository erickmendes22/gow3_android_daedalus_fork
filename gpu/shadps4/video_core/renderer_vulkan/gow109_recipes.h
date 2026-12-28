// SPDX-License-Identifier: GPL-2.0-or-later
#pragma once
#include <cstdio>
#include <algorithm>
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
inline size_t Seed(const fs::path& runtime, const Profile& active, const std::string& title="CUSA07408") {
    if (title!="CUSA07408" && title!="CUSA07410" && title!="CUSA07411" && title!="CUSA07412") return 0;
    std::error_code ec;
    const auto bucket = runtime.parent_path();
    const auto root = bucket.parent_path();
    if (runtime.filename() != "runtime" || root.filename() != "gpu-r106" ||
        !Bucket(bucket)) return 0;
    const auto target = runtime / "cache" / title;
    // The driver can checkpoint before the recipe database acquires any
    // keys. Its private subdirectory alone is not a populated recipe cache.
    bool shell=false,has_profile=false;
    if (fs::exists(target,ec)) {
        if (fs::is_symlink(target,ec) || !fs::is_directory(target,ec) || ec) return 0;
        for (fs::directory_iterator it(target,ec),end; !ec && it!=end; it.increment(ec)) {
            if (it->is_symlink(ec) || ec) return 0;
            if (it->path().filename()=="driver-v1" && it->is_directory(ec)) {
                shell=true;
                continue;
            }
            if (it->path().filename()!="profile.bin" || !it->is_regular_file(ec) ||
                it->file_size(ec)!=sizeof(Profile) || ec) return 0;
            Profile saved{};
            std::ifstream file(it->path(),std::ios::binary);
            if (!file.read(reinterpret_cast<char*>(&saved),sizeof(saved)) || saved!=active)
                return 0;
            shell=has_profile=true;
        }
    }
    if (ec) return 0;
    fs::path donor;
    size_t most = 0, candidates = 0, compatible = 0;
    for (fs::directory_iterator it(root,ec), end; !ec && it != end; it.increment(ec)) {
        const auto path = it->path();
        if (path == bucket || !Bucket(path) || it->is_symlink(ec)) continue;
        const auto dir = path / "runtime/cache" / title;
        std::error_code err;
        if (fs::file_size(dir / "profile.bin",err) != sizeof(Profile) || err) continue;
        ++candidates;
        Profile saved{};
        std::ifstream file(dir / "profile.bin",std::ios::binary);
        if (!file.read(reinterpret_cast<char*>(&saved),sizeof(saved)) || saved != active) continue;
        ++compatible;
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
        std::fprintf(stderr,"GOW116 seed candidates=%zu compatible=%zu error=%d\n",
                     candidates,compatible,ec.value());
        return 0;
    }
    fs::create_directories(target.parent_path(),ec);
    if (ec) return 0;
    auto stage = target.parent_path() / ".gow109-seed";
    if (!fs::create_directory(stage,ec)) return 0;
    std::vector<fs::path> names;
    for (fs::directory_iterator it(donor,ec), end; !ec && it != end; it.increment(ec)) {
        const auto path = it->path();
        const auto ext = path.extension();
        if (path.filename() != "profile.bin" && ext != ".spv" && ext != ".meta" && ext != ".key") continue;
        if (it->is_symlink(ec) || !it->is_regular_file(ec) || !it->file_size(ec) || ec) {
            ec = std::make_error_code(std::errc::invalid_argument);
            break;
        }
        if (shell && has_profile && path.filename()=="profile.bin") continue;
        if (shell) names.push_back(path.filename());
        fs::create_hard_link(path,stage / path.filename(),ec);
        if (ec == std::errc::operation_not_permitted || ec == std::errc::permission_denied ||
            ec == std::errc::operation_not_supported || ec == std::errc::cross_device_link)
            fs::copy_file(path,stage / path.filename(),fs::copy_options::none,ec);
        if (ec) break;
    }
    if (!ec && shell) {
        // One donor, no overwrites. Publish the keys last so a partial seed
        // cannot reference unpublished modules. Never touch driver-v1.
        std::stable_partition(names.begin(),names.end(),[](const auto& path) {
            return path.extension()!=".key";
        });
        size_t linked=0;
        for (const auto& name:names) {
            fs::create_hard_link(stage/name,target/name,ec);
            if (ec) break;
            ++linked;
        }
        std::error_code cleanup;
        if (ec) {
            while (linked) {
                const auto& name=names[--linked];
                if (fs::equivalent(stage/name,target/name,cleanup)) fs::remove(target/name,cleanup);
            }
        } else {
            std::fprintf(stderr,"GOW116 seed shell keys=%zu profile=%d\n",most,int(has_profile));
        }
        fs::remove_all(stage,cleanup);
    } else if (!ec) {
        fs::rename(stage,target,ec);
    }
    if (ec) {
        std::fprintf(stderr,"GOW111 seed publish failed error=%d\n",ec.value());
        fs::remove_all(stage,ec);
        return 0;
    }
    return most;
}
}
