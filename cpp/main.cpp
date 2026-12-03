#define WIN32_LEAN_AND_MEAN
#include <winsock2.h>
#include <ws2tcpip.h>
#include <windows.h>

#include "protocol.h"

#include <array>
#include <atomic>
#include <chrono>
#include <csignal>
#include <cstdint>
#include <cstring>
#include <iostream>
#include <mutex>
#include <new>
#include <optional>
#include <stdexcept>
#include <string>
#include <thread>
#include <vector>

namespace {

using socket_clipboard::FrameHeader;
using socket_clipboard::header_size;
using socket_clipboard::max_payload_size;

std::atomic<bool> running{true};
std::mutex incoming_mutex;
std::optional<std::string> incoming_text;

void stop(int) {
    running = false;
}

std::wstring utf8_to_wide(const std::string& text) {
    if (text.empty())
        return {};
    const int size = MultiByteToWideChar(CP_UTF8, MB_ERR_INVALID_CHARS, text.data(),
                                         static_cast<int>(text.size()), nullptr, 0);
    if (!size)
        throw std::runtime_error("Clipboard text is not valid UTF-8");
    std::wstring result(size, L'\0');
    MultiByteToWideChar(CP_UTF8, MB_ERR_INVALID_CHARS, text.data(),
                        static_cast<int>(text.size()), result.data(), size);
    return result;
}

std::string wide_to_utf8(const std::wstring& text) {
    if (text.empty())
        return {};
    const int size = WideCharToMultiByte(CP_UTF8, WC_ERR_INVALID_CHARS, text.data(),
                                         static_cast<int>(text.size()), nullptr, 0, nullptr, nullptr);
    if (!size)
        throw std::runtime_error("Clipboard contains invalid Unicode text");
    std::string result(size, '\0');
    WideCharToMultiByte(CP_UTF8, WC_ERR_INVALID_CHARS, text.data(),
                        static_cast<int>(text.size()), result.data(), size, nullptr, nullptr);
    return result;
}

std::optional<std::string> read_clipboard() {
    if (!OpenClipboard(nullptr))
        return std::nullopt;
    struct CloseClipboardGuard {
        ~CloseClipboardGuard() { CloseClipboard(); }
    } close_guard;

    if (!IsClipboardFormatAvailable(CF_UNICODETEXT))
        return std::nullopt;
    HANDLE data = GetClipboardData(CF_UNICODETEXT);
    if (!data)
        return std::nullopt;
    const auto* text = static_cast<const wchar_t*>(GlobalLock(data));
    if (!text)
        return std::nullopt;
    std::wstring value;
    try {
        value = text;
    } catch (...) {
        GlobalUnlock(data);
        throw;
    }
    GlobalUnlock(data);
    return wide_to_utf8(value);
}

void write_clipboard(const std::string& text) {
    const auto wide = utf8_to_wide(text);
    const SIZE_T bytes = (wide.size() + 1) * sizeof(wchar_t);
    HGLOBAL memory = GlobalAlloc(GMEM_MOVEABLE, bytes);
    if (!memory)
        throw std::bad_alloc();
    void* destination = GlobalLock(memory);
    if (!destination) {
        GlobalFree(memory);
        throw std::runtime_error("Unable to allocate clipboard text");
    }
    std::memcpy(destination, wide.c_str(), bytes);
    GlobalUnlock(memory);
    if (!OpenClipboard(nullptr)) {
        GlobalFree(memory);
        throw std::runtime_error("Unable to open the clipboard");
    }
    struct CloseClipboardGuard {
        ~CloseClipboardGuard() { CloseClipboard(); }
    } close_guard;
    if (!EmptyClipboard()) {
        GlobalFree(memory);
        throw std::runtime_error("Unable to clear the clipboard");
    }
    if (!SetClipboardData(CF_UNICODETEXT, memory)) {
        GlobalFree(memory);
        throw std::runtime_error("Unable to set clipboard text");
    }
}

bool read_exact(SOCKET socket, char* buffer, std::size_t size) {
    while (size) {
        const int received = recv(socket, buffer, static_cast<int>(size), 0);
        if (received <= 0)
            return false;
        buffer += received;
        size -= static_cast<std::size_t>(received);
    }
    return true;
}

bool send_exact(SOCKET socket, const char* buffer, std::size_t size) {
    while (size) {
        const int sent = send(socket, buffer, static_cast<int>(size), 0);
        if (sent <= 0)
            return false;
        buffer += sent;
        size -= static_cast<std::size_t>(sent);
    }
    return true;
}

void receive_one(SOCKET client) {
    std::array<std::uint8_t, header_size> header_bytes{};
    if (!read_exact(client, reinterpret_cast<char*>(header_bytes.data()), header_bytes.size()))
        return;
    const FrameHeader header = socket_clipboard::decode_header(header_bytes);
    std::vector<std::uint8_t> payload(header.payload_size);
    if (!payload.empty() &&
        !read_exact(client, reinterpret_cast<char*>(payload.data()), payload.size()))
        return;
    auto text = socket_clipboard::decode_text(payload);
    std::lock_guard<std::mutex> lock(incoming_mutex);
    incoming_text = std::move(text);
}

void listen_for_clients(std::uint16_t port) {
    SOCKET listener = socket(AF_INET, SOCK_STREAM, IPPROTO_TCP);
    if (listener == INVALID_SOCKET)
        throw std::runtime_error("Unable to create the TCP listener");

    sockaddr_in address{};
    address.sin_family = AF_INET;
    address.sin_addr.s_addr = htonl(INADDR_ANY);
    address.sin_port = htons(port);
    if (bind(listener, reinterpret_cast<sockaddr*>(&address), sizeof(address)) == SOCKET_ERROR ||
        listen(listener, SOMAXCONN) == SOCKET_ERROR) {
        closesocket(listener);
        throw std::runtime_error("Unable to listen on the requested port");
    }

    while (running) {
        fd_set read_set;
        FD_ZERO(&read_set);
        FD_SET(listener, &read_set);
        timeval timeout{0, 250000};
        const int ready = select(0, &read_set, nullptr, nullptr, &timeout);
        if (ready <= 0)
            continue;
        SOCKET client = accept(listener, nullptr, nullptr);
        if (client == INVALID_SOCKET)
            continue;
        DWORD timeout = 3000;
        setsockopt(client, SOL_SOCKET, SO_RCVTIMEO,
                   reinterpret_cast<const char*>(&timeout), sizeof(timeout));
        try {
            receive_one(client);
        } catch (const std::exception& error) {
            std::cerr << "Ignored invalid clipboard packet: " << error.what() << '\n';
        }
        closesocket(client);
    }
    closesocket(listener);
}

SOCKET connect_to(const std::string& host, std::uint16_t port) {
    addrinfo hints{};
    hints.ai_family = AF_UNSPEC;
    hints.ai_socktype = SOCK_STREAM;
    hints.ai_protocol = IPPROTO_TCP;
    const auto port_text = std::to_string(port);
    addrinfo* addresses = nullptr;
    if (getaddrinfo(host.c_str(), port_text.c_str(), &hints, &addresses) != 0)
        return INVALID_SOCKET;

    SOCKET result = INVALID_SOCKET;
    for (auto* address = addresses; address; address = address->ai_next) {
        SOCKET candidate = socket(address->ai_family, address->ai_socktype, address->ai_protocol);
        if (candidate == INVALID_SOCKET)
            continue;
        u_long nonblocking = 1;
        ioctlsocket(candidate, FIONBIO, &nonblocking);
        int status = connect(candidate, address->ai_addr, static_cast<int>(address->ai_addrlen));
        const int connect_error = WSAGetLastError();
        if (status == SOCKET_ERROR &&
            (connect_error == WSAEWOULDBLOCK || connect_error == WSAEINPROGRESS)) {
            fd_set write_set;
            FD_ZERO(&write_set);
            FD_SET(candidate, &write_set);
            timeval timeout{1, 0};
            if (select(0, nullptr, &write_set, nullptr, &timeout) > 0) {
                int error = 0;
                int length = sizeof(error);
                getsockopt(candidate, SOL_SOCKET, SO_ERROR, reinterpret_cast<char*>(&error), &length);
                if (!error)
                    status = 0;
            }
        }
        if (status == 0) {
            nonblocking = 0;
            ioctlsocket(candidate, FIONBIO, &nonblocking);
            result = candidate;
            break;
        }
        closesocket(candidate);
    }
    freeaddrinfo(addresses);
    return result;
}

void send_to_peers(const std::string& text, const std::vector<std::string>& peers,
                   std::uint16_t port) {
    const auto frame = socket_clipboard::encode_text(text);
    for (const auto& peer : peers) {
        SOCKET connection = connect_to(peer, port);
        if (connection == INVALID_SOCKET) {
            std::cerr << "Unable to connect to " << peer << '\n';
            continue;
        }
        if (!send_exact(connection, reinterpret_cast<const char*>(frame.data()), frame.size()))
            std::cerr << "Unable to send clipboard text to " << peer << '\n';
        shutdown(connection, SD_BOTH);
        closesocket(connection);
    }
}

std::uint16_t parse_port(const std::string& value) {
    std::size_t consumed = 0;
    const auto parsed = std::stoul(value, &consumed);
    if (consumed != value.size() || parsed == 0 || parsed > 65535)
        throw std::invalid_argument("Port must be between 1 and 65535");
    return static_cast<std::uint16_t>(parsed);
}

} // namespace

