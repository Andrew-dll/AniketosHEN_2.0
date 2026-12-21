#pragma once

#include <arpa/inet.h>
#include <netinet/in.h>
#include <sys/socket.h>
#include <sys/stat.h>
#include <sys/time.h>
#include <unistd.h>

#include <algorithm>
#include <atomic>
#include <cerrno>
#include <cstdint>
#include <fstream>
#include <iostream>
#include <limits>
#include <sstream>
#include <string>
#include <string_view>
#include <thread>

class SimpleHTTPServer {
private:
    static constexpr std::size_t kBufferSize = 8192;
    static constexpr long kAcceptTimeoutUs = 100000;

    int port;
    std::string root_dir;
    std::thread server_thread;
    std::atomic<bool> running;

    static bool parseNumber(std::string_view text, long &value) {
        if (text.empty())
            return false;
        long result = 0;
        for (const char c : text) {
            if (c < '0' || c > '9')
                return false;
            const long digit = c - '0';
            if (result > (std::numeric_limits<long>::max() - digit) / 10)
                return false;
            result = result * 10 + digit;
        }
        value = result;
        return true;
    }

    static bool equalsIgnoreCase(std::string_view a, std::string_view b) {
        if (a.size() != b.size())
            return false;
        for (std::size_t i = 0; i < a.size(); ++i) {
            char left = a[i];
            char right = b[i];
            if (left >= 'A' && left <= 'Z')
                left = static_cast<char>(left - 'A' + 'a');
            if (right >= 'A' && right <= 'Z')
                right = static_cast<char>(right - 'A' + 'a');
            if (left != right)
                return false;
        }
        return true;
    }

    static bool endsWithIgnoreCase(std::string_view text,
                                   std::string_view suffix) {
        return text.size() >= suffix.size() &&
               equalsIgnoreCase(text.substr(text.size() - suffix.size()),
                                suffix);
    }

    static std::string getMimeType(const std::string &path) {
        const std::string_view name(path);
        if (endsWithIgnoreCase(name, ".html"))
            return "text/html";
        if (endsWithIgnoreCase(name, ".css"))
            return "text/css";
        if (endsWithIgnoreCase(name, ".js"))
            return "application/javascript";
        if (endsWithIgnoreCase(name, ".png"))
            return "image/png";
        if (endsWithIgnoreCase(name, ".jpg") ||
            endsWithIgnoreCase(name, ".jpeg"))
            return "image/jpeg";
        if (endsWithIgnoreCase(name, ".mp4"))
            return "video/mp4";
        return "application/octet-stream";
    }

    static long getFileSize(const std::string &path) {
        struct stat info {};
        if (stat(path.c_str(), &info) != 0 || !S_ISREG(info.st_mode) ||
            info.st_size < 0)
            return -1;
        if (static_cast<unsigned long long>(info.st_size) >
            static_cast<unsigned long long>(
                std::numeric_limits<long>::max()))
            return -1;
        return static_cast<long>(info.st_size);
    }

    static bool parseRange(std::string_view range_header, long file_size,
                           long &start, long &end) {
        start = 0;
        end = 0;
        if (range_header.empty() || file_size <= 0)
            return false;
        constexpr std::string_view kUnit = "bytes=";
        if (range_header.size() < kUnit.size() ||
            !equalsIgnoreCase(range_header.substr(0, kUnit.size()), kUnit))
            return false;
        range_header.remove_prefix(kUnit.size());
        end = file_size - 1;
        const std::size_t dash = range_header.find('-');
        if (dash == std::string_view::npos)
            return false;
        const std::string_view first = range_header.substr(0, dash);
        const std::string_view last = range_header.substr(dash + 1);
        long first_value = 0;
        long last_value = 0;
        if (first.empty()) {
            if (!parseNumber(last, last_value) || last_value == 0)
                return false;
            start = last_value >= file_size ? 0 : file_size - last_value;
            end = file_size - 1;
            return true;
        }
        if (!parseNumber(first, first_value))
            return false;
        if (!last.empty()) {
            if (!parseNumber(last, last_value))
                return false;
            end = std::min(last_value, file_size - 1);
        }
        start = first_value;
        return start < file_size && start <= end;
    }

