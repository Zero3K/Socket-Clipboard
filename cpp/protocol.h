#pragma once

#include <array>
#include <cstdint>
#include <string>
#include <string_view>
#include <vector>

namespace socket_clipboard {

constexpr std::size_t header_size = 12;
constexpr std::uint32_t max_payload_size = 16 * 1024 * 1024;

struct FrameHeader {
    std::uint32_t payload_size;
};

std::vector<std::uint8_t> encode_text(std::string_view text);
FrameHeader decode_header(const std::array<std::uint8_t, header_size>& header);
std::string decode_text(const std::vector<std::uint8_t>& payload);
bool is_valid_utf8(std::string_view text);

} // namespace socket_clipboard
