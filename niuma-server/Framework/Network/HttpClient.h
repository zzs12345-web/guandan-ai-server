// HttpClient.h
// 简单的 HTTP 客户端，用于向 AI 旁车服务发送请求

#ifndef HTTP_CLIENT_H
#define HTTP_CLIENT_H

#include <string>

namespace NiuMa {

class HttpClient {
public:
    HttpClient();
    ~HttpClient();

    /**
     * 发送 HTTP POST 请求（application/json）
     * @param host 目标主机
     * @param port 目标端口
     * @param path 请求路径
     * @param body 请求体（JSON 字符串）
     * @param response 响应体（JSON 字符串）
     * @param timeoutSec 超时时间（秒）
     * @return 成功返回 true，失败返回 false
     */
    static bool post(const std::string& host, int port, const std::string& path,
                     const std::string& body, std::string& response, int timeoutSec = 2);
};

} // namespace NiuMa

#endif // HTTP_CLIENT_H
