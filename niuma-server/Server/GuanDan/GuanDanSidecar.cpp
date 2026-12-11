// GuanDanSidecar.cpp
// 掼蛋 AI 旁车客户端实现

#include "GuanDanSidecar.h"
#include "Base/Log.h"
#include "GuanDanAvatar.h"
#include "GuanDanRule.h"
#include "Network/HttpClient.h"
#include "jsoncpp/include/json/json.h"

#include <sstream>
#include <cstdlib>
#include <algorithm>

namespace NiuMa
{
	const char* GuanDanSidecar::HOST = "127.0.0.1";
	const int GuanDanSidecar::PORT = 8800;

	bool GuanDanSidecar::isEnabled() {
		// 环境变量开关，默认启用
		const char* env = getenv("GUANDAN_SIDECAR");
		if (env == nullptr)
			return true;
		std::string s(env);
		return (s != "0" && s != "false" && s != "off");
	}

	std::string GuanDanSidecar::cardToString(int point, int suit) {
		// 王
		if (suit == static_cast<int>(PokerSuit::Little))
			return "SB";	// 小王
		if (suit == static_cast<int>(PokerSuit::Big))
			return "HR";	// 大王
		// 花色
		std::string s;
		if (suit == static_cast<int>(PokerSuit::Spade))
			s = "S";
		else if (suit == static_cast<int>(PokerSuit::Heart))
			s = "H";
		else if (suit == static_cast<int>(PokerSuit::Club))
			s = "C";
		else if (suit == static_cast<int>(PokerSuit::Diamond))
			s = "D";
		else
			s = "?";
		return s + pointToString(point);
	}

	std::string GuanDanSidecar::pointToString(int point) {
		switch (point) {
		case static_cast<int>(PokerPoint::Ace): return "A";
		case static_cast<int>(PokerPoint::Two): return "2";
		case static_cast<int>(PokerPoint::Three): return "3";
		case static_cast<int>(PokerPoint::Four): return "4";
		case static_cast<int>(PokerPoint::Five): return "5";
		case static_cast<int>(PokerPoint::Six): return "6";
		case static_cast<int>(PokerPoint::Seven): return "7";
		case static_cast<int>(PokerPoint::Eight): return "8";
		case static_cast<int>(PokerPoint::Nine): return "9";
		case static_cast<int>(PokerPoint::Ten): return "T";
		case static_cast<int>(PokerPoint::Jack): return "J";
		case static_cast<int>(PokerPoint::Queen): return "Q";
		case static_cast<int>(PokerPoint::King): return "K";
		case static_cast<int>(PokerPoint::Joker): return "B";	// 不会走到这里（王按花色区分）
		default: return "?";
		}
	}

	int GuanDanSidecar::stringToPoint(const std::string& p) {
		if (p == "A") return static_cast<int>(PokerPoint::Ace);
		if (p == "2") return static_cast<int>(PokerPoint::Two);
		if (p == "3") return static_cast<int>(PokerPoint::Three);
		if (p == "4") return static_cast<int>(PokerPoint::Four);
		if (p == "5") return static_cast<int>(PokerPoint::Five);
		if (p == "6") return static_cast<int>(PokerPoint::Six);
		if (p == "7") return static_cast<int>(PokerPoint::Seven);
		if (p == "8") return static_cast<int>(PokerPoint::Eight);
		if (p == "9") return static_cast<int>(PokerPoint::Nine);
		if (p == "T") return static_cast<int>(PokerPoint::Ten);
		if (p == "J") return static_cast<int>(PokerPoint::Jack);
		if (p == "Q") return static_cast<int>(PokerPoint::Queen);
		if (p == "K") return static_cast<int>(PokerPoint::King);
		if (p == "B" || p == "R") return static_cast<int>(PokerPoint::Joker);
		return static_cast<int>(PokerPoint::Invalid);
	}

