// HttpApiHandler.cpp
// HTTP API 处理器实现（适配单机模式）

#include "HttpApiHandler.h"
#include "Base/Log.h"
#include "Player/PlayerManager.h"
#include "Venue/VenueManager.h"
#include "MySql/MysqlPool.h"
#include "MySql/MysqlQueryTask.h"
#include <mysql/jdbc.h>
#include <json/json.h>
#include <random>
#include <sstream>
#include <iomanip>
#include <cstdio>
#include <openssl/sha.h>
#include <ctime>
#include "Base/IniConfig.h"

namespace NiuMa {

HttpApiHandler::HttpApiHandler() {}

HttpApiHandler::~HttpApiHandler() {}

void HttpApiHandler::registRoutes(HttpServer& server) {
    // 客户端配置（客户端 Load.ts 首先请求这个接口获取服务器地址）
    server.route("GET", "/config.json", [](const HttpRequest& req, HttpResponse& res) {
        res.contentType = "application/json";
        // Derive the client-facing host from the request Host header (avoids
        // hardcoded-IP drift across DHCP changes). Falls back to localhost.
        std::string host = "127.0.0.1";
        auto it = req.headers.find("Host");
        if (it == req.headers.end()) it = req.headers.find("host");
        if (it != req.headers.end() && !it->second.empty())
            host = it->second.substr(0, it->second.find(':'));
        res.body = "{\"httpHost\":\"http://" + host + ":18080\",\"serverHost\":\"" + host + "\",\"wsUrl\":\"ws://" + host + "/ws/\"}";
    });

    // 游客登录
    server.route("POST", "/player/login", [this](const HttpRequest& req, HttpResponse& res) {
        handleLogin(req, res);
    });

    // 注册新账号（2026-09-29）
    server.route("POST", "/player/register", [this](const HttpRequest& req, HttpResponse& res) {
        handleRegister(req, res);
    });

    // 管理员充值（2026-09-29）
    server.route("POST", "/admin/recharge", [this](const HttpRequest& req, HttpResponse& res) {
        handleAdminRecharge(req, res);
    });

    // 道具系统（2026-09-29）
    server.route("POST", "/player/item/buy", [this](const HttpRequest& req, HttpResponse& res) {
        handleItemBuy(req, res);
    });
    server.route("GET", "/player/item/list", [this](const HttpRequest& req, HttpResponse& res) {
        handleItemList(req, res);
    });
    server.route("POST", "/player/item/use", [this](const HttpRequest& req, HttpResponse& res) {
        handleItemUse(req, res);
    });

    // 商城：金币购买钻石（2026-09-29，六档）
    for (int i = 1; i <= 6; i++) {
        server.route("GET", "/player/capital/diamond/buy/" + std::to_string(i),
            [this, i](const HttpRequest& req, HttpResponse& res) {
                handleBuyDiamond(req, res, i);
            });
    }

    // 创建房间
    server.route("POST", "/player/game/create", [this](const HttpRequest& req, HttpResponse& res) {
        handleCreateRoom(req, res);
    });

    // 加入场次（练习场/初级/中级/高级/大师）
    server.route("POST", "/player/game/enter/district", [this](const HttpRequest& req, HttpResponse& res) {
        handleEnterRoom(req, res);
    });

    // 房号加入
    server.route("POST", "/player/game/enter/number", [this](const HttpRequest& req, HttpResponse& res) {
        handleEnterByNumber(req, res);
    });

    // 获取玩家信息
    server.route("GET", "/player/info", [this](const HttpRequest& req, HttpResponse& res) {
        handleGetPlayerInfo(req, res);
    });

    // 心跳
    server.route("GET", "/player/heartbeat", [this](const HttpRequest& req, HttpResponse& res) {
        handleHeartbeat(req, res);
    });

    // 登出
    server.route("POST", "/player/logout", [this](const HttpRequest& req, HttpResponse& res) {
        handleHeartbeat(req, res);
    });

    // 获取资产
    server.route("GET", "/player/capital/get", [this](const HttpRequest& req, HttpResponse& res) {
        handleCapital(req, res);
    });

    // 个人资料
    server.route("GET", "/player/personal/data", [this](const HttpRequest& req, HttpResponse& res) {
        handlePersonalData(req, res);
    });

    LOG_INFO("HTTP API routes registered");
}

// 在数据库插入玩家记录（不存在时）
static void ensurePlayerInDb(const std::string& playerId, const std::string& nickname) {
    std::string sql = "insert ignore into `player`(`id`, `nickname`) values(\"" + playerId + "\", \"" + nickname + "\")";
    MysqlQueryTask::Ptr task = std::make_shared<MysqlCommonTask>(sql, MysqlQueryTask::QueryType::Insert);
    MysqlPool::getSingleton().syncQuery(task);

    // 初始化资产为最大值
    sql = "insert ignore into `capital`(`player_id`, `gold`, `deposit`, `diamond`, `version`) values(\"" + playerId + "\", 9223372036854775807, 9223372036854775807, 9223372036854775807, 0)";
    task = std::make_shared<MysqlCommonTask>(sql, MysqlQueryTask::QueryType::Insert);
    MysqlPool::getSingleton().syncQuery(task);
}

// 在数据库创建房间记录（venue + game_guan_dan）
static bool createRoomInDb(const std::string& venueId, const std::string& number, int gameType, int level) {
    std::string sql = "insert ignore into `venue`(`id`, `game_type`, `status`) values(\"" + venueId + "\", " + std::to_string(gameType) + ", 0)";
    MysqlQueryTask::Ptr task = std::make_shared<MysqlCommonTask>(sql, MysqlQueryTask::QueryType::Insert);
    MysqlPool::getSingleton().syncQuery(task);

    sql = "insert ignore into `game_guan_dan`(`venue_id`, `number`, `level`) values(\"" + venueId + "\", \"" + number + "\", " + std::to_string(level) + ")";
    task = std::make_shared<MysqlCommonTask>(sql, MysqlQueryTask::QueryType::Insert);
    MysqlPool::getSingleton().syncQuery(task);
    return true;
}

// 按房间号查询 venueId
static bool findVenueByNumber(const std::string& number, std::string& venueId) {
    class FindVenueTask : public MysqlQueryTask {
    public:
        FindVenueTask(const std::string& number)
            : _number(number)
        {}
        virtual ~FindVenueTask() {}
    public:
        virtual QueryType buildQuery(std::string& sql) override {
            sql = "select `venue_id` from `game_guan_dan` where `number` = \"" + _number + "\"";
            return QueryType::Select;
        }
        virtual int fetchResult(sql::ResultSet* res) override {
            int rows = 0;
            while (res->next()) {
                _venueId = res->getString("venue_id");
                rows++;
            }
            return rows;
        }
    public:
        const std::string _number;
        std::string _venueId;
    };
    std::shared_ptr<FindVenueTask> task = std::make_shared<FindVenueTask>(number);
    MysqlPool::getSingleton().syncQuery(task);
    if (!task->getSucceed())
        return false;
    venueId = task->_venueId;
    return !venueId.empty();
}

// ============ 2026-09-29 账号体系：常量与数据库任务类 ============

// 密码哈希盐值（与客户端AES密文拼接后哈希）
static const char* PASSWORD_SALT = "niuma_gd_2026_09_29";

// 注册赠送
static const long long REGISTER_GIFT_GOLD = 10000;
static const long long REGISTER_GIFT_DIAMOND = 100;

// 管理密钥默认值（可在 server.ini [Admin] key 覆盖）
static const char* ADMIN_KEY_DEFAULT = "CHANGE_ME_admin_key";

class QueryPlayerByNameTask : public MysqlQueryTask {
public:
    QueryPlayerByNameTask(const std::string& name)
        : _name(name)
        , rows(0)
        , sex(0)
    {}

