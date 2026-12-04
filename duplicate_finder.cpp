#include "duplicate_finder.h"

#include <cstring>
#include <fstream>
#include <iostream>
#include <stdexcept>
#include <system_error>
#include <utility>

FileDuplicateFinder::FileDuplicateFinder(std::unique_ptr<Config> cfg)
    : cfg_(std::move(cfg))
{
    if (!cfg_)
    {
        throw std::invalid_argument("Config pointer must not be null");
    }

    if (cfg_->hash_algo == "md5")
    {
        hasher_ = hasher::md5hash;
    }
    else if (cfg_->hash_algo == "crc32")
    {
        hasher_ = hasher::crc32hash;
    }
    else
    {
        throw std::invalid_argument("Unsupported hash algorithm: " + cfg_->hash_algo);
    }

    masks_.reserve(cfg_->masks.size());
    for (const auto& mask : cfg_->masks)
    {
        masks_.push_back(mask_to_regex(mask));
    }

    for (const auto& ex : cfg_->exclude_dirs)
    {
        std::error_code ec;
        fs::path canon = fs::canonical(ex, ec);
        if (!ec)
        {
            excluded_canonical_.insert(canon.string());
        }
    }
}

std::regex FileDuplicateFinder::mask_to_regex(const std::string& mask)
{
    std::string pattern;
    pattern.reserve(mask.size() * 2 + 2);
    pattern.push_back('^');

    for (char ch : mask)
    {
        switch (ch)
        {
            case '*':
                pattern += ".*";
                break;
            case '?':
                pattern.push_back('.');
                break;
            case '.':
            case '+':
            case '(':
            case ')':
            case '[':
            case ']':
            case '{':
            case '}':
            case '^':
            case '$':
            case '|':
            case '\\':
                pattern.push_back('\\');
                pattern.push_back(ch);
                break;
            default:
                pattern.push_back(ch);
                break;
        }
    }

    pattern.push_back('$');
    return std::regex(pattern, std::regex::icase);
}

bool FileDuplicateFinder::matches_masks(const std::string& filename) const
{
    if (masks_.empty())
    {
        return true;
    }

    for (const auto& re : masks_)
    {
        if (std::regex_match(filename, re))
        {
            return true;
        }
    }

    return false;
}

bool FileDuplicateFinder::are_files_byte_equal(
    const fs::path& a,
    const fs::path& b,
    std::size_t block_size)
{
    std::ifstream fa(a, std::ios::binary);
    std::ifstream fb(b, std::ios::binary);
    if (!fa.is_open() || !fb.is_open())
    {
        return false;
    }

    MyVector<char> buf_a(block_size, '\0');
    MyVector<char> buf_b(block_size, '\0');

    while (fa && fb)
    {
        fa.read(buf_a.data(), static_cast<std::streamsize>(block_size));
        fb.read(buf_b.data(), static_cast<std::streamsize>(block_size));

        std::streamsize count_a = fa.gcount();
        std::streamsize count_b = fb.gcount();
        if (count_a != count_b)
        {
            return false;
        }
        if (count_a > 0 && std::memcmp(buf_a.data(), buf_b.data(), static_cast<std::size_t>(count_a)) != 0)
        {
            return false;
        }
    }

    return fa.eof() && fb.eof();
}