int main(int argc, char** argv) {
    try {
        std::uint16_t port = 5000;
        std::vector<std::string> peers;
        for (int i = 1; i < argc; ++i) {
            const std::string argument = argv[i];
            if (argument == "--port" && i + 1 < argc) {
                port = parse_port(argv[++i]);
            } else if (argument == "--peer" && i + 1 < argc) {
                peers.emplace_back(argv[++i]);
            } else {
                throw std::invalid_argument("Usage: SocketClipboard [--port PORT] [--peer HOST ...]");
            }
        }

        WSADATA winsock{};
        if (WSAStartup(MAKEWORD(2, 2), &winsock) != 0)
            throw std::runtime_error("Unable to initialize Winsock");
        std::signal(SIGINT, stop);
        std::signal(SIGTERM, stop);
        std::thread listener([port] {
            try {
                listen_for_clients(port);
            } catch (const std::exception& error) {
                std::cerr << "TCP listener stopped: " << error.what() << '\n';
                running = false;
            }
        });
        std::cout << "Socket-Clipboard is listening on port " << port
                  << ". Press Ctrl+C to stop.\n";

        std::optional<std::string> last_text;
        while (running) {
            std::optional<std::string> received;
            {
                std::lock_guard<std::mutex> lock(incoming_mutex);
                received.swap(incoming_text);
            }
            if (received) {
                try {
                    write_clipboard(*received);
                    last_text = std::move(received);
                } catch (const std::exception& error) {
                    std::cerr << "Unable to update clipboard: " << error.what() << '\n';
                }
            }

            try {
                const auto current = read_clipboard();
                if (current && (!last_text || *current != *last_text)) {
                    last_text = *current;
                    send_to_peers(*current, peers, port);
                }
            } catch (const std::exception& error) {
                std::cerr << "Clipboard synchronization failed: " << error.what() << '\n';
            }
            std::this_thread::sleep_for(std::chrono::milliseconds(250));
        }
        listener.join();
        WSACleanup();
        return 0;
    } catch (const std::exception& error) {
        std::cerr << error.what() << '\n';
        return 1;
    }
}
