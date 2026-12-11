// GuanDanSidecar.h
// 掼蛋 AI 旁车客户端：C++ 服务端 <-> Python 冠军 bot 的翻译层
//
// 职责：
// 1. C++ PokerCard <-> OpenGuanDan 牌面字符串翻译（如 "S3"/"HR"/"SB"）
// 2. 构造 OpenGuanDan 协议消息（act play / notify play / beginning / episodeOver）
// 3. 调用旁车 HTTP 服务获取 actIndex
// 4. actIndex 翻译回 C++ 出牌动作

#ifndef _NIU_MA_GUAN_DAN_SIDECAR_H_
#define _NIU_MA_GUAN_DAN_SIDECAR_H_

#include <string>
#include <vector>
#include <memory>
#include "PokerCard.h"
#include "PokerGenre.h"

namespace NiuMa
{
	class GuanDanAvatar;

	/**
	 * OpenGuanDan 协议牌面字符串格式：
	 * 花色 S/H/C/D + 点数 A,2,3,4,5,6,7,8,9,T,J,Q,K
	 * 小王 = "SB"（花色S + 点数B），大王 = "HR"（花色H + 点数R）
	 */
	class GuanDanSidecar
	{
	public:
		GuanDanSidecar();
		~GuanDanSidecar();

		// 旁车服务地址（默认 127.0.0.1:8800）
		static const char* HOST;
		static const int PORT;

		// 旁车是否可用（配置开关）
		static bool isEnabled();

	public:
		// ---------- 牌面翻译 ----------

		/**
		 * C++ 牌 -> OpenGuanDan 牌面字符串
		 * @param point 牌值
		 * @param suit 花色
		 * @return 如 "S3"、"HR"、"SB"
		 */
		static std::string cardToString(int point, int suit);

		/**
		 * 牌值转 OpenGuanDan 点数（纯点数，不带花色）
		 * @param point C++ 牌值
		 * @return 如 "3"、"K"、"A"、"B"、"R"
		 */
		static std::string pointToString(int point);

		/**
		 * OpenGuanDan 点数转 C++ 牌值
		 */
		static int stringToPoint(const std::string& p);

		/**
		 * OpenGuanDan 牌面字符串转 C++ 牌值/花色
		 * @return 成功返回 true
		 */
		static bool stringToCard(const std::string& s, int& point, int& suit);

		// ---------- 牌型翻译 ----------

		/**
		 * C++ 牌型 -> OpenGuanDan 牌型名
		 * @param genre C++ GuanDanGenre
		 * @return "Single"/"Pair"/"Trips"/"ThreeWithTwo"/"ThreePair"/"TwoTrips"/"Straight"/"StraightFlush"/"Bomb"
		 */
		static std::string genreToString(int genre);

	public:
		// ---------- 协议消息构造 ----------

		/**
		 * 构造 act play 消息（轮到该座位出牌时的决策请求）
		 * @param roomId 房间号（用于旁车 session 隔离）
		 * @param seat 当前出牌座位（0-3）
		 * @param avatar 当前玩家
		 * @param handCards 手牌（OpenGuanDan 牌面，已排序）
		 * @param rests 4个座位剩余牌数
		 * @param playAreas 4个座位当前轮出的牌（可为空）
		 * @param selfRank 我方级牌
		 * @param oppoRank 对方级牌
		 * @param curRank 当前级牌
		 * @param curPos 当前动作玩家座位（-1表示无）
		 * @param curAction 当前动作 [type, point, cards] 或 null
		 * @param greaterPos 最大动作玩家座位（-1表示无）
		 * @param greaterAction 最大动作
		 * @param actionList 合法动作列表
		 * @param json 输出 JSON
		 */
		static void buildActPlay(const std::string& roomId, int seat,
			const std::vector<std::string>& handCards,
			const std::vector<int>& rests,
			const std::vector<std::vector<std::string> >& playAreas,
			const std::string& selfRank, const std::string& oppoRank, const std::string& curRank,
			int curPos, const std::string& curAction,
			int greaterPos, const std::string& greaterAction,
			const std::string& actionList, const std::string& peekContext, std::string& json);

		/**
		 * 构造 notify play 消息（其他玩家出牌通知）
		 */
		static void buildNotifyPlay(const std::string& roomId, int seat,
			int curPos, const std::string& curAction,
			int greaterPos, const std::string& greaterAction,
			const std::vector<int>& rests, std::string& json);

		/**
		 * 构造 beginning 消息（开局通知）
		 */
		static void buildBeginning(const std::string& roomId, int seat,
			const std::vector<std::string>& handCards,
			const std::string& selfRank, const std::string& oppoRank, const std::string& curRank,
			std::string& json);

		/**
		 * 构造进贡/还贡通知（进贡完成后、出牌前）。recordsJson 为记录数组，
		 * 前半 give 后半 back，每条 {giver, receiver, card}。
		 */
		static void buildTribute(const std::string& roomId, int seat,
			const std::string& recordsJson, std::string& json);

		/**
		 * 构造 episodeOver 消息（小局结束，重置状态）
		 */
		static void buildEpisodeOver(const std::string& roomId, int seat,
			const std::vector<int>& order, const std::string& curRank, std::string& json);

	public:
		// ---------- 动作序列化 ----------

		/**
		 * 将动作序列化为协议 JSON 字符串
		 * @param type 牌型名（如 "Single"），PASS 时传 "PASS"
		 * @param point 点数（如 "3"）
		 * @param cards 牌面列表
		 */
		static std::string actionToJson(const std::string& type, const std::string& point, const std::vector<std::string>& cards);

		/**
		 * 构造 actionList JSON 数组字符串
		 * @param actions 每个元素是 actionToJson 的结果
		 */
		static std::string actionListToJson(const std::vector<std::string>& actions);

	public:
		// ---------- 旁车调用 ----------

		/**
		 * 发送 act play 消息到旁车，获取决策
		 * @param roomId 房间号（旁车 session 隔离）
		 * @param seat 座位号
		 * @param json act play 消息 JSON（msg 部分）
		 * @param actIndex 输出决策索引（0 = PASS）
		 * @return 成功返回 true
		 */
		static bool predict(const std::string& roomId, int seat, const std::string& json, int& actIndex);

		/**
		 * 发送 notify 消息（fire-and-forget，失败静默）
		 * @param roomId 房间号
		 * @param seat 座位号
		 * @param json notify 消息 JSON（msg 部分）
		 */
		static void notify(const std::string& roomId, int seat, const std::string& json);
	};
}

#endif // _NIU_MA_GUAN_DAN_SIDECAR_H_
