// HttpServer.cpp
// 简单的 HTTP 服务器实现

#include "HttpServer.h"
#include "Base/Log.h"
#include <sstream>
#include <thread>
#include <vector>
#include <sys/socket.h>
#include <netinet/in.h>
#include <sys/time.h>
#include <unistd.h>
#include <cstring>
#include <algorithm>

namespace NiuMa {

class HttpServer::Impl {
public:
    struct Route {
        std::string method;
        std::string path;
        Handler handler;
    };
    
    std::vector<Route> routes;
    int serverSocket = -1;
    bool running = false;
    std::vector<std::thread> workers;
    
    void addRoute(const std::string& method, const std::string& path, Handler handler) {
        routes.push_back({method, path, handler});
    }
    
    bool start(int port, int threadNum) {
        // 创建 socket
        serverSocket = socket(AF_INET, SOCK_STREAM, 0);
        if (serverSocket < 0) {
            LOG_ERROR("Create socket failed");
            return false;
        }
        
        // 设置端口复用
        int opt = 1;
        setsockopt(serverSocket, SOL_SOCKET, SO_REUSEADDR, &opt, sizeof(opt));
        
        // 绑定地址
        struct sockaddr_in addr;
        memset(&addr, 0, sizeof(addr));
        addr.sin_family = AF_INET;
        addr.sin_addr.s_addr = INADDR_ANY;
        addr.sin_port = htons(port);
        
        if (bind(serverSocket, (struct sockaddr*)&addr, sizeof(addr)) < 0) {
            LOG_ERROR("Bind failed");
            close(serverSocket);
            return false;
        }
        
        // 监听
        if (listen(serverSocket, 128) < 0) {
            LOG_ERROR("Listen failed");
            close(serverSocket);
            return false;
        }
        
        running = true;
        
        // 启动工作线程
        for (int i = 0; i < threadNum; i++) {
            workers.emplace_back([this]() { workerThread(); });
        }
        
        LOG_INFO(std::string("HTTP Server started on port ") + std::to_string(port));
        return true;
    }
    
    void stop() {
        running = false;
        if (serverSocket >= 0) {
            close(serverSocket);
            serverSocket = -1;
        }
        for (auto& t : workers) {
            if (t.joinable()) t.join();
        }
        workers.clear();
    }
    
    void workerThread() {
        while (running) {
            struct sockaddr_in clientAddr;
            socklen_t clientLen = sizeof(clientAddr);
            int clientSocket = accept(serverSocket, (struct sockaddr*)&clientAddr, &clientLen);
            
            if (clientSocket < 0) {
                if (running) {
                    LOG_ERROR("Accept failed");
                }
                continue;
            }
            
            // 处理请求
            handleRequest(clientSocket);
            close(clientSocket);
        }
    }
    
    void handleRequest(int clientSocket) {
        // 设置接收超时，防止客户端不发送数据时线程阻塞
        struct timeval tv;
        tv.tv_sec = 5;
        tv.tv_usec = 0;
        setsockopt(clientSocket, SOL_SOCKET, SO_RCVTIMEO, &tv, sizeof(tv));

        std::string request;
        char buffer[4096];

        // 循环接收，直到收到完整请求（按 Content-Length 计算 body 长度）
        // 修复：单次 recv 在 TCP 分片（手机网络常见）时 body 收不全，导致 JSON 解析失败
        size_t contentLength = 0;
        bool headerDone = false;
        while (true) {
            ssize_t n = recv(clientSocket, buffer, sizeof(buffer) - 1, 0);
            if (n <= 0) break;
            request.append(buffer, n);

            if (!headerDone) {
                size_t headerEnd = request.find("\r\n\r\n");
                if (headerEnd != std::string::npos) {
                    headerDone = true;
                    // 从 header 中解析 Content-Length
                    std::string headers = request.substr(0, headerEnd);
                    size_t clPos = headers.find("Content-Length:");
                    if (clPos != std::string::npos) {
                        std::string clStr = headers.substr(clPos + 15);
                        size_t end = clStr.find("\r\n");
                        if (end != std::string::npos) clStr = clStr.substr(0, end);
                        clStr.erase(0, clStr.find_first_not_of(" \t"));
                        contentLength = 0;
                        for (char c : clStr) {
                            if (c < '0' || c > '9') break;
                            contentLength = contentLength * 10 + (c - '0');
                        }
                    }
                }
            }

            if (headerDone) {
                size_t bodyStart = request.find("\r\n\r\n") + 4;
                size_t bodyLen = request.length() > bodyStart ? request.length() - bodyStart : 0;
                if (bodyLen >= contentLength) break; // body 已收满
            }
        }

        if (request.empty()) return;

        // 解析请求
        HttpRequest req;
        HttpResponse res;
        
        // 解析请求行
        size_t pos = request.find("\r\n");
        if (pos == std::string::npos) return;

        std::string requestLine = request.substr(0, pos);
        std::istringstream iss(requestLine);
        iss >> req.method >> req.path;

        // 处理 CORS 预检请求（OPTIONS）
        if (req.method == "OPTIONS") {
            HttpResponse resPre;
            resPre.statusCode = 204;
            resPre.contentType = "text/plain";
            sendResponse(clientSocket, resPre);
            return;
        }
        
        // 解析查询参数
        size_t queryPos = req.path.find('?');
        if (queryPos != std::string::npos) {
            std::string query = req.path.substr(queryPos + 1);
            req.path = req.path.substr(0, queryPos);
            parseQuery(query, req.params);
        }
        
        // 解析请求头
        size_t headerStart = pos + 2;
        size_t headerEnd = request.find("\r\n\r\n", headerStart);
        if (headerEnd != std::string::npos) {
            std::string headers = request.substr(headerStart, headerEnd - headerStart);
            parseHeaders(headers, req.headers);
            
            // 解析请求体
            size_t bodyStart = headerEnd + 4;
            if (bodyStart < request.length()) {
                req.body = request.substr(bodyStart);
            }
        }
        
        // 查找路由
        bool found = false;
        for (const auto& route : routes) {
            if (route.method == req.method && matchPath(route.path, req.path)) {
                route.handler(req, res);
                found = true;
                break;
            }
        }
        
        if (!found) {
            res.statusCode = 404;
            res.body = "{\"code\":\"404\",\"msg\":\"Not Found\"}";
        }
        
        // 发送响应
        sendResponse(clientSocket, res);
    }
    
