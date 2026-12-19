#pragma once

// Big-endian numbers, as QuickTime stores them, and boxes ("atoms") built in
// memory: a size, a four-character type, then the contents.

#include <cstddef>
#include <cstdint>
#include <filesystem>
#include <string>
#include <string_view>
#include <vector>

namespace systems::leal::campello_video::quicktime {

class Bytes {
public:
    std::vector<std::uint8_t> data;

    void u8(std::uint32_t v) { data.push_back(static_cast<std::uint8_t>(v & 0xFFu)); }
    void u16(std::uint32_t v) {
        u8(v >> 8);
        u8(v);
    }
    void u32(std::uint32_t v) {
        u16(v >> 16);
        u16(v & 0xFFFFu);
    }
    void u64(std::uint64_t v) {
        u32(static_cast<std::uint32_t>(v >> 32));
        u32(static_cast<std::uint32_t>(v & 0xFFFFFFFFu));
    }
    void fourCC(std::string_view code) {
        for (const char c : code) u8(static_cast<std::uint8_t>(c));
    }
    void zeros(std::size_t n) { data.insert(data.end(), n, std::uint8_t{0}); }
    /// A Pascal string: a length byte, then the characters; padded with
    /// zeros to `field` bytes when `field` is not 0.
    void pascal(std::string_view text, std::size_t field = 0) {
        const std::size_t length = field > 0 && text.size() > field - 1 ? field - 1 : text.size();
        u8(static_cast<std::uint32_t>(length));
        for (std::size_t i = 0; i < length; ++i) u8(static_cast<std::uint8_t>(text[i]));
        if (field > length + 1) zeros(field - length - 1);
    }
    void append(const Bytes& other) { data.insert(data.end(), other.data.begin(), other.data.end()); }

    /// Starts a box of `type`; end() with what this returns writes its size.
    [[nodiscard]] std::size_t begin(std::string_view type) {
        const std::size_t at = data.size();
        u32(0);
        fourCC(type);
        return at;
    }
    void end(std::size_t at) { patch32(at, static_cast<std::uint32_t>(data.size() - at)); }

    void patch32(std::size_t at, std::uint32_t v) {
        data[at] = static_cast<std::uint8_t>(v >> 24);
        data[at + 1] = static_cast<std::uint8_t>((v >> 16) & 0xFFu);
        data[at + 2] = static_cast<std::uint8_t>((v >> 8) & 0xFFu);
        data[at + 3] = static_cast<std::uint8_t>(v & 0xFFu);
    }
};

[[nodiscard]] inline std::uint16_t be16(const std::uint8_t* p) noexcept {
    return static_cast<std::uint16_t>((std::uint32_t{p[0]} << 8) | p[1]);
}
[[nodiscard]] inline std::uint32_t be32(const std::uint8_t* p) noexcept {
    return (std::uint32_t{p[0]} << 24) | (std::uint32_t{p[1]} << 16) | (std::uint32_t{p[2]} << 8) | p[3];
}
[[nodiscard]] inline std::uint64_t be64(const std::uint8_t* p) noexcept {
    return (std::uint64_t{be32(p)} << 32) | be32(p + 4);
}
[[nodiscard]] inline std::string fourCCAt(const std::uint8_t* p) {
    return {static_cast<char>(p[0]), static_cast<char>(p[1]), static_cast<char>(p[2]), static_cast<char>(p[3])};
}

/// A UTF-8 path, whatever the platform's own encoding.
[[nodiscard]] inline std::filesystem::path pathOf(const std::string& utf8) {
    return {std::u8string(reinterpret_cast<const char8_t*>(utf8.data()), utf8.size())};
}

} // namespace systems::leal::campello_video::quicktime
