// HttpServer.h
// 简单的 HTTP 服务器，用于处理客户端 API 请求

#ifndef HTTP_SERVER_H
#define HTTP_SERVER_H

#include <string>
#include <functional>
#include <unordered_map>
#include <memory>

namespace NiuMa {

class HttpRequest {
public:
    std::string method;
    std::string path;
    std::string body;
    std::unordered_map<std::string, std::string> headers;
    std::unordered_map<std::string, std::string> params;
};

class HttpResponse {
public:
    int statusCode = 200;
    std::string contentType = "application/json";
    std::string body;
};

class HttpServer {
public:
    using Handler = std::function<void(const HttpRequest&, HttpResponse&)>;
    
    HttpServer();
    ~HttpServer();
    
    // 注册路由
    void route(const std::string& method, const std::string& path, Handler handler);
    
    // 启动服务器
    bool start(int port, int threadNum = 4);
    
    // 停止服务器
    void stop();
    
private:
    class Impl;
    std::unique_ptr<Impl> _impl;
};

} // namespace NiuMa

#endif // HTTP_SERVER_H