    static bool sendAll(int client_socket, const char *data,
                        std::size_t size) {
        std::size_t sent = 0;
        while (sent < size) {
#ifdef MSG_NOSIGNAL
            const ssize_t written =
                send(client_socket, data + sent, size - sent, MSG_NOSIGNAL);
#else
            const ssize_t written =
                send(client_socket, data + sent, size - sent, 0);
#endif
            if (written < 0) {
                if (errno == EINTR)
                    continue;
                return false;
            }
            if (written == 0)
                return false;
            sent += static_cast<std::size_t>(written);
        }
        return true;
    }

    static void sendError(int client_socket, std::string_view status,
                          std::string_view body) {
        std::string response = "HTTP/1.1 ";
        response += status;
        response += "\r\nContent-Length: ";
        response += std::to_string(body.size());
        response += "\r\nConnection: close\r\n\r\n";
        response += body;
        sendAll(client_socket, response.data(), response.size());
    }

    static bool safeRequestPath(std::string_view path) {
        if (path.empty() || path.front() != '/' ||
            path.find('\0') != std::string_view::npos)
            return false;
        std::size_t at = 0;
        while (at < path.size()) {
            const std::size_t slash = path.find('/', at);
            const std::size_t end =
                slash == std::string_view::npos ? path.size() : slash;
            if (path.substr(at, end - at) == "..")
                return false;
            if (slash == std::string_view::npos)
                break;
            at = slash + 1;
        }
        return true;
    }

    void sendResponse(int client_socket, const std::string &file_path,
                      const std::string &range_header) {
        const long file_size = getFileSize(file_path);
        if (file_size < 0) {
            sendError(client_socket, "404 Not Found", "Not Found");
            return;
        }
        std::ifstream file(file_path, std::ios::binary);
        if (!file) {
            sendError(client_socket, "404 Not Found", "Not Found");
            return;
        }
        long start = 0;
        long end = file_size - 1;
        const bool partial =
            !range_header.empty() &&
            parseRange(range_header, file_size, start, end);
        const long content_length =
            partial ? end - start + 1 : file_size;
        std::string header;
        if (partial) {
            header = "HTTP/1.1 206 Partial Content\r\n";
            header += "Content-Range: bytes " + std::to_string(start) + "-" +
                      std::to_string(end) + "/" +
                      std::to_string(file_size) + "\r\n";
        } else {
            header = "HTTP/1.1 200 OK\r\n";
        }
        header += "Content-Type: " + getMimeType(file_path) + "\r\n";
        header += "Content-Length: " + std::to_string(content_length) +
                  "\r\n";
        header += "Accept-Ranges: bytes\r\nConnection: close\r\n\r\n";
        if (!sendAll(client_socket, header.data(), header.size()) ||
            content_length <= 0)
            return;
        file.seekg(start);
        if (!file)
            return;
        char buffer[kBufferSize];
        long remaining = content_length;
        while (remaining > 0 && file) {
            const long chunk =
                std::min(remaining, static_cast<long>(sizeof(buffer)));
            file.read(buffer, chunk);
            const long bytes_read = static_cast<long>(file.gcount());
            if (bytes_read <= 0 ||
                !sendAll(client_socket, buffer,
                         static_cast<std::size_t>(bytes_read)))
                break;
            remaining -= bytes_read;
        }
    }

