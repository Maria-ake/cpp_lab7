#pragma once

#include <cstdint>
#include <filesystem>
#include <memory>
#include <regex>
#include <string>

#include "hasher.h"
#include "lazy_file.h"
#include "pool_allocator.h"
#include "seq.h"

namespace fs = std::filesystem;

struct Config
{
    MyVector<std::string> include_dirs;
    MyVector<std::string> exclude_dirs;
    MyVector<std::string> masks;
    std::size_t max_depth = 0;
    std::uintmax_t min_size = 2;
    std::size_t block_size = 512;
    std::string hash_algo = "md5";
};

class FileDuplicateFinder
{
public:
    explicit FileDuplicateFinder(std::unique_ptr<Config> cfg);
    void start();

private:
    using Reader = FileReader<PoolAllocator<char>>;

    static std::regex mask_to_regex(const std::string& mask);
    static bool are_files_byte_equal(const fs::path& a, const fs::path& b, std::size_t block_size);
    bool matches_masks(const std::string& filename) const;

    void scan_directory(
        const fs::path& root,
        MyUnorderedSet<std::string>& seen_files,
        MyUnorderedMap<std::uintmax_t, MyVector<Reader>>& size_groups);

    MyVector<MyVector<fs::path>> find_duplicates_in_group(
        MyVector<Reader>& files);

    std::unique_ptr<Config> cfg_;
    hasher::hash_function hasher_;
    MyVector<std::regex> masks_;
    MyUnorderedSet<std::string> excluded_canonical_;
};