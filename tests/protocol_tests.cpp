#include "protocol.h"

#include <algorithm>
#include <array>
#include <cstdlib>
#include <iostream>
#include <stdexcept>
#include <string>
#include <vector>

namespace {

void check(bool condition, const char* message) {
    if (!condition)
        throw std::runtime_error(message);
}

template <typename Callback>
void expect_failure(Callback callback, const char* message) {
    try {
        callback();
    } catch (const std::exception&) {
        return;
    }
    throw std::runtime_error(message);
}

} // namespace

int main() {
    using namespace socket_clipboard;
    try {
        const std::string text = "Clipboard text \xE2\x9C\x93";
        const auto encoded = encode_text(text);
        check(encoded.size() == header_size + text.size(), "frame size");

        std::array<std::uint8_t, header_size> header{};
        std::copy_n(encoded.begin(), header_size, header.begin());
        const auto decoded_header = decode_header(header);
        check(decoded_header.payload_size == text.size(), "header payload length");

        std::vector<std::uint8_t> payload(encoded.begin() + header_size, encoded.end());
        check(decode_text(payload) == text, "UTF-8 round trip");
        check(is_valid_utf8(""), "empty UTF-8");
        check(!is_valid_utf8("\xC0\xAF"), "overlong UTF-8 rejection");

        auto invalid_header = header;
        invalid_header[0] = 'X';
        expect_failure([&] { decode_header(invalid_header); }, "invalid signature accepted");
        invalid_header = header;
        invalid_header[5] = 2;
        expect_failure([&] { decode_header(invalid_header); }, "unsupported version accepted");
        invalid_header = header;
        invalid_header[11] = static_cast<std::uint8_t>(max_payload_size + 1);
        invalid_header[8] = 1;
        expect_failure([&] { decode_header(invalid_header); }, "oversized payload accepted");

        expect_failure([&] { encode_text(std::string(max_payload_size + 1, 'x')); },
                       "oversized outgoing payload accepted");
        expect_failure([&] { decode_text({0xff}); }, "invalid UTF-8 payload accepted");
        expect_failure([&] { encode_text(std::string("a\0b", 3)); },
                       "embedded null character accepted");
        std::cout << "Protocol tests passed\n";
        return EXIT_SUCCESS;
    } catch (const std::exception& error) {
        std::cerr << error.what() << '\n';
        return EXIT_FAILURE;
    }
}