    void handleRequest(int client_socket) {
        char buffer[4096] = {};
        std::size_t used = 0;
        while (used < sizeof(buffer) - 1) {
            const ssize_t received =
                recv(client_socket, buffer + used,
                     sizeof(buffer) - 1 - used, 0);
            if (received < 0) {
                if (errno == EINTR)
                    continue;
                break;
            }
            if (received == 0)
                break;
            used += static_cast<std::size_t>(received);
            if (std::string_view(buffer, used).find("\r\n\r\n") !=
                std::string_view::npos)
                break;
        }
        if (used == 0)
            return;
        const std::string request(buffer, used);
        const std::size_t request_line_end = request.find("\r\n");
        std::istringstream request_line(
            request.substr(0, request_line_end));
        std::string method;
        std::string path;
        request_line >> method >> path;
        if (method != "GET") {
            sendError(client_socket, "405 Method Not Allowed",
                      "Method Not Allowed");
            return;
        }
        std::string range_header;
        std::size_t at = request_line_end == std::string::npos
                             ? request.size()
                             : request_line_end + 2;
        while (at < request.size()) {
            const std::size_t end = request.find("\r\n", at);
            const std::size_t length =
                (end == std::string::npos ? request.size() : end) - at;
            const std::string_view line(request.data() + at, length);
            const std::size_t colon = line.find(':');
            if (colon != std::string_view::npos) {
                const std::string_view name = line.substr(0, colon);
                std::string_view value = line.substr(colon + 1);
                while (!value.empty() &&
                       (value.front() == ' ' || value.front() == '\t'))
                    value.remove_prefix(1);
                while (!value.empty() &&
                       (value.back() == ' ' || value.back() == '\t'))
                    value.remove_suffix(1);
                if (equalsIgnoreCase(name, "Range"))
                    range_header = std::string(value);
            }
            if (end == std::string::npos)
                break;
            at = end + 2;
        }
        const std::size_t query = path.find('?');
        if (query != std::string::npos)
            path.resize(query);
        if (!safeRequestPath(path)) {
            sendError(client_socket, "404 Not Found", "Not Found");
            return;
        }
        if (path == "/")
            path = "/index.html";
        sendResponse(client_socket, root_dir + path, range_header);
    }

    void serverLoop() {
        const int server_socket = socket(AF_INET, SOCK_STREAM, 0);
        if (server_socket < 0) {
            std::cerr << "Failed to create socket\n";
            running.store(false);
            return;
        }
        const int opt = 1;
        setsockopt(server_socket, SOL_SOCKET, SO_REUSEADDR, &opt,
                   sizeof(opt));
        timeval timeout{};
        timeout.tv_usec = kAcceptTimeoutUs;
        setsockopt(server_socket, SOL_SOCKET, SO_RCVTIMEO, &timeout,
                   sizeof(timeout));
        sockaddr_in server_addr{};
        server_addr.sin_family = AF_INET;
        server_addr.sin_addr.s_addr = INADDR_ANY;
        server_addr.sin_port = htons(static_cast<std::uint16_t>(port));
        if (bind(server_socket, reinterpret_cast<sockaddr *>(&server_addr),
                 static_cast<socklen_t>(sizeof(server_addr))) < 0) {
            std::cerr << "Failed to bind socket\n";
            close(server_socket);
            running.store(false);
            return;
        }
        if (listen(server_socket, 10) < 0) {
            std::cerr << "Failed to listen\n";
            close(server_socket);
            running.store(false);
            return;
        }
        while (running.load()) {
            sockaddr_in client_addr{};
            socklen_t client_len = sizeof(client_addr);
            const int client_socket =
                accept(server_socket,
                       reinterpret_cast<sockaddr *>(&client_addr),
                       &client_len);
            if (client_socket >= 0) {
#ifdef SO_NOSIGPIPE
                const int nosigpipe = 1;
                setsockopt(client_socket, SOL_SOCKET, SO_NOSIGPIPE,
                           &nosigpipe, sizeof(nosigpipe));
#endif
                setsockopt(client_socket, SOL_SOCKET, SO_RCVTIMEO, &timeout,
                           sizeof(timeout));
                handleRequest(client_socket);
                close(client_socket);
            }
        }
        close(server_socket);
    }

public:
    SimpleHTTPServer(int p, const std::string &root)
        : port(p), root_dir(root), running(false) {
    }

    ~SimpleHTTPServer() {
        stop();
    }

    void start() {
        if (running.exchange(true))
            return;
        if (server_thread.joinable())
            server_thread.join();
        try {
            server_thread = std::thread(&SimpleHTTPServer::serverLoop, this);
        } catch (...) {
            running.store(false);
            throw;
        }
    }

    void stop() {
        const bool was_running = running.exchange(false);
        if (server_thread.joinable())
            server_thread.join();
        if (was_running)
            std::cout << "Server stopped.\n";
    }

    bool isRunning() const {
        return running.load();
    }

    std::string getURL() {
        return "http://127.0.0.1:" + std::to_string(port);
    }
};
