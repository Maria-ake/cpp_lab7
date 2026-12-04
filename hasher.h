#pragma once

#include <cstddef>
#include <functional>
#include <iomanip>
#include <iterator>
#include <sstream>
#include <string>

#include <boost/algorithm/hex.hpp>
#include <boost/crc.hpp>
#include <boost/uuid/detail/md5.hpp>

namespace hasher
{
    using hash_function = std::function<std::string(const char*, std::size_t)>;

    inline std::string md5hash(const char* data, std::size_t size)
    {
        boost::uuids::detail::md5 hash;
        hash.process_bytes(data, size);

        boost::uuids::detail::md5::digest_type digest;
        hash.get_digest(digest);

        const auto* char_digest = reinterpret_cast<const char*>(&digest);
        std::string result;
        boost::algorithm::hex_lower(char_digest, char_digest + sizeof(digest), std::back_inserter(result));
        return result;
    }

    inline std::string crc32hash(const char* data, std::size_t size)
    {
        boost::crc_32_type crc;
        crc.process_bytes(data, size);

        std::ostringstream oss;
        oss << std::hex << std::setw(8) << std::setfill('0') << crc.checksum();
        return oss.str();
    }
}