void FileDuplicateFinder::scan_directory(
    const fs::path& root,
    MyUnorderedSet<std::string>& seen_files,
    MyUnorderedMap<std::uintmax_t, MyVector<Reader>>& size_groups)
{
    std::error_code ec;
    fs::path canon_root = fs::canonical(root, ec);
    if (ec || !fs::is_directory(canon_root, ec))
    {
        return;
    }

    if (excluded_canonical_.find(canon_root.string()) != excluded_canonical_.end())
    {
        return;
    }

    fs::recursive_directory_iterator it(
        canon_root,
        fs::directory_options::skip_permission_denied,
        ec);
    const fs::recursive_directory_iterator end;

    for (; it != end; it.increment(ec))
    {
        if (ec)
        {
            ec.clear();
            continue;
        }

        const fs::directory_entry& entry = *it;

        if (entry.is_directory(ec))
        {
            if (ec)
            {
                ec.clear();
                continue;
            }

            fs::path canon_dir = fs::canonical(entry.path(), ec);
            if (!ec)
            {
                if (excluded_canonical_.find(canon_dir.string()) != excluded_canonical_.end() ||
                    static_cast<std::size_t>(it.depth()) >= cfg_->max_depth)
                {
                    it.disable_recursion_pending();
                }
            }
            ec.clear();
            continue;
        }

        if (!entry.is_regular_file(ec) || ec)
        {
            ec.clear();
            continue;
        }

        std::uintmax_t fsize = entry.file_size(ec);
        if (ec || fsize < cfg_->min_size)
        {
            ec.clear();
            continue;
        }

        std::string filename = entry.path().filename().string();
        if (!matches_masks(filename))
        {
            continue;
        }

        fs::path canon_file = fs::canonical(entry.path(), ec);
        if (ec)
        {
            ec.clear();
            continue;
        }

        std::string canon_str = canon_file.string();
        if (!seen_files.insert(canon_str).second)
        {
            continue;
        }

        size_groups[fsize].emplace_back(canon_file, fsize, cfg_->block_size, hasher_);
    }
}

MyVector<MyVector<fs::path>> FileDuplicateFinder::find_duplicates_in_group(
    MyVector<Reader>& files)
{
    MyVector<MyVector<fs::path>> result;
    if (files.size() < 2)
    {
        return result;
    }

    const std::size_t total_blocks = files[0].total_blocks();

    MyVector<MyVector<std::size_t>> buckets;
    MyVector<std::size_t> initial_bucket;
    initial_bucket.reserve(files.size());
    for (std::size_t i = 0; i < files.size(); ++i)
    {
        initial_bucket.push_back(i);
    }
    buckets.push_back(std::move(initial_bucket));

    for (std::size_t block_idx = 0; block_idx < total_blocks && !buckets.empty(); ++block_idx)
    {
        MyVector<MyVector<std::size_t>> next_buckets;

        for (const auto& bucket : buckets)
        {
            MyUnorderedMap<std::string, MyVector<std::size_t>> sub_buckets;
            for (std::size_t file_idx : bucket)
            {
                const std::string& h = files[file_idx].get_block_hash(block_idx);
                sub_buckets[h].push_back(file_idx);
            }

            for (auto& [hash, indices] : sub_buckets)
            {
                if (indices.size() >= 2)
                {
                    next_buckets.push_back(std::move(indices));
                }
            }
        }

        buckets = std::move(next_buckets);
    }

    for (const auto& bucket : buckets)
    {
        MyVector<MyVector<fs::path>> verified_groups;

        for (std::size_t file_idx : bucket)
        {
            const fs::path& candidate_path = files[file_idx].path();
            bool matched = false;

            for (auto& group : verified_groups)
            {
                if (are_files_byte_equal(group[0], candidate_path, cfg_->block_size))
                {
                    group.push_back(candidate_path);
                    matched = true;
                    break;
                }
            }

            if (!matched)
            {
                MyVector<fs::path> new_group;
                new_group.push_back(candidate_path);
                verified_groups.push_back(std::move(new_group));
            }
        }

        for (auto& group : verified_groups)
        {
            if (group.size() >= 2)
            {
                result.push_back(std::move(group));
            }
        }
    }

    return result;
}

void FileDuplicateFinder::start()
{
    MyUnorderedSet<std::string> seen_files;
    MyUnorderedMap<std::uintmax_t, MyVector<Reader>> size_groups;

    for (const auto& dir : cfg_->include_dirs)
    {
        scan_directory(dir, seen_files, size_groups);
    }

    bool first_group_printed = false;

    for (auto& [size, files] : size_groups)
    {
        if (files.size() < 2)
        {
            continue;
        }

        auto groups = find_duplicates_in_group(files);
        for (const auto& group : groups)
        {
            if (group.size() < 2)
            {
                continue;
            }

            if (first_group_printed)
            {
                std::cout << '\n';
            }
            first_group_printed = true;

            for (const auto& path : group)
            {
                std::cout << path.string() << '\n';
            }
        }
    }
}