	bool GuanDanSidecar::stringToCard(const std::string& s, int& point, int& suit) {
		if (s.length() != 2)
			return false;
		char c0 = s[0];
		char c1 = s[1];
		// 王
		if (c0 == 'S' && c1 == 'B') { point = static_cast<int>(PokerPoint::Joker); suit = static_cast<int>(PokerSuit::Little); return true; }
		if (c0 == 'H' && c1 == 'R') { point = static_cast<int>(PokerPoint::Joker); suit = static_cast<int>(PokerSuit::Big); return true; }
		// 花色
		if (c0 == 'S') suit = static_cast<int>(PokerSuit::Spade);
		else if (c0 == 'H') suit = static_cast<int>(PokerSuit::Heart);
		else if (c0 == 'C') suit = static_cast<int>(PokerSuit::Club);
		else if (c0 == 'D') suit = static_cast<int>(PokerSuit::Diamond);
		else return false;
		// 点数
		std::string p(1, c1);
		point = stringToPoint(p);
		return (point != static_cast<int>(PokerPoint::Invalid));
	}

	std::string GuanDanSidecar::genreToString(int genre) {
		switch (genre) {
		case static_cast<int>(GuanDanGenre::Single): return "Single";
		case static_cast<int>(GuanDanGenre::Pair1): return "Pair";
		case static_cast<int>(GuanDanGenre::Triple1): return "Trips";
		case static_cast<int>(GuanDanGenre::ThreeWith2): return "ThreeWithTwo";
		case static_cast<int>(GuanDanGenre::Pair3): return "ThreePair";
		case static_cast<int>(GuanDanGenre::Triple2): return "TwoTrips";
		case static_cast<int>(GuanDanGenre::Straight): return "Straight";
		case static_cast<int>(GuanDanGenre::StraightFlush): return "StraightFlush";
		case static_cast<int>(GuanDanGenre::Bomb4):
		case static_cast<int>(GuanDanGenre::Bomb5):
		case static_cast<int>(GuanDanGenre::Bomb6):
		case static_cast<int>(GuanDanGenre::Bomb7):
		case static_cast<int>(GuanDanGenre::Bomb8):
		case static_cast<int>(GuanDanGenre::Bomb9):
		case static_cast<int>(GuanDanGenre::Bomb10):
		case static_cast<int>(GuanDanGenre::BombJoker): return "Bomb";
		default: return "";
		}
	}

	std::string GuanDanSidecar::actionToJson(const std::string& type, const std::string& point, const std::vector<std::string>& cards) {
		Json::Value arr(Json::arrayValue);
		arr.append(type);
		if (type != "PASS") {
			arr.append(point);
			Json::Value cardArr(Json::arrayValue);
			for (const std::string& c : cards)
				cardArr.append(c);
			arr.append(cardArr);
		}
		// 协议要求 PASS 为三元素 ["PASS","PASS","PASS"]
		if (type == "PASS") {
			arr.append("PASS");
			arr.append("PASS");
		}
		Json::FastWriter writer;
		return writer.write(arr);
	}

	std::string GuanDanSidecar::actionListToJson(const std::vector<std::string>& actions) {
		Json::Value arr(Json::arrayValue);
		for (const std::string& a : actions) {
			Json::Value v;
			Json::Reader reader;
			if (reader.parse(a, v))
				arr.append(v);
		}
		Json::FastWriter writer;
		return writer.write(arr);
	}

