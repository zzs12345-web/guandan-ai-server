# -*- coding: utf-8 -*-
"""端到端：真人模拟座位 0 打 2 局（含进贡/还贡/重新准备），验证 peek 在有进贡的局里也生效。
用法: python e2e_tribute.py [秒数]"""
import sys, time, uuid
sys.path.insert(0, '/home/zhouzs/niuma-danlm/sidecar')
from sidecar_e2e import http_post, ws_encode, ws_decode, sign_msg
import websocket

LIMIT = int(sys.argv[1]) if len(sys.argv) > 1 else 420
uname = "e2et_" + uuid.uuid4().hex[:8]
http_post("/player/register", {"name": uname, "password": "e2e_pwd_2026", "nickname": "联调测试", "sex": 1})
res = http_post("/player/login", {"name": uname, "password": "e2e_pwd_2026"})
pid, token = res["playerId"], res["token"]
venue = http_post("/player/game/enter/district?districtId=2", token=token)["venueId"]
print("[venue]", venue, "player", pid, flush=True)
ws = websocket.create_connection('ws://127.0.0.1:9098/ws/', timeout=5)
ws.send_binary(ws_encode('MsgPlayerConnect', sign_msg(pid, {})))
ws.send_binary(ws_encode('MsgEnterVenue', sign_msg(pid, {'venueId': venue, 'gameType': 1030})))
time.sleep(0.3)
ws.send_binary(ws_encode('MsgPlayerReady', sign_msg(pid, {'venueId': venue})))
hand, rounds, tried = [], 0, set()
last_hb = time.time()
end = time.time() + LIMIT
while time.time() < end:
    try:
        ws.settimeout(2)
        raw = ws.recv()
    except websocket.WebSocketTimeoutException:
        pass
    except Exception as e:
        print('[err]', e, flush=True); break
    else:
        if not raw:
            continue
        t, m = ws_decode(raw)
        if t == 'MsgHeartbeatResp':
            continue
        if t == 'MsgGuanDanHandCard':
            hand = m.get('cards', []); tried = set()
            print('[hand]', len(hand), flush=True); continue
        if t == 'MsgGuanDanResult':
            rounds += 1
            print('[round %d done]' % rounds, str(m.get('finishedSeats')), flush=True)
            ws.send_binary(ws_encode('MsgPlayerReady', sign_msg(pid, {'venueId': venue})))
            if rounds >= 2:
                break
            continue
        if t == 'MsgWaitPresentTribute':
            s1, s2 = m.get('seat1', -1), m.get('seat2', -1)
            if 0 in (s1, s2):
                order = sorted([c for c in hand if c['id'] not in tried], key=lambda c: (c['point'], c['suit']), reverse=True)
                if order:
                    c = order[0]; tried.add(c['id'])
                    ws.send_binary(ws_encode('MsgPresentTribute', sign_msg(pid, {'venueId': venue, 'cardId': c['id']})))
            continue
        if t == 'MsgPresentTributeResult':
            if not m.get('success'):
                print('[tribute rejected]', m.get('errMsg'), flush=True)
            continue
        if t == 'MsgWaitRefundTribute':
            s1, s2 = m.get('seat1', -1), m.get('seat2', -1)
            if 0 in (s1, s2):
                order = sorted([c for c in hand if c['id'] not in tried and c['point'] <= 10], key=lambda c: (c['point'], c['suit']))
                if order:
                    c = order[0]; tried.add(c['id'])
                    ws.send_binary(ws_encode('MsgRefundTribute', sign_msg(pid, {'venueId': venue, 'cardId': c['id']})))
            continue
        if t == 'MsgRefundTributeResult':
            if not m.get('success'):
                print('[refund rejected]', m.get('errMsg'), flush=True)
            continue
        if t == 'MsgGuanDanWaitPlayCard' and m.get('seat') == 0:
            ids = [c['id'] for c in hand]
            if m.get('firstPlay'):
                low = sorted([c for c in hand if c['point'] < 15], key=lambda c: (c['point'], c['suit']))
                c = (low or hand)[0]
                ws.send_binary(ws_encode('MsgGuanDanDoPlayCard', sign_msg(pid, {'venueId': venue, 'pass': False, 'cardIds': [c['id']]})))
                hand = [x for x in hand if x['id'] != c['id']]
            else:
                ws.send_binary(ws_encode('MsgGuanDanDoPlayCard', sign_msg(pid, {'venueId': venue, 'pass': True, 'cardIds': []})))
    if time.time() - last_hb > 10:
        ws.send_binary(ws_encode('MsgHeartbeat', sign_msg(pid, {'venueId': venue}))); last_hb = time.time()
print('[done] rounds=%d' % rounds, flush=True)
try:
    ws.send_binary(ws_encode('MsgLeaveVenue', sign_msg(pid, {'venueId': venue}))); time.sleep(0.5)
except Exception:
    pass