    virtual ~QueryPlayerByNameTask() {}

public:
    virtual QueryType buildQuery(std::string& sql) override {
        sql = "select `id`, `nickname`, `password_hash`, `sex`, `avatar`, `phone`, `last_login_time` from `player` where `name` = \"" + _name + "\"";
        return QueryType::Select;
    }

    virtual int fetchResult(sql::ResultSet* res) override {
        int rows_ = 0;
        while (res->next()) {
            playerId = res->getString(1);
            nickname = res->getString(2);
            passwordHash = res->getString(3);
            sex = res->getInt(4);
            avatar = res->getString(5);
            phone = res->getString(6);
            lastLoginTime = res->getString(7);
            rows_++;
        }
        rows = rows_;
        return rows_;
    }

public:
    const std::string _name;
    int rows;
    std::string playerId;
    std::string nickname;
    std::string passwordHash;
    int sex;
    std::string avatar;
    std::string phone;
    std::string lastLoginTime;
};

class QueryPlayerByIdTask : public MysqlQueryTask {
public:
    QueryPlayerByIdTask(const std::string& id)
        : _id(id)
        , rows(0)
        , sex(0)
    {}

    virtual ~QueryPlayerByIdTask() {}

public:
    virtual QueryType buildQuery(std::string& sql) override {
        sql = "select `nickname`, `sex`, `avatar`, `phone`, `last_login_time` from `player` where `id` = \"" + _id + "\"";
        return QueryType::Select;
    }

    virtual int fetchResult(sql::ResultSet* res) override {
        int rows_ = 0;
        while (res->next()) {
            nickname = res->getString(1);
            sex = res->getInt(2);
            avatar = res->getString(3);
            phone = res->getString(4);
            lastLoginTime = res->getString(5);
            rows_++;
        }
        rows = rows_;
        return rows_;
    }

public:
    const std::string _id;
    int rows;
    std::string nickname;
    int sex;
    std::string avatar;
    std::string phone;
    std::string lastLoginTime;
};

class QueryCapitalForPlayer : public MysqlQueryTask {
public:
    QueryCapitalForPlayer(const std::string& playerId_)
        : _playerId(playerId_)
        , rows(0)
        , gold(0)
        , deposit(0)
        , diamond(0)
    {}

    virtual ~QueryCapitalForPlayer() {}

public:
    virtual QueryType buildQuery(std::string& sql) override {
        sql = "select `gold`, `deposit`, `diamond` from `capital` where `player_id` = \"" + _playerId + "\"";
        return QueryType::Select;
    }