	void GuanDanSidecar::buildActPlay(const std::string& roomId, int seat,
		const std::vector<std::string>& handCards,
		const std::vector<int>& rests,
		const std::vector<std::vector<std::string> >& playAreas,
		const std::string& selfRank, const std::string& oppoRank, const std::string& curRank,
		int curPos, const std::string& curAction,
		int greaterPos, const std::string& greaterAction,
		const std::string& actionList, const std::string& peekContext, std::string& json) {
		Json::Value msg(Json::objectValue);
		msg["type"] = "act";
		msg["stage"] = "play";
		// 手牌
		Json::Value hc(Json::arrayValue);
		for (const std::string& c : handCards)
			hc.append(c);
		msg["handCards"] = hc;
		// 公共信息
		Json::Value pi(Json::arrayValue);
		for (int i = 0; i < 4; i++) {
			Json::Value p(Json::objectValue);
			p["rest"] = (i < static_cast<int>(rests.size())) ? rests[i] : 0;
			if (i < static_cast<int>(playAreas.size()) && !playAreas[i].empty()) {
				Json::Value pa(Json::arrayValue);
				for (const std::string& c : playAreas[i])
					pa.append(c);
				p["playArea"] = pa;
			}
			else {
				p["playArea"] = Json::nullValue;
			}
			pi.append(p);
		}
		msg["publicInfo"] = pi;
		msg["selfRank"] = selfRank;
		msg["oppoRank"] = oppoRank;
		msg["curRank"] = curRank;
		msg["curPos"] = curPos;
		if (curAction.empty()) {
			msg["curAction"] = Json::nullValue;
		}
		else {
			Json::Value v;
			Json::Reader reader;
			if (reader.parse(curAction, v))
				msg["curAction"] = v;
			else
				msg["curAction"] = Json::nullValue;
		}
		msg["greaterPos"] = greaterPos;
		if (greaterAction.empty()) {
			msg["greaterAction"] = Json::nullValue;
		}
		else {
			Json::Value v;
			Json::Reader reader;
			if (reader.parse(greaterAction, v))
				msg["greaterAction"] = v;
			else
				msg["greaterAction"] = Json::nullValue;
		}
		// actionList
		{
			Json::Value v;
			Json::Reader reader;
			if (reader.parse(actionList, v))
				msg["actionList"] = v;
			else
				msg["actionList"] = Json::arrayValue;
		}
		// 2026-12-11 peek 方案上下文：全桌手牌 / 本局出牌记录 / 进贡记录 / 机器人座位（可为空）
		if (!peekContext.empty()) {
			Json::Value v;
			Json::Reader reader;
			if (reader.parse(peekContext, v) && v.isObject()) {
				msg["allHands"] = v["allHands"];
				msg["plays"] = v["plays"];
				msg["tribute"] = v["tribute"];
				msg["robots"] = v["robots"];
			}
		}
		msg["indexRange"] = 0;	// play 阶段不使用，占位
		Json::FastWriter writer;
		json = writer.write(msg);
	}

	void GuanDanSidecar::buildNotifyPlay(const std::string& roomId, int seat,
		int curPos, const std::string& curAction,
		int greaterPos, const std::string& greaterAction,
		const std::vector<int>& rests, std::string& json) {
		Json::Value msg(Json::objectValue);
		msg["type"] = "notify";
		msg["stage"] = "play";
		msg["curPos"] = curPos;
		// 各家剩余牌数（供旁车检测「出完」/接风/动态圈终阈值）
		Json::Value restArr(Json::arrayValue);
		for (int i = 0; i < 4; i++)
			restArr.append(i < static_cast<int>(rests.size()) ? rests[i] : 0);
		msg["rest"] = restArr;
		if (curAction.empty()) {
			msg["curAction"] = Json::nullValue;
		}
		else {
			Json::Value v;
			Json::Reader reader;
			if (reader.parse(curAction, v))
				msg["curAction"] = v;
			else
				msg["curAction"] = Json::nullValue;
		}
		msg["greaterPos"] = greaterPos;
		if (greaterAction.empty()) {
			msg["greaterAction"] = Json::nullValue;
		}
		else {
			Json::Value v;
			Json::Reader reader;
			if (reader.parse(greaterAction, v))
				msg["greaterAction"] = v;
			else
				msg["greaterAction"] = Json::nullValue;
		}
		Json::FastWriter writer;
		json = writer.write(msg);
	}

