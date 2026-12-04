#pragma once

#include <algorithm>
#include <filesystem>
#include <fstream>
#include <memory>
#include <string>

#include "hasher.h"
#include "pool_allocator.h"
#include "seq.h"

namespace fs = std::filesystem;

template <typename Allocator = PoolAllocator<char>>
class FileReader
{
public:
    using CharAlloc = typename std::allocator_traits<Allocator>::template rebind_alloc<char>;
    using StringAlloc = typename std::allocator_traits<Allocator>::template rebind_alloc<std::string>;
    using CharVector = Seq<char, CharAlloc>;
    using StringVector = Seq<std::string, StringAlloc>;

    FileReader(fs::path path, std::uintmax_t size, std::size_t block_size, hasher::hash_function hasher)
        : path_(std::move(path)),
          file_size_(size),
          block_size_(block_size),
          hasher_(std::move(hasher))
    {
        total_blocks_ = (file_size_ + block_size_ - 1) / block_size_;
    }

    FileReader(const FileReader&) = delete;
    FileReader& operator=(const FileReader&) = delete;
    FileReader(FileReader&&) = default;
    FileReader& operator=(FileReader&&) = default;

    const fs::path& path() const noexcept
    {
        return path_;
    }

    std::size_t total_blocks() const noexcept
    {
        return total_blocks_;
    }

    const std::string& get_block_hash(std::size_t block_index)
    {
        if (block_index < cached_hashes_.size())
        {
            return cached_hashes_[block_index];
        }

        if (!stream_.is_open())
        {
            stream_.open(path_, std::ios::binary);
        }

        CharVector buffer(block_size_, '\0');
        while (cached_hashes_.size() <= block_index)
        {
            std::fill(buffer.begin(), buffer.end(), '\0');
            stream_.read(buffer.data(), static_cast<std::streamsize>(block_size_));
            cached_hashes_.push_back(hasher_(buffer.data(), block_size_));
        }

        if (cached_hashes_.size() == total_blocks_)
        {
            stream_.close();
        }

        return cached_hashes_[block_index];
    }

private:
    fs::path path_;
    std::uintmax_t file_size_;
    std::size_t block_size_;
    std::size_t total_blocks_;
    hasher::hash_function hasher_;
    std::ifstream stream_;
    StringVector cached_hashes_;
};