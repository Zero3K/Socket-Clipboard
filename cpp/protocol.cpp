#include "protocol.h"

#include <stdexcept>

namespace socket_clipboard {
namespace {

constexpr std::array<std::uint8_t, 4> magic{{'S', 'C', 'L', 'P'}};
constexpr std::uint16_t protocol_version = 1;
constexpr std::uint16_t text_payload_type = 1;

void write_u16(std::vector<std::uint8_t>& buffer, std::size_t offset, std::uint16_t value) {
    buffer[offset] = static_cast<std::uint8_t>(value >> 8);
    buffer[offset + 1] = static_cast<std::uint8_t>(value);
}

void write_u32(std::vector<std::uint8_t>& buffer, std::size_t offset, std::uint32_t value) {
    buffer[offset] = static_cast<std::uint8_t>(value >> 24);
    buffer[offset + 1] = static_cast<std::uint8_t>(value >> 16);
    buffer[offset + 2] = static_cast<std::uint8_t>(value >> 8);
    buffer[offset + 3] = static_cast<std::uint8_t>(value);
}

std::uint16_t read_u16(const std::array<std::uint8_t, header_size>& buffer, std::size_t offset) {
    return static_cast<std::uint16_t>((buffer[offset] << 8) | buffer[offset + 1]);
}

std::uint32_t read_u32(const std::array<std::uint8_t, header_size>& buffer, std::size_t offset) {
    return (static_cast<std::uint32_t>(buffer[offset]) << 24) |
           (static_cast<std::uint32_t>(buffer[offset + 1]) << 16) |
           (static_cast<std::uint32_t>(buffer[offset + 2]) << 8) |
           static_cast<std::uint32_t>(buffer[offset + 3]);
}

} // namespace

std::vector<std::uint8_t> encode_text(std::string_view text) {
    if (text.size() > max_payload_size)
        throw std::length_error("Clipboard text exceeds the 16 MiB limit");
    if (text.find('\0') != std::string_view::npos)
        throw std::invalid_argument("Clipboard text cannot contain a null character");
    if (!is_valid_utf8(text))
        throw std::invalid_argument("Clipboard text is not valid UTF-8");

    std::vector<std::uint8_t> frame(header_size + text.size());
    for (std::size_t i = 0; i < magic.size(); ++i)
        frame[i] = magic[i];
    write_u16(frame, 4, protocol_version);
    write_u16(frame, 6, text_payload_type);
    write_u32(frame, 8, static_cast<std::uint32_t>(text.size()));
    for (std::size_t i = 0; i < text.size(); ++i)
        frame[header_size + i] = static_cast<std::uint8_t>(text[i]);
    return frame;
}

FrameHeader decode_header(const std::array<std::uint8_t, header_size>& header) {
    for (std::size_t i = 0; i < magic.size(); ++i) {
        if (header[i] != magic[i])
            throw std::runtime_error("Invalid clipboard packet signature");
    }
    if (read_u16(header, 4) != protocol_version)
        throw std::runtime_error("Unsupported clipboard protocol version");
    if (read_u16(header, 6) != text_payload_type)
        throw std::runtime_error("Unsupported clipboard packet type");

    const auto size = read_u32(header, 8);
    if (size > max_payload_size)
        throw std::runtime_error("Clipboard packet exceeds the 16 MiB limit");
    return {size};
}

std::string decode_text(const std::vector<std::uint8_t>& payload) {
    if (payload.size() > max_payload_size)
        throw std::runtime_error("Clipboard packet exceeds the 16 MiB limit");
    std::string text(payload.begin(), payload.end());
    if (text.find('\0') != std::string::npos)
        throw std::runtime_error("Clipboard packet contains a null character");
    if (!is_valid_utf8(text))
        throw std::runtime_error("Clipboard packet contains invalid UTF-8");
    return text;
}

bool is_valid_utf8(std::string_view text) {
    std::size_t i = 0;
    while (i < text.size()) {
        const auto first = static_cast<unsigned char>(text[i]);
        if (first <= 0x7f) {
            ++i;
            continue;
        }

        std::size_t count;
        std::uint32_t codepoint;
        if (first >= 0xc2 && first <= 0xdf) {
            count = 2;
            codepoint = first & 0x1f;
        } else if (first >= 0xe0 && first <= 0xef) {
            count = 3;
            codepoint = first & 0x0f;
        } else if (first >= 0xf0 && first <= 0xf4) {
            count = 4;
            codepoint = first & 0x07;
        } else {
            return false;
        }

        if (count > text.size() - i)
            return false;
        for (std::size_t j = 1; j < count; ++j) {
            const auto next = static_cast<unsigned char>(text[i + j]);
            if ((next & 0xc0) != 0x80)
                return false;
            codepoint = (codepoint << 6) | (next & 0x3f);
        }
        if ((count == 3 && codepoint < 0x800) ||
            (count == 4 && codepoint < 0x10000) ||
            (codepoint >= 0xd800 && codepoint <= 0xdfff) ||
            codepoint > 0x10ffff)
            return false;
        i += count;
    }
    return true;
}

} // namespace socket_clipboard
