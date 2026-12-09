// HttpApiHandler.h
// HTTP API 处理器，处理客户端请求

#ifndef HTTP_API_HANDLER_H
#define HTTP_API_HANDLER_H

#include "HttpServer.h"
#include <string>
#include <memory>

namespace NiuMa {

class HttpApiHandler {
public:
    HttpApiHandler();
    ~HttpApiHandler();
    
    // 注册所有路由
    void registRoutes(HttpServer& server);
    
private:
    // 账号登录（2026-09-29：强制账号密码，不再支持游客）
    void handleLogin(const HttpRequest& req, HttpResponse& res);
    
    // 注册新账号
    void handleRegister(const HttpRequest& req, HttpResponse& res);
    
    // 管理员充值
    void handleAdminRecharge(const HttpRequest& req, HttpResponse& res);
    
    // 金币购买钻石（商城，index为档位1-6）
    void handleBuyDiamond(const HttpRequest& req, HttpResponse& res, int index);
    
    // 道具购买（含盲盒随机）
    void handleItemBuy(const HttpRequest& req, HttpResponse& res);
    
    // 道具背包查询
    void handleItemList(const HttpRequest& req, HttpResponse& res);
    
    // 道具使用（type=0记牌器解锁即扣即用；其余局内WS使用）
    void handleItemUse(const HttpRequest& req, HttpResponse& res);
    
    // 创建房间
    void handleCreateRoom(const HttpRequest& req, HttpResponse& res);
    
    // 加入场次
    void handleEnterRoom(const HttpRequest& req, HttpResponse& res);
    
    // 房号加入
    void handleEnterByNumber(const HttpRequest& req, HttpResponse& res);
    
    // 获取玩家信息
    void handleGetPlayerInfo(const HttpRequest& req, HttpResponse& res);
    
    // 心跳
    void handleHeartbeat(const HttpRequest& req, HttpResponse& res);
    
    // 获取资产
    void handleCapital(const HttpRequest& req, HttpResponse& res);
    
    // 个人资料
    void handlePersonalData(const HttpRequest& req, HttpResponse& res);
    
    // 生成随机玩家ID
    std::string generateGuestId();
    
    // 从鉴权token解析玩家ID
    static std::string parsePlayerIdFromToken(const HttpRequest& req);
    
    // sha256十六进制摘要
    static std::string sha256Hex(const std::string& input);
    
    // SQL字符串转义
    static std::string sqlEscape(const std::string& input);
    
    // 确保数据库表结构（幂等）
    static void ensureSchema();
    
    // 生成房间ID
    std::string generateRoomId();
};

} // namespace NiuMa

#endif // HTTP_API_HANDLER_H