    virtual int fetchResult(sql::ResultSet* res) override {
        int rows_ = 0;
        while (res->next()) {
            gold = res->getInt64(1);
            deposit = res->getInt64(2);
            diamond = res->getInt64(3);
            rows_++;
        }
        rows = rows_;
        return rows_;
    }

public:
    const std::string _playerId;
    int rows;
    long long gold;
    long long deposit;
    long long diamond;
};

std::string HttpApiHandler::parsePlayerIdFromToken(const HttpRequest& req) {
    auto it = req.headers.find("PLAYER-AUTHORIZATION");
    if (it == req.headers.end())
        return std::string();
    const std::string& token = it->second;
    if (token.find("guest_token_") != 0)
        return std::string();
    std::string playerId = token.substr(12);
    // 白名单校验，防SQL注入
    for (char c : playerId) {
        if (!((c >= '0' && c <= '9') || (c >= 'a' && c <= 'z') || (c >= 'A' && c <= 'Z') || c == '_'))
            return std::string();
    }
    return playerId;
}

std::string HttpApiHandler::sha256Hex(const std::string& input) {
    unsigned char hash[SHA256_DIGEST_LENGTH];
    SHA256(reinterpret_cast<const unsigned char*>(input.c_str()), input.size(), hash);
    char buf[SHA256_DIGEST_LENGTH * 2 + 1] = { 0 };
    for (int i = 0; i < SHA256_DIGEST_LENGTH; i++)
        snprintf(buf + i * 2, 3, "%02x", hash[i]);
    return std::string(buf);
}

std::string HttpApiHandler::sqlEscape(const std::string& input) {
    std::string out;
    out.reserve(input.size());
    for (char c : input) {
        if (c == '\\' || c == '\'')
            out += '\\';
        out += c;
    }
    return out;
}

void HttpApiHandler::ensureSchema() {
    static bool done = false;
    if (done)
        return;
    done = true;
    // 幂等：列已存在时ALTER报错被忽略
    const char* alters[] = {
        "ALTER TABLE `player` ADD COLUMN `password_hash` VARCHAR(128) NOT NULL DEFAULT ''",
        "ALTER TABLE `player` ADD COLUMN `last_login_time` VARCHAR(40) NOT NULL DEFAULT ''",
        "ALTER TABLE `player` ADD COLUMN `create_time` VARCHAR(40) NOT NULL DEFAULT ''",
        "CREATE TABLE IF NOT EXISTS `player_item`(`player_id` VARCHAR(64) NOT NULL, `item_type` TINYINT NOT NULL, `count` INT NOT NULL DEFAULT 0, PRIMARY KEY(`player_id`, `item_type`))",
    };
    for (const char* sql : alters) {
        MysqlCommonTask::Ptr task = std::make_shared<MysqlCommonTask>(sql, MysqlQueryTask::QueryType::Update);
        MysqlPool::getSingleton().syncQuery(task);
    }
    LOG_INFO("HttpApiHandler schema ensured (account system)");
}

void HttpApiHandler::handleRegister(const HttpRequest& req, HttpResponse& res) {
    // 2026-09-29：注册新账号
    ensureSchema();
    Json::Value root;
    Json::Reader reader;
    if (!reader.parse(req.body, root)) {
        res.statusCode = 400;
        res.body = "{\"code\":\"400\",\"msg\":\"Invalid JSON\"}";
        return;
    }
    std::string name = root.get("name", "").asString();
    std::string password = root.get("password", "").asString();
    std::string nickname = root.get("nickname", "").asString();
    int sex = root.get("sex", 0).asInt();
    if (name.empty() || password.empty()) {
        res.statusCode = 400;
        res.body = "{\"code\":\"400\",\"msg\":\"账号或密码不能为空\"}";
        return;
    }
    if (nickname.empty())
        nickname = "玩家";
    if (name.size() > 128 || password.size() > 128 || nickname.size() > 64) {
        res.statusCode = 400;
        res.body = "{\"code\":\"400\",\"msg\":\"字段超长\"}";
        return;
    }
    // 账号唯一性检查（name为确定性AES密文，可直接作键）
    std::shared_ptr<QueryPlayerByNameTask> task = std::make_shared<QueryPlayerByNameTask>(name);
    MysqlPool::getSingleton().syncQuery(task);
    if (!task->getSucceed()) {
        res.statusCode = 500;
        res.body = "{\"code\":\"500\",\"msg\":\"数据库错误\"}";
        return;
    }
    if (task->rows > 0) {
        res.statusCode = 200;
        res.body = "{\"code\":\"1004\",\"msg\":\"账号已存在\"}";
        return;
    }
    std::string playerId = generateGuestId();
    std::string passwordHash = sha256Hex(password + PASSWORD_SALT);
    std::string nicknameEsc = sqlEscape(nickname);
    time_t now = time(nullptr);
    char tbuf[40] = { 0 };
    struct tm tmbuf;
    localtime_r(&now, &tmbuf);
    strftime(tbuf, sizeof(tbuf), "%Y-%m-%d %H:%M:%S", &tmbuf);
    {
        std::stringstream ss;
        ss << "insert into `player`(`id`, `name`, `nickname`, `sex`, `password_hash`, `last_login_time`, `create_time`) values(\""
            << playerId << "\", \"" << name << "\", \"" << nicknameEsc << "\", " << sex << ", \"" << passwordHash << "\", \"" << tbuf << "\", \"" << tbuf << "\")";
        MysqlCommonTask::Ptr itask = std::make_shared<MysqlCommonTask>(ss.str(), MysqlQueryTask::QueryType::Insert);
        MysqlPool::getSingleton().syncQuery(itask);
        if (!itask->getSucceed()) {
            res.statusCode = 500;
            res.body = "{\"code\":\"500\",\"msg\":\"创建账号失败\"}";
            return;
        }
    }
    {
        // 注册赠送
        std::stringstream ss;
        ss << "insert into `capital`(`player_id`, `gold`, `deposit`, `diamond`, `version`) values(\""
            << playerId << "\", " << REGISTER_GIFT_GOLD << ", 0, " << REGISTER_GIFT_DIAMOND << ", 0)";
        MysqlCommonTask::Ptr itask = std::make_shared<MysqlCommonTask>(ss.str(), MysqlQueryTask::QueryType::Insert);
        MysqlPool::getSingleton().syncQuery(itask);
        if (!itask->getSucceed()) {
            LOG_ERROR("Register gift capital insert failed: " + playerId);
        }
    }
    PlayerManager::getSingleton().loadPlayer(playerId);
    std::string token = "guest_token_" + playerId;
    Json::Value result;
    result["code"] = "00000000";
    result["token"] = token;
    result["playerId"] = playerId;
    result["nickname"] = nickname;
    Json::FastWriter writer;
    res.body = writer.write(result);
    LOG_INFO(std::string("Register: ") + nickname + " (" + playerId + ")");
}

void HttpApiHandler::handleAdminRecharge(const HttpRequest& req, HttpResponse& res) {
    // 2026-09-29：管理员充值
    ensureSchema();
    Json::Value root;
    Json::Reader reader;
    if (!reader.parse(req.body, root)) {
        res.statusCode = 400;
        res.body = "{\"code\":\"400\",\"msg\":\"Invalid JSON\"}";
        return;
    }
    // 密钥校验
    std::string adminKey = ADMIN_KEY_DEFAULT;
    {
        std::string iniKey;
        IniConfig::getSingleton().getString("Admin", "key", iniKey);
        if (!iniKey.empty())
            adminKey = iniKey;
    }
    std::string key = root.get("key", "").asString();
    if (key != adminKey) {
        res.statusCode = 403;
        res.body = "{\"code\":\"403\",\"msg\":\"管理密钥错误\"}";
        return;
    }
    // 定位玩家（账号名或playerId）
    std::string playerId;
    std::string nickname;
    std::string name = root.get("name", "").asString();
    std::string pid = root.get("playerId", "").asString();
    if (!name.empty()) {
        std::shared_ptr<QueryPlayerByNameTask> task = std::make_shared<QueryPlayerByNameTask>(name);
        MysqlPool::getSingleton().syncQuery(task);
        if (!task->getSucceed() || task->rows == 0) {
            res.statusCode = 200;
            res.body = "{\"code\":\"1003\",\"msg\":\"玩家不存在\"}";
            return;
        }
        playerId = task->playerId;
        nickname = task->nickname;
    }
    else if (!pid.empty()) {
        playerId = parsePlayerIdFromToken(req);
        // 直接使用传入playerId（白名单校验）
        playerId = pid;
        for (char c : playerId) {
            if (!((c >= '0' && c <= '9') || (c >= 'a' && c <= 'z') || (c >= 'A' && c <= 'Z') || c == '_')) {
                res.statusCode = 400;
                res.body = "{\"code\":\"400\",\"msg\":\"playerId非法\"}";
                return;
            }
        }
        std::shared_ptr<QueryPlayerByIdTask> task = std::make_shared<QueryPlayerByIdTask>(playerId);
        MysqlPool::getSingleton().syncQuery(task);
        if (!task->getSucceed() || task->rows == 0) {
            res.statusCode = 200;
            res.body = "{\"code\":\"1003\",\"msg\":\"玩家不存在\"}";
            return;
        }
        nickname = task->nickname;
    }
    else {
        res.statusCode = 400;
        res.body = "{\"code\":\"400\",\"msg\":\"必须提供name或playerId\"}";
        return;
    }
    Json::Value member;
    long long gold = 0, diamond = 0, deposit = 0;
    if (root.isMember("gold") && root["gold"].isNumeric())
        gold = root["gold"].asInt64();
    if (root.isMember("diamond") && root["diamond"].isNumeric())
        diamond = root["diamond"].asInt64();
    if (root.isMember("deposit") && root["deposit"].isNumeric())
        deposit = root["deposit"].asInt64();
    {
        std::stringstream ss;
        ss << "update `capital` set `gold` = `gold` + " << gold
            << ", `diamond` = `diamond` + " << diamond
            << ", `deposit` = `deposit` + " << deposit
            << ", `version` = `version` + 1 where `player_id` = \"" << playerId << "\"";
        MysqlCommonTask::Ptr utask = std::make_shared<MysqlCommonTask>(ss.str(), MysqlQueryTask::QueryType::Update);
        MysqlPool::getSingleton().syncQuery(utask);
        if (!utask->getSucceed() || utask->getAffectedRecords() == 0) {
            res.statusCode = 200;
            res.body = "{\"code\":\"1005\",\"msg\":\"玩家无资产记录，请先登录一次\"}";
            return;
        }
    }
    // 查询新余额返回
    std::shared_ptr<QueryCapitalForPlayer> ctask = std::make_shared<QueryCapitalForPlayer>(playerId);
    MysqlPool::getSingleton().syncQuery(ctask);
    Json::Value result;
    result["code"] = "00000000";
    result["playerId"] = playerId;
    result["nickname"] = nickname;
    if (ctask->getSucceed() && ctask->rows > 0) {
        result["gold"] = ctask->gold;
        result["diamond"] = ctask->diamond;
        result["deposit"] = ctask->deposit;
    }
    Json::FastWriter writer;
    res.body = writer.write(result);
    LOG_INFO(std::string("Admin recharge: ") + playerId + " gold+" + std::to_string(gold) + " diamond+" + std::to_string(diamond));
}

void HttpApiHandler::handleLogin(const HttpRequest& req, HttpResponse& res) {
    // 2026-09-29：账号登录（强制账号密码，不再支持游客模式）
    ensureSchema();
    Json::Value root;
    Json::Reader reader;
    if (!reader.parse(req.body, root)) {
        res.statusCode = 400;
        res.body = "{\"code\":\"400\",\"msg\":\"Invalid JSON\"}";
        return;
    }

    std::string name = root.get("name", "").asString();
    std::string password = root.get("password", "").asString();
    if (name.empty() || password.empty()) {
        res.statusCode = 400;
        res.body = "{\"code\":\"400\",\"msg\":\"账号或密码不能为空\"}";
        return;
    }

    // 按账号名查询（客户端name为AES密文，确定性可作查询键）
    std::shared_ptr<QueryPlayerByNameTask> task = std::make_shared<QueryPlayerByNameTask>(name);
    MysqlPool::getSingleton().syncQuery(task);
    if (!task->getSucceed()) {
        res.statusCode = 500;
        res.body = "{\"code\":\"500\",\"msg\":\"数据库错误\"}";
        return;
    }
    if (task->rows == 0) {
        res.statusCode = 200;
        res.body = "{\"code\":\"1001\",\"msg\":\"账号不存在，请先注册\"}";
        return;
    }
    if (task->passwordHash != sha256Hex(password + PASSWORD_SALT)) {
        res.statusCode = 200;
        res.body = "{\"code\":\"1002\",\"msg\":\"密码错误\"}";
        return;
    }

    std::string playerId = task->playerId;
    std::string nickname = task->nickname;

    // 更新最后登录时间
    {
        time_t now = time(nullptr);
        char buf[40] = { 0 };
        struct tm tmbuf;
        localtime_r(&now, &tmbuf);
        strftime(buf, sizeof(buf), "%Y-%m-%d %H:%M:%S", &tmbuf);
        std::stringstream ss;
        ss << "update `player` set `last_login_time` = \"" << buf << "\" where `id` = \"" << playerId << "\"";
        MysqlCommonTask::Ptr utask = std::make_shared<MysqlCommonTask>(ss.str(), MysqlQueryTask::QueryType::Update);
        MysqlPool::getSingleton().syncQuery(utask);
    }

    PlayerManager::getSingleton().loadPlayer(playerId);

    std::string token = "guest_token_" + playerId;

    Json::Value result;
    result["code"] = "00000000";
    result["token"] = token;
    result["playerId"] = playerId;
    result["nickname"] = nickname;

    Json::FastWriter writer;
    res.body = writer.write(result);

    LOG_INFO(std::string("Login: ") + nickname + " (" + playerId + ")");
}

void HttpApiHandler::handleCreateRoom(const HttpRequest& req, HttpResponse& res) {
    // 解析请求体
    Json::Value root;
    Json::Reader reader;
    if (!reader.parse(req.body, root)) {
        res.statusCode = 400;
        res.body = "{\"code\":\"400\",\"msg\":\"Invalid JSON\"}";
        return;
    }

    int gameType = root.get("gameType", 1).asInt(); // 默认掼蛋
    int level = 1;
    // 尝试解析 base64 中的 level（客户端创建房间会带）
    std::string base64 = root.get("base64", "").asString();
    if (!base64.empty()) {
        // base64 内容是 {"level":N}，这里简化处理：不解析，默认 level=1
        // 如需支持，可在此解码 JSON
    }

    // 生成房间ID（6位房号）
    std::string roomId = generateRoomId();
    std::string venueId = "v" + roomId;

    // 创建房间（数据库）
    createRoomInDb(venueId, roomId, gameType, level);

    // 返回 WebSocket 地址（相对路径，客户端自动补全）
    Json::Value result;
    result["code"] = "00000000";
    result["venueId"] = venueId;
    result["wsAddress"] = "/ws/";
    result["number"] = roomId;

    Json::FastWriter writer;
    res.body = writer.write(result);

    LOG_INFO(std::string("Create room: ") + venueId + ", number: " + roomId);
}

void HttpApiHandler::handleEnterRoom(const HttpRequest& req, HttpResponse& res) {
    // 解析查询参数
    auto it = req.params.find("districtId");
    if (it == req.params.end()) {
        res.statusCode = 400;
        res.body = "{\"code\":\"400\",\"msg\":\"Missing districtId\"}";
        return;
    }

    int districtId = std::stoi(it->second);
    // 2026-09-29 只保留好友房(1)与练习房(2，内部测试通道)，等级房已关闭
    if (districtId < 1 || districtId > 2) {
        res.statusCode = 200;
        res.body = "{\"code\":\"1007\",\"msg\":\"该模式已关闭\"}";
        return;
    }
    // 修复：原来硬编码 gameType=1（Dumb），但客户端进场用 GameType.GuanDan=1030，导致 Game type error
    // 改为默认掼蛋 1030，并支持 query 参数显式指定
    int gameType = 1030; // 掼蛋
    auto git = req.params.find("gameType");
    if (git != req.params.end()) {
        try { gameType = std::stoi(git->second); } catch (...) {}
    }

    // 简化：直接创建新房间（单机模式不跨服务器匹配）
    std::string roomId = generateRoomId();
    std::string venueId = "v" + roomId;
    createRoomInDb(venueId, roomId, gameType, districtId);

    // 返回 WebSocket 地址
    Json::Value result;
    result["code"] = "00000000";
    result["venueId"] = venueId;
    result["wsAddress"] = "/ws/";

    Json::FastWriter writer;
    res.body = writer.write(result);

    LOG_INFO(std::string("Enter district: ") + venueId + ", district: " + std::to_string(districtId));
}

void HttpApiHandler::handleEnterByNumber(const HttpRequest& req, HttpResponse& res) {
    // 解析请求体
    Json::Value root;
    Json::Reader reader;
    if (!reader.parse(req.body, root)) {
        res.statusCode = 400;
        res.body = "{\"code\":\"400\",\"msg\":\"Invalid JSON\"}";
        return;
    }

    std::string number = root.get("number", "").asString();
    if (number.empty()) {
        res.statusCode = 400;
        res.body = "{\"code\":\"400\",\"msg\":\"房号不能为空\"}";
        return;
    }

    // 查询房号对应的房间
    std::string venueId;
    if (!findVenueByNumber(number, venueId)) {
        Json::Value result;
        result["code"] = "99999999";
        result["msg"] = "房间不存在或已解散";
        Json::FastWriter writer;
        res.body = writer.write(result);
        return;
    }

    // 返回 WebSocket 地址
    Json::Value result;
    result["code"] = "00000000";
    result["venueId"] = venueId;
    result["wsAddress"] = "/ws/";

    Json::FastWriter writer;
    res.body = writer.write(result);

    LOG_INFO(std::string("Enter by number: ") + number + " -> " + venueId);
}

void HttpApiHandler::handleGetPlayerInfo(const HttpRequest& req, HttpResponse& res) {
    // 从 header 获取 token
    auto it = req.headers.find("PLAYER-AUTHORIZATION");
    std::string playerId;
    if (it != req.headers.end()) {
        std::string token = it->second;
        if (token.find("guest_token_") == 0) {
            playerId = token.substr(12); // 去掉 "guest_token_" 前缀
        }
    }

    // 无有效 token 时自动创建游客
    if (playerId.empty()) {
        playerId = generateGuestId();
        std::string nickname = "游客" + playerId.substr(playerId.length() - 4);
        ensurePlayerInDb(playerId, nickname);
    }

    // 获取玩家信息（优先内存，其次数据库）
    Player::Ptr player = PlayerManager::getSingleton().getPlayer(playerId);
    if (!player) {
        player = PlayerManager::getSingleton().loadPlayer(playerId);
    }

    std::string nickname;
    std::string avatar;
    int sex = 0;
    if (player) {
        nickname = player->getNickname();
        avatar = player->getAvatar();
        sex = player->getSex();
    }
    if (nickname.empty()) {
        nickname = "游客" + playerId.substr(playerId.length() > 4 ? playerId.length() - 4 : 0);
    }

    Json::Value result;
    result["code"] = "00000000";
    result["playerId"] = playerId;
    result["nickname"] = nickname;
    result["avatar"] = avatar;
    result["sex"] = sex;
    result["phone"] = "";
    // 游客模式：返回一个固定 secret 用于消息签名
    result["secret"] = "niuma_guest_secret";
    result["token"] = "guest_token_" + playerId;

    Json::FastWriter writer;
    res.body = writer.write(result);
}

void HttpApiHandler::handleHeartbeat(const HttpRequest& req, HttpResponse& res) {
    // 简单返回成功
    res.body = "{\"code\":\"00000000\"}";
}

void HttpApiHandler::handleCapital(const HttpRequest& req, HttpResponse& res) {
    // 2026-09-29：返回数据库真实资产
    ensureSchema();
    std::string playerId = parsePlayerIdFromToken(req);
    if (playerId.empty()) {
        res.statusCode = 401;
        res.body = "{\"code\":\"401\",\"msg\":\"未登录\"}";
        return;
    }
    std::shared_ptr<QueryCapitalForPlayer> task = std::make_shared<QueryCapitalForPlayer>(playerId);
    MysqlPool::getSingleton().syncQuery(task);
    Json::Value result;
    result["code"] = "00000000";
    if (task->getSucceed() && task->rows > 0) {
        result["gold"] = task->gold;
        result["deposit"] = task->deposit;
        result["diamond"] = task->diamond;
    }
    else {
        // 老账号无资产记录时兜底（不可用状态）
        result["gold"] = 0;
        result["deposit"] = 0;
        result["diamond"] = 0;
    }
    Json::FastWriter writer;
    res.body = writer.write(result);
}

void HttpApiHandler::handlePersonalData(const HttpRequest& req, HttpResponse& res) {
    // 2026-09-29：返回数据库真实个人资料
    ensureSchema();
    std::string playerId = parsePlayerIdFromToken(req);
    if (playerId.empty()) {
        res.statusCode = 401;
        res.body = "{\"code\":\"401\",\"msg\":\"未登录\"}";
        return;
    }
    std::shared_ptr<QueryPlayerByIdTask> ptask = std::make_shared<QueryPlayerByIdTask>(playerId);
    MysqlPool::getSingleton().syncQuery(ptask);
    if (!ptask->getSucceed() || ptask->rows == 0) {
        res.statusCode = 200;
        res.body = "{\"code\":\"1003\",\"msg\":\"玩家不存在\"}";
        return;
    }
    std::shared_ptr<QueryCapitalForPlayer> ctask = std::make_shared<QueryCapitalForPlayer>(playerId);
    MysqlPool::getSingleton().syncQuery(ctask);
    long long gold = 0, deposit = 0, diamond = 0;
    if (ctask->getSucceed() && ctask->rows > 0) {
        gold = ctask->gold;
        deposit = ctask->deposit;
        diamond = ctask->diamond;
    }
    Json::Value result;
    result["code"] = "00000000";
    result["playerId"] = playerId;
    result["nickname"] = ptask->nickname;
    result["sex"] = ptask->sex;
    result["avatar"] = ptask->avatar;
    result["phone"] = ptask->phone;
    result["gold"] = gold;
    result["deposit"] = deposit;
    result["diamond"] = diamond;
    result["loginDate"] = ptask->lastLoginTime;
    result["loginIp"] = "";
    Json::FastWriter writer;
    res.body = writer.write(result);
}

// ============ 2026-09-29 道具系统常量 ============
// type: 0记牌器(2钻,即用) 1四季花开(200) 2闯王来了(50) 3开卷有益(50) 4虎躯一震(50) 5盲盒(100,随机1-4)
static const char* ITEM_NAMES[6] = { "记牌器", "四季花开", "闯王来了", "开卷有益", "虎躯一震", "盲盒" };
static const long long ITEM_PRICES[6] = { 2, 200, 50, 50, 50, 100 };

void HttpApiHandler::handleItemBuy(const HttpRequest& req, HttpResponse& res) {
    ensureSchema();
    Json::Value root;
    Json::Reader reader;
    if (!reader.parse(req.body, root)) {
        res.statusCode = 400;
        res.body = "{\"code\":\"400\",\"msg\":\"Invalid JSON\"}";
        return;
    }
    int type = root.get("type", -1).asInt();
    if (type < 1 || type > 5) {
        res.statusCode = 400;
        res.body = "{\"code\":\"400\",\"msg\":\"无效道具\"}";
        return;
    }
    std::string playerId = parsePlayerIdFromToken(req);
    if (playerId.empty()) {
        res.statusCode = 401;
        res.body = "{\"code\":\"401\",\"msg\":\"未登录\"}";
        return;
    }
    long long price = ITEM_PRICES[type];
    // 盲盒当场随机(1-4)
    int finalType = type;
    if (type == 5) {
        finalType = 1 + (std::rand() % 4);
    }
    {
        // 条件扣钻
        std::stringstream ss;
        ss << "update `capital` set `diamond` = `diamond` - " << price
            << ", `version` = `version` + 1 where `player_id` = \"" << playerId << "\" and `diamond` >= " << price;
        MysqlCommonTask::Ptr utask = std::make_shared<MysqlCommonTask>(ss.str(), MysqlQueryTask::QueryType::Update);
        MysqlPool::getSingleton().syncQuery(utask);
        if (!utask->getSucceed() || utask->getAffectedRecords() == 0) {
            res.statusCode = 200;
            res.body = "{\"code\":\"1006\",\"msg\":\"钻石不足\"}";
            return;
        }
    }
    {
        std::stringstream ss;
        ss << "insert into `player_item`(`player_id`, `item_type`, `count`) values(\"" << playerId << "\"," << finalType << ",1) on duplicate key update `count` = `count` + 1";
        MysqlCommonTask::Ptr itask = std::make_shared<MysqlCommonTask>(ss.str(), MysqlQueryTask::QueryType::Insert);
        MysqlPool::getSingleton().syncQuery(itask);
        if (!itask->getSucceed()) {
            res.statusCode = 500;
            res.body = "{\"code\":\"500\",\"msg\":\"写入背包失败\"}";
            return;
        }
    }
    Json::Value result;
    result["code"] = "00000000";
    result["itemName"] = ITEM_NAMES[finalType];
    Json::FastWriter writer;
    res.body = writer.write(result);
    LOG_INFO(std::string("Item buy: ") + playerId + " type=" + std::to_string(finalType));
}

void HttpApiHandler::handleItemList(const HttpRequest& req, HttpResponse& res) {
    ensureSchema();
    std::string playerId = parsePlayerIdFromToken(req);
    if (playerId.empty()) {
        res.statusCode = 401;
        res.body = "{\"code\":\"401\",\"msg\":\"未登录\"}";
        return;
    }
    class QueryItemsTask : public MysqlQueryTask {
    public:
        QueryItemsTask(const std::string& pid) : _pid(pid) {}
        virtual QueryType buildQuery(std::string& sql) override {
            sql = "select `item_type`, `count` from `player_item` where `player_id` = \"" + _pid + "\" and `count` > 0";
            return QueryType::Select;
        }
        virtual int fetchResult(sql::ResultSet* rs) override {
            int n = 0;
            while (rs->next()) {
                types.push_back(rs->getInt(1));
                counts.push_back(rs->getInt(2));
                n++;
            }
            return n;
        }
        const std::string _pid;
        std::vector<int> types;
        std::vector<int> counts;
    };
    std::shared_ptr<QueryItemsTask> task = std::make_shared<QueryItemsTask>(playerId);
    MysqlPool::getSingleton().syncQuery(task);
    Json::Value result;
    result["code"] = "00000000";
    Json::Value items(Json::arrayValue);
    if (task->getSucceed()) {
        for (size_t i = 0; i < task->types.size(); i++) {
            Json::Value item;
            item["type"] = task->types[i];
            item["count"] = task->counts[i];
            item["name"] = ITEM_NAMES[task->types[i]];
            items.append(item);
        }
    }
    result["items"] = items;
    Json::FastWriter writer;
    res.body = writer.write(result);
}

void HttpApiHandler::handleItemUse(const HttpRequest& req, HttpResponse& res) {
    ensureSchema();
    Json::Value root;
    Json::Reader reader;
    if (!reader.parse(req.body, root)) {
        res.statusCode = 400;
        res.body = "{\"code\":\"400\",\"msg\":\"Invalid JSON\"}";
        return;
    }
    int type = root.get("type", -1).asInt();
    std::string playerId = parsePlayerIdFromToken(req);
    if (playerId.empty()) {
        res.statusCode = 401;
        res.body = "{\"code\":\"401\",\"msg\":\"未登录\"}";
        return;
    }
    if (type == 0) {
        // 记牌器解锁：扣2钻即用（客户端按局控制显示）
        std::stringstream ss;
        ss << "update `capital` set `diamond` = `diamond` - 2, `version` = `version` + 1 where `player_id` = \"" << playerId << "\" and `diamond` >= 2";
        MysqlCommonTask::Ptr utask = std::make_shared<MysqlCommonTask>(ss.str(), MysqlQueryTask::QueryType::Update);
        MysqlPool::getSingleton().syncQuery(utask);
        if (!utask->getSucceed() || utask->getAffectedRecords() == 0) {
            res.statusCode = 200;
            res.body = "{\"code\":\"1006\",\"msg\":\"钻石不足\"}";
            return;
        }
        res.body = "{\"code\":\"00000000\",\"unlocked\":true}";
        LOG_INFO(std::string("JPQ unlock: ") + playerId);
        return;
    }
    // 1-4 道具在牌局内通过 WS 消息使用
    res.statusCode = 200;
    res.body = "{\"code\":\"1008\",\"msg\":\"请在游戏中使用\"}";
}

void HttpApiHandler::handleBuyDiamond(const HttpRequest& req, HttpResponse& res, int index) {
    // 2026-09-29 商城：金币购买钻石
    ensureSchema();
    if (index < 1 || index > 6) {
        res.statusCode = 400;
        res.body = "{\"code\":\"400\",\"msg\":\"无效档位\"}";
        return;
    }
    static const long long DIAMONDS[6] = { 50, 100, 200, 300, 400, 500 };
    static const long long GOLDS[6] = { 1250, 2400, 4600, 6600, 8400, 10000 };
    long long diamond = DIAMONDS[index - 1];
    long long gold = GOLDS[index - 1];
    std::string playerId = parsePlayerIdFromToken(req);
    if (playerId.empty()) {
        res.statusCode = 401;
        res.body = "{\"code\":\"401\",\"msg\":\"未登录\"}";
        return;
    }
    std::shared_ptr<QueryCapitalForPlayer> task = std::make_shared<QueryCapitalForPlayer>(playerId);
    MysqlPool::getSingleton().syncQuery(task);
    if (!task->getSucceed() || task->rows == 0) {
        res.statusCode = 200;
        res.body = "{\"code\":\"1005\",\"msg\":\"玩家无资产记录\"}";
        return;
    }
    if (task->gold < gold) {
        res.statusCode = 200;
        res.body = "{\"code\":\"1006\",\"msg\":\"金币不足\"}";
        return;
    }
    {
        // 条件更新（gold>=cost）防并发负余额
        std::stringstream ss;
        ss << "update `capital` set `gold` = `gold` - " << gold
            << ", `diamond` = `diamond` + " << diamond
            << ", `version` = `version` + 1 where `player_id` = \"" << playerId << "\" and `gold` >= " << gold;
        MysqlCommonTask::Ptr utask = std::make_shared<MysqlCommonTask>(ss.str(), MysqlQueryTask::QueryType::Update);
        MysqlPool::getSingleton().syncQuery(utask);
        if (!utask->getSucceed() || utask->getAffectedRecords() == 0) {
            res.statusCode = 200;
            res.body = "{\"code\":\"1006\",\"msg\":\"金币不足\"}";
            return;
        }
    }
    std::shared_ptr<QueryCapitalForPlayer> ctask = std::make_shared<QueryCapitalForPlayer>(playerId);
    MysqlPool::getSingleton().syncQuery(ctask);
    Json::Value result;
    result["code"] = "00000000";
    if (ctask->getSucceed() && ctask->rows > 0) {
        result["gold"] = ctask->gold;
        result["diamond"] = ctask->diamond;
    }
    Json::FastWriter writer;
    res.body = writer.write(result);
    LOG_INFO(std::string("Buy diamond: ") + playerId + " idx=" + std::to_string(index));
}

std::string HttpApiHandler::generateGuestId() {
    static std::random_device rd;
    static std::mt19937 gen(rd());
    static std::uniform_int_distribution<> dis(0, 35);

    const char* chars = "0123456789abcdefghijklmnopqrstuvwxyz";
    std::string id = "guest_";
    for (int i = 0; i < 16; i++) {
        id += chars[dis(gen)];
    }
    return id;
}

std::string HttpApiHandler::generateRoomId() {
    static std::random_device rd;
    static std::mt19937 gen(rd());
    static std::uniform_int_distribution<> dis(100000, 999999);

    return std::to_string(dis(gen));
}

} // namespace NiuMa