	void GuanDanSidecar::buildBeginning(const std::string& roomId, int seat,
		const std::vector<std::string>& handCards,
		const std::string& selfRank, const std::string& oppoRank, const std::string& curRank,
		std::string& json) {
		Json::Value msg(Json::objectValue);
		msg["type"] = "notify";
		msg["stage"] = "beginning";
		Json::Value hc(Json::arrayValue);
		for (const std::string& c : handCards)
			hc.append(c);
		msg["handCards"] = hc;
		msg["myPos"] = seat;
		msg["selfRank"] = selfRank;
		msg["oppoRank"] = oppoRank;
		msg["curRank"] = curRank;
		Json::FastWriter writer;
		json = writer.write(msg);
	}

	void GuanDanSidecar::buildTribute(const std::string& roomId, int seat,
		const std::string& recordsJson, std::string& json) {
		Json::Value msg(Json::objectValue);
		msg["type"] = "notify";
		msg["stage"] = "tribute";
		Json::Value recs;
		Json::Reader reader;
		if (reader.parse(recordsJson, recs))
			msg["records"] = recs;
		else
			msg["records"] = Json::arrayValue;
		Json::FastWriter writer;
		json = writer.write(msg);
	}

	void GuanDanSidecar::buildEpisodeOver(const std::string& roomId, int seat,
		const std::vector<int>& order, const std::string& curRank, std::string& json) {
		Json::Value msg(Json::objectValue);
		msg["type"] = "notify";
		msg["stage"] = "episodeOver";
		Json::Value ord(Json::arrayValue);
		for (int s : order)
			ord.append(s);
		msg["order"] = ord;
		msg["curRank"] = curRank;
		msg["restCards"] = Json::arrayValue;
		Json::FastWriter writer;
		json = writer.write(msg);
	}

	bool GuanDanSidecar::predict(const std::string& roomId, int seat, const std::string& json, int& actIndex) {
		// 构造请求体 {"room_id": "...", "seat": 0, "msg": {...}}
		Json::Value req(Json::objectValue);
		req["room_id"] = roomId;
		req["seat"] = seat;
		Json::Value msg;
		Json::Reader reader;
		if (!reader.parse(json, msg))
			return false;
		req["msg"] = msg;
		Json::FastWriter writer;
		std::string request = writer.write(req);

		std::string response;
		// 预测超时（秒）：环境变量 GUANDAN_SIDECAR_TIMEOUT，默认 2；peek 方案由 guandan.sh 调大
		int timeoutSec = 2;
		const char* envTimeout = getenv("GUANDAN_SIDECAR_TIMEOUT");
		if (envTimeout != nullptr)
			timeoutSec = std::max(1, atoi(envTimeout));
		if (!HttpClient::post(HOST, PORT, "/predict", request, response, timeoutSec)) {
			LOG_ERROR("GuanDanSidecar: predict HTTP failed");
			return false;
		}
		Json::Value root;
		Json::Reader reader2;
		if (!reader2.parse(response, root)) {
			LOG_ERROR("GuanDanSidecar: predict response parse failed: " + response);
			return false;
		}
		if (root.isMember("error")) {
			LOG_ERROR("GuanDanSidecar: predict error: " + root["error"].asString());
			return false;
		}
		if (!root.isMember("actIndex")) {
			// 纯 notify 响应
			return false;
		}
		actIndex = root["actIndex"].asInt();
		return true;
	}

	void GuanDanSidecar::notify(const std::string& roomId, int seat, const std::string& json) {
		Json::Value req(Json::objectValue);
		req["room_id"] = roomId;
		req["seat"] = seat;
		Json::Value msg;
		Json::Reader reader;
		if (!reader.parse(json, msg))
			return;
		req["msg"] = msg;
		Json::FastWriter writer;
		std::string request = writer.write(req);
		std::string response;
		HttpClient::post(HOST, PORT, "/predict", request, response, 1);
	}
}
