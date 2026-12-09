// HttpClient.cpp
// 简单的 HTTP 客户端实现

#include "HttpClient.h"
#include "Base/Log.h"
#include <sys/socket.h>
#include <netinet/in.h>
#include <netdb.h>
#include <sys/time.h>
#include <unistd.h>
#include <fcntl.h>
#include <cstring>
#include <sstream>

namespace NiuMa {

HttpClient::HttpClient() {}

HttpClient::~HttpClient() {}

bool HttpClient::post(const std::string& host, int port, const std::string& path,
                      const std::string& body, std::string& response, int timeoutSec) {
    // 解析主机名
    struct hostent* server = gethostbyname(host.c_str());
    if (server == nullptr) {
        LOG_ERROR("HttpClient: gethostbyname failed: " + host);
        return false;
    }

    int sock = socket(AF_INET, SOCK_STREAM, 0);
    if (sock < 0) {
        LOG_ERROR("HttpClient: create socket failed");
        return false;
    }

    struct sockaddr_in addr;
    memset(&addr, 0, sizeof(addr));
    addr.sin_family = AF_INET;
    memcpy(&addr.sin_addr.s_addr, server->h_addr, server->h_length);
    addr.sin_port = htons(port);

    // 连接超时：用非阻塞 + select
    int flags = fcntl(sock, F_GETFL, 0);
    fcntl(sock, F_SETFL, flags | O_NONBLOCK);
    int ret = connect(sock, (struct sockaddr*)&addr, sizeof(addr));
    if (ret < 0) {
        if (errno == EINPROGRESS) {
            fd_set wset;
            FD_ZERO(&wset);
            FD_SET(sock, &wset);
            struct timeval tv;
            tv.tv_sec = timeoutSec;
            tv.tv_usec = 0;
            ret = select(sock + 1, nullptr, &wset, nullptr, &tv);
            if (ret <= 0) {
                LOG_ERROR("HttpClient: connect timeout");
                close(sock);
                return false;
            }
            int err = 0;
            socklen_t len = sizeof(err);
            getsockopt(sock, SOL_SOCKET, SO_ERROR, &err, &len);
            if (err != 0) {
                LOG_ERROR("HttpClient: connect failed, err=" + std::to_string(err));
                close(sock);
                return false;
            }
        }
        else {
            LOG_ERROR("HttpClient: connect failed");
            close(sock);
            return false;
        }
    }
    fcntl(sock, F_SETFL, flags);  // 恢复阻塞模式

    // 设置收发超时
    struct timeval tv;
    tv.tv_sec = timeoutSec;
    tv.tv_usec = 0;
    setsockopt(sock, SOL_SOCKET, SO_RCVTIMEO, &tv, sizeof(tv));
    setsockopt(sock, SOL_SOCKET, SO_SNDTIMEO, &tv, sizeof(tv));

    // 构造请求
    std::ostringstream oss;
    oss << "POST " << path << " HTTP/1.1\r\n"
        << "Host: " << host << ":" << port << "\r\n"
        << "Content-Type: application/json\r\n"
        << "Content-Length: " << body.length() << "\r\n"
        << "Connection: close\r\n"
        << "\r\n"
        << body;
    std::string request = oss.str();

    // 循环发送，防止大请求一次 send 发不完
    size_t sent = 0;
    while (sent < request.length()) {
        ssize_t n = send(sock, request.c_str() + sent, request.length() - sent, 0);
        if (n <= 0) {
            LOG_ERROR("HttpClient: send failed");
            close(sock);
            return false;
        }
        sent += n;
    }

    // 循环接收响应（Connection: close，读到 EOF 即结束）
    std::string raw;
    char buffer[4096];
    while (true) {
        ssize_t n = recv(sock, buffer, sizeof(buffer) - 1, 0);
        if (n <= 0)
            break;
        raw.append(buffer, n);
    }
    close(sock);

    // 解析响应：分离 header 和 body
    size_t headerEnd = raw.find("\r\n\r\n");
    if (headerEnd == std::string::npos) {
        LOG_ERROR("HttpClient: invalid response (no header separator)");
        return false;
    }
    std::string headers = raw.substr(0, headerEnd);
    response = raw.substr(headerEnd + 4);

    // 检查状态码
    size_t sp1 = headers.find(' ');
    if (sp1 != std::string::npos) {
        size_t sp2 = headers.find(' ', sp1 + 1);
        std::string codeStr = headers.substr(sp1 + 1, sp2 - sp1 - 1);
        int code = atoi(codeStr.c_str());
        if (code < 200 || code >= 300) {
            LOG_ERROR("HttpClient: HTTP status " + codeStr);
            return false;
        }
    }
    return true;
}

} // namespace NiuMa
