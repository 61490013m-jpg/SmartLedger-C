#!/usr/bin/env python3
"""批次刪除＋時間戳＋匯入預覽 煙霧測試（獨立埠、臨時資料目錄）。"""
import json
import os
import subprocess
import sys
import tempfile
import time
import urllib.error
import urllib.request

BASE_DIR = os.path.dirname(os.path.dirname(os.path.abspath(__file__)))
PORT = 8123
BASE = f"http://127.0.0.1:{PORT}"


def req(method, path, body=None, cookie=None):
    data = json.dumps(body).encode() if body is not None else None
    r = urllib.request.Request(BASE + path, data=data, method=method)
    r.add_header("Content-Type", "application/json")
    if cookie:
        r.add_header("Cookie", cookie)
    try:
        with urllib.request.urlopen(r, timeout=10) as resp:
            return resp.status, json.loads(resp.read().decode()), resp.headers.get("Set-Cookie")
    except urllib.error.HTTPError as e:
        raw = e.read().decode()
        try:
            return e.code, json.loads(raw), e.headers.get("Set-Cookie")
        except json.JSONDecodeError:
            return e.code, {"raw": raw[:120]}, e.headers.get("Set-Cookie")


def main():
    tmpdir = tempfile.mkdtemp(prefix="smartledger_smoke_")
    env = dict(os.environ, SMARTLEDGER_DATA_DIR=tmpdir, PORT=str(PORT))
    proc = subprocess.Popen(
        [sys.executable, os.path.join(BASE_DIR, "web", "server.py")],
        env=env, stdout=subprocess.DEVNULL, stderr=subprocess.PIPE,
    )
    ok = True
    try:
        time.sleep(1.5)

        # 1. 註冊（註冊成功即登入）
        status, body, set_cookie = req("POST", "/api/register",
                                       {"username": "smoketest", "password": "123456",
                                        "confirm": "123456", "name": "煙霧"})
        cookie = set_cookie.split(";")[0] if set_cookie else ""
        print(f"[1] register -> {status} {body if status not in (200, 201) else 'OK'}")
        assert status in (200, 201) and cookie, f"註冊失敗: {status} {body}"

        # 2. 建立兩筆帳目，檢查時間戳
        s, b, _ = req("POST", "/api/records",
                      {"date": "2026-12-01", "type": 0, "category": "飲食", "amount": 100,
                       "payment": "現金", "currency": "TWD", "note": "測試A"}, cookie)
        assert s in (200, 201) and b["record"]["created_at"] and b["record"]["updated_at"], f"建立失敗: {s} {b}"
        s, b2, _ = req("POST", "/api/records",
                       {"date": "2026-12-02", "type": 1, "category": "薪資", "amount": 5000,
                        "payment": "銀行", "currency": "TWD", "note": "測試B"}, cookie)
        assert s in (200, 201)
        r1 = b["record"]
        print(f"[2] 建立帳目 OK: id={r1['id']} created_at={r1['created_at']} updated_at={r1['updated_at']}")

        # 3. PUT 更新 -> updated_at 改變
        time.sleep(1.1)
        s, b, _ = req("PUT", f"/api/records/{r1['id']}",
                      {"date": "2026-12-01", "type": 0, "category": "飲食", "amount": 120,
                       "payment": "現金", "currency": "TWD", "note": "測試A改"}, cookie)
        assert s == 200 and b["record"]["updated_at"] != r1["updated_at"], f"更新失敗: {s} {b}"
        assert b["record"]["created_at"] == r1["created_at"], "created_at 不應變動"
        print(f"[3] PUT 更新 OK: updated_at {r1['updated_at']} -> {b['record']['updated_at']}")

        # 4. 批次刪除
        s, b, _ = req("DELETE", "/api/records", {"ids": [r1["id"], b2["record"]["id"]]}, cookie)
        assert s == 200 and b["deleted"] == 2, f"批次刪除失敗: {s} {b}"
        s, lst, _ = req("GET", "/api/records", None, cookie)
        assert s == 200 and lst == [], f"刪除後仍有資料: {lst}"
        print("[4] 批次刪除 OK: deleted=2, 列表已清空")

        # 5. 批次刪除不存在 ID -> 404
        s, b, _ = req("DELETE", "/api/records", {"ids": [999]}, cookie)
        assert s == 404, f"應回 404: {s} {b}"
        print("[5] 刪除不存在 ID -> 404 OK")

        # 6. 匯入預覽（天天記帳格式）仍正常
        csv_text = ("id,date,type,category,amount,note,payment,currency,photo\n"
                    "1,2026-12-24,0,餐飲,100,午餐,現金,TWD,\n"
                    "2,2026-12-25,1,薪資,5000,薪水,銀行,TWD,\n")
        s, b, _ = req("POST", "/api/records/import/preview", {"csv": csv_text}, cookie)
        assert s == 200 and b["valid_count"] == 2, f"匯入預覽失敗: {s} {b}"
        print("[6] 匯入預覽 OK: valid_count=2")

        # 7. 未登入批次刪除 -> 401
        s, b, _ = req("DELETE", "/api/records", {"ids": [1]})
        assert s == 401, f"未登入應 401: {s} {b}"
        print("[7] 未登入 Gate OK")

        print("\n全部通過 ✅")
    except AssertionError as e:
        ok = False
        print(f"\n失敗 ❌: {e}")
    finally:
        proc.terminate()
        try:
            proc.wait(timeout=5)
        except subprocess.TimeoutExpired:
            proc.kill()
        import shutil
        shutil.rmtree(tmpdir, ignore_errors=True)
    return 0 if ok else 1


if __name__ == "__main__":
    sys.exit(main())