    void parseQuery(const std::string& query, std::unordered_map<std::string, std::string>& params) {
        std::istringstream iss(query);
        std::string pair;
        while (std::getline(iss, pair, '&')) {
            size_t pos = pair.find('=');
            if (pos != std::string::npos) {
                std::string key = pair.substr(0, pos);
                std::string value = pair.substr(pos + 1);
                params[key] = value;
            }
        }
    }
    
    void parseHeaders(const std::string& headers, std::unordered_map<std::string, std::string>& result) {
        std::istringstream iss(headers);
        std::string line;
        while (std::getline(iss, line)) {
            if (!line.empty() && line.back() == '\r') {
                line.pop_back();
            }
            size_t pos = line.find(':');
            if (pos != std::string::npos) {
                std::string key = line.substr(0, pos);
                std::string value = line.substr(pos + 1);
                // 去除空格
                value.erase(0, value.find_first_not_of(" \t"));
                result[key] = value;
            }
        }
    }
    
    bool matchPath(const std::string& pattern, const std::string& path) {
        // 简单匹配，支持 /path/* 通配符
        if (pattern == path) return true;
        if (pattern.back() == '*') {
            std::string prefix = pattern.substr(0, pattern.length() - 1);
            return path.substr(0, prefix.length()) == prefix;
        }
        return false;
    }
    
    void sendResponse(int clientSocket, const HttpResponse& res) {
        std::ostringstream oss;
        oss << "HTTP/1.1 " << res.statusCode << " OK\r\n";
        oss << "Content-Type: " << res.contentType << "\r\n";
        oss << "Content-Length: " << res.body.length() << "\r\n";
        oss << "Access-Control-Allow-Origin: *\r\n";
        oss << "Access-Control-Allow-Methods: GET, POST, OPTIONS\r\n";
        oss << "Access-Control-Allow-Headers: Content-Type, Authorization, PLAYER-AUTHORIZATION\r\n";
        oss << "Access-Control-Max-Age: 86400\r\n";
        oss << "\r\n";
        oss << res.body;
        
        std::string response = oss.str();
        // 循环发送，防止大响应一次 send 发不完
        size_t sent = 0;
        while (sent < response.length()) {
            ssize_t n = send(clientSocket, response.c_str() + sent, response.length() - sent, 0);
            if (n <= 0) break;
            sent += n;
        }
    }
};

HttpServer::HttpServer() : _impl(new Impl()) {}

HttpServer::~HttpServer() {
    stop();
}

void HttpServer::route(const std::string& method, const std::string& path, Handler handler) {
    _impl->addRoute(method, path, handler);
}

bool HttpServer::start(int port, int threadNum) {
    return _impl->start(port, threadNum);
}

void HttpServer::stop() {
    _impl->stop();
}

} // namespace NiuMa
