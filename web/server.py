#!/usr/bin/env python3
"""
SmartLedger-C Web 前端伺服器。

使用 Python 內建的 http.server，不需要額外安裝任何套件。
帳目資料存於 data/records.csv（純 Python 讀寫，無外部 binary 依賴）。

啟動方式：
    python3 web/server.py
    然後瀏覽器打開 http://localhost:8080
"""

import base64
import csv
import hashlib
import hmac
import io
import json
import os
import random
import re
import secrets
import shutil
import sys
import time
import urllib.error
import urllib.request
from datetime import date, datetime
from http.server import BaseHTTPRequestHandler, HTTPServer
from urllib.parse import urlparse, parse_qs, quote

import split_store  # 分帳（群組共同支出）資料模組，與個人記帳完全獨立

# 路徑設定：web/server.py 的上層是專案根目錄
# DATA_DIR／PORT 可用環境變數覆寫（部署到雲端時指向可持久化的磁碟區，
# 例：Hugging Face Spaces 的 /data）。
BASE_DIR = os.path.dirname(os.path.dirname(os.path.abspath(__file__)))
DATA_DIR = os.environ.get("SMARTLEDGER_DATA_DIR") or os.path.join(BASE_DIR, "data")
CSV_PATH = os.path.join(DATA_DIR, "records.csv")   # 舊共用帳目檔（僅作移轉來源）
WEB_DIR = os.path.join(BASE_DIR, "web")

# 需求⑥：帳目照片存於 data/photos/（已 gitignore），CSV 的 photo 欄僅記檔名
PHOTO_DIR = os.path.join(DATA_DIR, "photos")
MAX_PHOTO_BYTES = 5 * 1024 * 1024  # 單張上限 5MB
# 允許的圖片 MIME → 副檔名（C 版 photo 欄限 63 字元，檔名須短）
PHOTO_MIME_EXT = {
    "image/jpeg": "jpg",
    "image/png": "png",
    "image/webp": "webp",
}

PORT = int(os.environ.get("PORT", "8080"))

# 與 C 版 ui.c 的分類選單一致
DEFAULT_CATEGORIES = ["飲食", "交通", "娛樂", "居住", "醫療", "購物", "薪資", "其他"]

# 與 C 版共用的自訂分類檔（data/categories.txt，一行一個分類）
CATEGORIES_PATH = os.path.join(DATA_DIR, "categories.txt")
MAX_CATEGORIES = 32

# 分類圖示（emoji）：Web 版專用檔 data/category_icons.json，
# C 版不會讀取此檔，不影響 categories.txt 的互通性。
CATEGORY_ICONS_PATH = os.path.join(DATA_DIR, "category_icons.json")

# 8 個預設分類的預設圖示（前端亦有一份相同對照作為 fallback）
DEFAULT_CATEGORY_ICONS = {
    "飲食": "🍜", "交通": "🚌", "娛樂": "🎮", "居住": "🏠",
    "醫療": "💊", "購物": "🛍️", "薪資": "💰", "其他": "📌",
}

# AI 設定檔：優先順序 使用者自備（需求⑤）> 環境變數 > web/ai_config.json（已 gitignore）
AI_CONFIG_JSON = os.path.join(WEB_DIR, "ai_config.json")
AI_TIMEOUT_DEFAULT = 60  # 推理模型需較長等待

# 需求⑤：使用者自備 AI 設定（端點／金鑰／模型），依登入帳號存於
# data/user_ai/<username>.json（已 gitignore，金鑰不會進版本庫）。
USER_AI_DIR = os.path.join(DATA_DIR, "user_ai")

# 自助註冊使用者存於 data/users.json（已 gitignore；密碼以 PBKDF2 雜湊，
# 不存明文）。內建示範帳號（DEMO_USERS）不在其中，永遠存在。
USERS_PATH = os.path.join(DATA_DIR, "users.json")
PBKDF2_ITERATIONS = 120_000

# 每位使用者獨立帳目：data/records/<username>.csv（已 gitignore）。
# 舊共用檔 data/records.csv 僅作為首次使用時的移轉來源（複製、不改動）。
RECORDS_DIR = os.path.join(DATA_DIR, "records")

# ----------------------------------------------------------------------
# 測試帳號與登入 session
#
# 輕量級示範帳號：硬編碼於此，密碼僅供課堂／展示使用，不具真實安全性。
# Session 為 HMAC-SHA256 簽章的 token（寫入 HttpOnly cookie），
# 密鑰於伺服器啟動時隨機產生，重啟後所有舊 session 自動失效。
# ----------------------------------------------------------------------

DEMO_USERS = {
    "alice": {"password": "1234", "name": "Alice"},
    "bob":   {"password": "1234", "name": "Bob"},
    "carol": {"password": "1234", "name": "Carol"},
}

SESSION_SECRET = secrets.token_hex(16)
SESSION_MAX_AGE = 7 * 24 * 3600   # 7 天

# 註冊限速：同一 IP 於時間窗口內最多 REGISTER_MAX_ATTEMPTS 次嘗試，
# 避免惡意批量建立帳號（記憶體計數器，重啟即清零）。
REGISTER_MAX_ATTEMPTS = 20
REGISTER_WINDOW_SECONDS = 3600
_register_attempts = {}   # ip -> [attempt_count, window_start_ts]

# 登出作廢清單：無狀態 HMAC token 本身無法撤回，登出時將 token 加入此集合，
# verify_session_token 拒絕已作廢者（記憶體制，重啟即清零——重啟本來就會
# 換掉 SESSION_SECRET 使所有 token 失效，行為一致）。
_REVOKED_TOKENS = set()


def make_session_token(username):
    """產生帶時效的 HMAC 簽章 session token。

    payload 含隨機 nonce，確保同一使用者同秒多次登入產生不同 token，
    不會誤中登出作廢清單（_REVOKED_TOKENS）。
    """
    ts = str(int(time.time()))
    nonce = secrets.token_hex(4)
    payload = f"{username}.{ts}.{nonce}"
    sig = hmac.new(SESSION_SECRET.encode("utf-8"),
                   payload.encode("utf-8"), hashlib.sha256).hexdigest()
    return base64.urlsafe_b64encode(f"{payload}.{sig}".encode("utf-8")).decode("ascii")


def verify_session_token(token):
    """驗證 session token：合法回傳 username，否則回傳 None。"""
    try:
        raw = base64.urlsafe_b64decode(str(token).encode("ascii")).decode("utf-8")
        username, ts, nonce, sig = raw.rsplit(".", 3)
    except (ValueError, UnicodeDecodeError, TypeError):
        return None
    if find_user(username) is None:
        return None
    payload = f"{username}.{ts}.{nonce}"
    expected = hmac.new(SESSION_SECRET.encode("utf-8"),
                        payload.encode("utf-8"), hashlib.sha256).hexdigest()
    if not hmac.compare_digest(sig, expected):
        return None
    try:
        if time.time() - int(ts) > SESSION_MAX_AGE:
            return None   # 逾期失效
    except ValueError:
        return None
    if token in _REVOKED_TOKENS:
        return None       # 已登出作廢
    return username


# ----------------------------------------------------------------------
# 使用者帳號：內建示範帳號（DEMO_USERS）＋自助註冊（data/users.json）
#
# 註冊密碼以 PBKDF2-SHA256（隨機 salt）雜湊儲存，不存明文。
# 帳目依帳號獨立（data/records/<username>.csv），註冊者之間互不可見。
# ----------------------------------------------------------------------

def _safe_username(username):
    """帳號安全字元化（僅保留 a-z0-9_-，供檔名使用）。"""
    return re.sub(r"[^a-z0-9_-]", "", str(username or "").lower())


def load_users():
    """讀取自助註冊使用者表；檔案不存在或損毀時回傳空字典。"""
    try:
        with open(USERS_PATH, "r", encoding="utf-8") as f:
            data = json.load(f)
        return data if isinstance(data, dict) else {}
    except (OSError, ValueError):
        return {}


def save_users(users):
    """將註冊使用者表寫回 users.json。"""
    os.makedirs(DATA_DIR, exist_ok=True)
    with open(USERS_PATH, "w", encoding="utf-8") as f:
        json.dump(users, f, ensure_ascii=False, indent=2)


def hash_password(password, salt_hex):
    """PBKDF2-SHA256 雜湊密碼。"""
    return hashlib.pbkdf2_hmac(
        "sha256", str(password).encode("utf-8"),
        bytes.fromhex(salt_hex), PBKDF2_ITERATIONS).hex()


def find_user(username):
    """查詢帳號：內建示範帳號優先，其次自助註冊使用者。

    回傳 {"password", "name"}（示範）或 {"salt", "hash", "name"}（註冊），
    找不到回傳 None。
    """
    username = _safe_username(username)
    if username in DEMO_USERS:
        return DEMO_USERS[username]
    return load_users().get(username)


def verify_password(user, password):
    """驗證密碼：註冊帳號走 PBKDF2，示範帳號比對明文（僅供課堂展示）。"""
    if not user:
        return False
    if "hash" in user and "salt" in user:
        return hmac.compare_digest(
            user["hash"], hash_password(password, user["salt"]))
    return hmac.compare_digest(str(user.get("password", "")), str(password))


def display_name(username):
    """取得帳號顯示名稱（示範或註冊帳號皆可）；找不到時回傳帳號本身。"""
    user = find_user(username)
    if user:
        return user.get("name", username)
    return username


# ----------------------------------------------------------------------
# CSV 讀寫（與 C 版 ledger.c 的格式一致：id,date,type,category,amount,note,payment,currency；
# 舊檔別無 payment／currency 欄位時，載入分別預設「現金」「TWD」）
# ----------------------------------------------------------------------

# 合法付款方式（與 C 版 ui_pick_payment 一致）
PAYMENT_METHODS = ("現金", "銀行", "信用卡")


def normalize_payment(value):
    """將任意輸入正規化為合法付款方式；無法辨識時退回「現金」。"""
    text = str(value or "").strip()
    return text if text in PAYMENT_METHODS else "現金"


def normalize_currency(value):
    """將任意輸入正規化為合法幣別代碼；無法辨識時退回「TWD」。"""
    text = str(value or "").strip().upper()
    return text if text in CURRENCY_CODES else "TWD"


def records_path(username):
    """每使用者獨立帳目檔路徑：data/records/<username>.csv。"""
    return os.path.join(RECORDS_DIR, _safe_username(username) + ".csv")


def load_records(username=None):
    """讀取帳目，回傳帳目列表；檔案不存在時回傳空列表。

    給定 username 時讀取該使用者的獨立帳目（data/records/<username>.csv）；
    檔案不存在時自舊共用檔 data/records.csv 延遲移轉（只複製、不改動原檔），
    讓既有帳目無縫轉移到獨立模式。省略 username 時讀舊共用檔
    （相容既有呼叫）。
    """
    records = []
    path = records_path(username) if username else CSV_PATH
    if not os.path.exists(path):
        if username and os.path.exists(CSV_PATH):
            # 延遲移轉：把舊共用帳目複製到該使用者的獨立檔
            try:
                os.makedirs(RECORDS_DIR, exist_ok=True)
                shutil.copyfile(CSV_PATH, path)
            except OSError:
                return records
        else:
            return records

    with open(path, "r", encoding="utf-8", newline="") as f:
        reader = csv.DictReader(f)
        for row in reader:
            try:
                records.append({
                    "id": int(row["id"]),
                    "date": row["date"],
                    "type": int(row["type"]),
                    "category": row["category"],
                    "amount": float(row["amount"]),
                    "note": row.get("note", ""),
                    # 舊格式列無 payment 欄位，預設「現金」
                    "payment": normalize_payment(row.get("payment", "")),
                    # 舊格式列無 currency 欄位，預設「TWD」
                    "currency": normalize_currency(row.get("currency", "")),
                    # 舊格式列無 photo 欄位，預設空字串（無照片）
                    "photo": (row.get("photo") or "").strip(),
                    # 舊格式列無時間戳欄位，預設空字串（向後相容）
                    "created_at": (row.get("created_at") or "").strip(),
                    "updated_at": (row.get("updated_at") or "").strip(),
                })
            except (KeyError, ValueError):
                # 跳過格式錯誤的列，避免整個伺服器掛掉
                continue
    return records


def save_records(records, username=None):
    """將帳目列表寫回該使用者的帳目檔（省略 username 時寫舊共用檔）。"""
    path = records_path(username) if username else CSV_PATH
    os.makedirs(os.path.dirname(path), exist_ok=True)
    with open(path, "w", encoding="utf-8", newline="") as f:
        writer = csv.writer(f)
        writer.writerow(["id", "date", "type", "category", "amount",
                         "note", "payment", "currency", "photo",
                         "created_at", "updated_at"])
        for r in records:
            writer.writerow([
                r["id"],
                r["date"],
                r["type"],
                r["category"],
                f"{r['amount']:.2f}",
                r["note"],
                r.get("payment", "現金"),
                normalize_currency(r.get("currency", "")),
                r.get("photo", ""),
                r.get("created_at", ""),
                r.get("updated_at", ""),
            ])


def next_id(records):
    """回傳目前最大流水號 +1。"""
    if not records:
        return 1
    return max(r["id"] for r in records) + 1


def now_str():
    """目前時間字串（本地時區，YYYY-MM-DD HH:MM:SS），供帳目時間戳使用。"""
    return datetime.now().strftime("%Y-%m-%d %H:%M:%S")


# ----------------------------------------------------------------------
# F2：CSV 匯入匯出（相容現有 9 欄格式、零第三方套件）
#
# 匯出：UTF-8 BOM 開頭，Excel 直接開啟中文不亂碼；可選時間區間篩選。
# 匯入：前端讀檔送文字 → 後端解析驗證（預覽比對，不落盤）→
#       使用者確認後寫入，ID 一律重新配號（避免與既有帳目衝突）。
# ----------------------------------------------------------------------

RECORD_EXPORT_FIELDS = ["id", "date", "type", "category", "amount",
                        "note", "payment", "currency", "photo",
                        "created_at", "updated_at"]

# 單次匯入上限（避免超大檔案佔滿伺服器記憶體／磁碟）
MAX_IMPORT_ROWS = 5000

# 匯入時可接受的「類型」寫法（相容舊格式 0/1 與中英文）
IMPORT_TYPE_ALIASES = {
    "1": 1, "0": 0,
    "income": 1, "expense": 0,
    "收入": 1, "支出": 0,
}


def build_records_csv(records):
    """產生匯出用 CSV 文字（含 UTF-8 BOM，Excel 中文不亂碼）。"""
    buf = io.StringIO()
    writer = csv.writer(buf)
    writer.writerow(RECORD_EXPORT_FIELDS)
    for r in records:
        writer.writerow([
            r["id"],
            r["date"],
            r["type"],
            r["category"],
            f"{r['amount']:.2f}",
            r.get("note", ""),
            r.get("payment", "現金"),
            r.get("currency", "TWD"),
            r.get("photo", ""),
            r.get("created_at", ""),
            r.get("updated_at", ""),
        ])
    return "\ufeff" + buf.getvalue()


def _valid_date(text):
    """檢查 YYYY-MM-DD 日期格式（含合法曆法），回傳字串或 None。"""
    text = str(text or "").strip()
    if not re.match(r"^\d{4}-\d{2}-\d{2}$", text):
        return None
    try:
        date.fromisoformat(text)
    except ValueError:
        return None
    return text


def validate_import_row(row):
    """驗證單筆匯入資料，回傳 (帳目欄位字典, None) 或 (None, 錯誤訊息)。

    row 為 DictReader 解析出的列（key 已正規化為小寫）。
    photo 欄不匯入（照片檔無法隨 CSV 一起匯入），一律留空。
    """
    d = _valid_date(row.get("date"))
    if d is None:
        return None, "日期格式須為 YYYY-MM-DD"

    type_raw = str(row.get("type", "")).strip().lower()
    if type_raw not in IMPORT_TYPE_ALIASES:
        return None, "類型須為 0（支出）／1（收入）"

    category = str(row.get("category", "")).strip() or "其他"

    try:
        amount = float(str(row.get("amount", "")).strip())
    except (TypeError, ValueError):
        return None, "金額須為數字"
    if amount <= 0:
        return None, "金額須為正數"

    return {
        "date": d,
        "type": IMPORT_TYPE_ALIASES[type_raw],
        "category": category[:32],
        "amount": amount,
        "note": str(row.get("note", "") or "").strip()[:100],
        "payment": normalize_payment(row.get("payment", "")),
        "currency": normalize_currency(row.get("currency", "")),
        "photo": "",
    }, None


def parse_import_csv(text):
    """解析匯入 CSV 文字，回傳 (合法列清單, 錯誤清單)。

    - 自動移除 UTF-8 BOM；表頭欄位名稱不分大小寫、忽略前後空白。
    - 每列錯誤只標記該列（附行號），不中斷整體解析。
    - 超過 MAX_IMPORT_ROWS 的列直接拒絕。
    """
    text = str(text or "").lstrip("\ufeff")
    if not text.strip():
        return [], ["檔案是空的"]

    reader = csv.DictReader(io.StringIO(text))
    if not reader.fieldnames:
        return [], ["缺少表頭列（須含 id,date,type,category,amount,...）"]

    # 表頭正規化：小寫＋去空白，建立「原欄名 → 正規欄名」對照
    colmap = {}
    for name in reader.fieldnames:
        key = str(name or "").strip().lower()
        if key in ("date", "type", "category", "amount", "note",
                   "payment", "currency"):
            colmap[name] = key

    rows, errors = [], []
    for line_no, raw in enumerate(reader, start=2):
        if len(rows) + len(errors) >= MAX_IMPORT_ROWS:
            errors.append(f"第 {line_no} 列：超過單次匯入上限 {MAX_IMPORT_ROWS} 筆，已忽略")
            continue
        row = {}
        for orig, key in colmap.items():
            value = raw.get(orig)
            row[key] = value.strip() if isinstance(value, str) else (value or "")
        rec, err = validate_import_row(row)
        if err:
            errors.append(f"第 {line_no} 列：{err}")
        else:
            rows.append(rec)
    return rows, errors



# ----------------------------------------------------------------------
# 需求⑥：帳目照片（資料 URI → data/photos/<檔名>，CSV 只記檔名）
# ----------------------------------------------------------------------

def photo_dir(username=None):
    """照片存放目錄：有帳號時用個人子目錄（data/photos/<username>/），
    避免不同使用者的照片互相可見；省略時用共用目錄（相容舊檔）。"""
    if username:
        return os.path.join(PHOTO_DIR, _safe_username(username))
    return PHOTO_DIR


def save_photo(record_id, photo_data, old_photo="", username=None):
    """儲存一張照片，回傳 (檔名, 錯誤訊息)。

    photo_data 為前端 <input type="file"> / 拍照轉出的 data URI
    （data:image/jpeg;base64,...）。只接受 jpeg/png/webp，上限 5MB。
    成功時回傳 (新檔名, None)；失敗時回傳 (None, 錯誤訊息)。
    """
    if not photo_data:
        return None, "缺少照片資料"

    # 解析 data URI：data:<mime>;base64,<payload>
    m = re.match(r"^data:([a-zA-Z0-9+/=-]+);base64,(.+)$",
                 str(photo_data).strip(), re.DOTALL)
    if not m:
        return None, "照片格式錯誤（須為 data URI）"
    mime = m.group(1).lower()
    if mime not in PHOTO_MIME_EXT:
        return None, "僅支持 JPEG／PNG／WebP 圖片"

    try:
        raw = base64.b64decode(m.group(2), validate=True)
    except (ValueError, TypeError):
        return None, "照片base64解碼失敗"
    if not raw:
        return None, "照片內容是空的"
    if len(raw) > MAX_PHOTO_BYTES:
        return None, "照片超過 5MB 上限"

    # 檔名：record_<id>_<亂數8>.<ext>（短，符合 C 版 photo[64] 限制）
    ext = PHOTO_MIME_EXT[mime]
    filename = f"record_{int(record_id)}_{secrets.token_hex(4)}.{ext}"
    target_dir = photo_dir(username)
    os.makedirs(target_dir, exist_ok=True)
    try:
        with open(os.path.join(target_dir, filename), "wb") as f:
            f.write(raw)
    except OSError as e:
        return None, f"照片寫入失敗：{e}"

    # 取代照片時順手清掉舊檔
    if old_photo and old_photo != filename:
        delete_photo(old_photo, username)
    return filename, None


def delete_photo(filename, username=None):
    """刪除照片檔（檔名先行安全檢查，避免路徑穿越）。

    先找個人目錄，再找共用目錄（相容移轉前的舊照片）。"""
    if not filename or not re.match(r"^[A-Za-z0-9_.-]+$", filename):
        return
    candidates = []
    if username:
        candidates.append(os.path.join(photo_dir(username), filename))
    candidates.append(os.path.join(PHOTO_DIR, filename))
    for path in candidates:
        try:
            os.remove(path)
            return
        except OSError:
            continue   # 檔案不存在或已刪除，不影響主流程


def load_categories():
    """讀取 categories.txt（與 C 版 ledger_load_categories 格式相同）。

    檔案不存在時回傳預設分類；每行去除頭尾空白，跳過空行。
    """
    if not os.path.exists(CATEGORIES_PATH):
        return list(DEFAULT_CATEGORIES)

    categories = []
    with open(CATEGORIES_PATH, "r", encoding="utf-8") as f:
        for line in f:
            name = line.strip()
            if name and name not in categories:
                categories.append(name)
            if len(categories) >= MAX_CATEGORIES:
                break
    return categories or list(DEFAULT_CATEGORIES)


def save_categories(categories):
    """將分類清單寫入 categories.txt（UTF-8，一行一個）。"""
    os.makedirs(DATA_DIR, exist_ok=True)
    with open(CATEGORIES_PATH, "w", encoding="utf-8") as f:
        for name in categories:
            f.write(name + "\n")


def load_category_icons():
    """讀取 category_icons.json（分類名 → emoji）；檔案缺漏回傳空 dict。"""
    if not os.path.exists(CATEGORY_ICONS_PATH):
        return {}
    try:
        with open(CATEGORY_ICONS_PATH, "r", encoding="utf-8") as f:
            data = json.load(f)
        if not isinstance(data, dict):
            return {}
        return {str(k): str(v) for k, v in data.items() if k and v}
    except (OSError, json.JSONDecodeError):
        return {}


def save_category_icons(icons):
    """將圖示對照寫入 category_icons.json（UTF-8、可讀格式）。"""
    os.makedirs(DATA_DIR, exist_ok=True)
    with open(CATEGORY_ICONS_PATH, "w", encoding="utf-8") as f:
        json.dump(icons, f, ensure_ascii=False, indent=2)
        f.write("\n")


def merged_category_icons(categories):
    """預設圖示＋自訂圖示合併後，只保留仍存在的分類（清除孤兒圖示）。"""
    icons = dict(DEFAULT_CATEGORY_ICONS)
    icons.update(load_category_icons())
    return {c: icon for c, icon in icons.items() if c in categories}


def monthly_stats(records):
    """依月份彙整收入／支出，回傳由舊到新的清單（對應 C 版 cmp_month_asc）。"""
    stats = {}
    for r in records:
        month = str(r["date"])[:7]  # YYYY-MM
        if len(month) != 7:
            continue
        entry = stats.setdefault(month, {"month": month, "income": 0.0, "expense": 0.0})
        if r["type"] == 1:
            entry["income"] += r["amount"]
        else:
            entry["expense"] += r["amount"]

    result = []
    for month in sorted(stats):
        e = stats[month]
        result.append({
            "month": e["month"],
            "income": e["income"],
            "expense": e["expense"],
            "balance": e["income"] - e["expense"],
        })
    return result


def build_report(records, categories):
    """產生文字報表（格式對應 C 版 ledger_export_report 的 data/report.txt）。"""
    total_income = sum(r["amount"] for r in records if r["type"] == 1)
    total_expense = sum(r["amount"] for r in records if r["type"] != 1)

    lines = []
    lines.append("=" * 40)
    lines.append("  SmartLedger-C 記帳報表")
    lines.append("=" * 40)
    lines.append("")
    lines.append("【總覽】")
    lines.append(f"總收入：{total_income:.2f}")
    lines.append(f"總支出：{total_expense:.2f}")
    lines.append(f"結　餘：{total_income - total_expense:.2f}")
    lines.append(f"帳目筆數：{len(records)}")
    lines.append("")

    stats = monthly_stats(records)
    if stats:
        lines.append("【月度統計】")
        for s in stats:
            lines.append(
                f"{s['month']}　收入 {s['income']:.2f}　"
                f"支出 {s['expense']:.2f}　結餘 {s['balance']:.2f}")
        lines.append("")

        by_cat = {}
        for r in records:
            if r["type"] != 1:
                by_cat[r["category"]] = by_cat.get(r["category"], 0.0) + r["amount"]
        if by_cat:
            lines.append("【分類支出】")
            for cat, amt in sorted(by_cat.items(), key=lambda x: -x[1]):
                pct = amt / total_expense * 100 if total_expense > 0 else 0.0
                lines.append(f"{cat}：{amt:.2f}（{pct:.1f}%）")
            lines.append("")

    lines.append("【帳目明細】")
    lines.append("ID,日期,類型,分類,金額,備註,付款方式,幣別")
    for r in sorted(records, key=lambda x: x["id"]):
        type_name = "收入" if r["type"] == 1 else "支出"
        lines.append(
            f"{r['id']},{r['date']},{type_name},{r['category']},"
            f"{r['amount']:.2f},{r['note']},"
            f"{r.get('payment', '現金')},{r.get('currency', 'TWD')}")
    lines.append("")
    return "\n".join(lines)


# ----------------------------------------------------------------------
# AI 自然語言批量記帳（與 C 版 ai_bridge.c 相同策略：prompt → JSON → 驗證）
# ----------------------------------------------------------------------

AI_PROMPT_TEMPLATE = (
    "以下文字可能包含一或多筆記帳（單行可能同時出現多筆，"
    "以「、」或空白分隔；括號內可能標註付款方式或幣別），"
    "請全部轉換為 JSON 陣列，僅回傳 JSON 陣列（無解釋、無代碼圍欄）。\n"
    "每個元素格式：{\"date\":\"YYYY-MM-DD\",\"type\":\"expense 或 income\","
    "\"category\":\"分類\",\"amount\":數字,\"note\":\"備註\","
    "\"payment\":\"付款方式，限 現金／銀行／信用卡\","
    "\"currency\":\"幣別代碼，限 TWD/USD/JPY/EUR/CNY/KRW/HKD/GBP/SGD/THB\"}\n"
    "付款方式與幣別未提及時，可依常見情況推斷；無法判斷則填「現金」與「TWD」。\n"
    "沒有特別提到日期的項目，日期一律使用今日日期。\n"
    "今日日期：%s。\n記帳內容：\n%s"
)

# 分帳群組 AI 記帳：解析文字成支出陣列，付款人須為群組成員
SPLIT_AI_PARSE_PROMPT = (
    "以下文字可能包含一或多筆共同支出（單行可能同時出現多筆），"
    "請全部轉換為 JSON 陣列，僅回傳 JSON 陣列（無解釋、無代碼圍欄）。\n"
    "每個元素格式：{\"date\":\"YYYY-MM-DD\",\"category\":\"分類\","
    "\"amount\":數字,\"note\":\"備註\",\"payer\":\"付款人\"}\n"
    "付款人 payer 必須是以下群組成員名稱其中之一：\n%s\n"
    "分類限：飲食、交通、娛樂、居住、醫療、購物、其他；無法判斷填「其他」。\n"
    "沒有特別提到日期的項目，日期一律使用今日日期。\n"
    "今日日期：%s。\n記帳內容：\n%s"
)


def load_ai_config(username=None):
    """讀取 AI 設定（端點、模型、金鑰、逾時）。

    優先順序：使用者自備設定（需求⑤，僅限有傳 username 且已設定者）
    > 環境變數 > web/ai_config.json。設定檔已在 .gitignore 內，金鑰不會進版本庫。
    """
    cfg = {
        "base_url": os.environ.get("AI_API_BASE_URL", "").strip(),
        "model": os.environ.get("AI_MODEL_NAME", "").strip() or "local-model",
        "api_key": os.environ.get("AI_API_KEY", "").strip(),
        "timeout": AI_TIMEOUT_DEFAULT,
    }

    if os.path.isfile(AI_CONFIG_JSON):
        try:
            with open(AI_CONFIG_JSON, "r", encoding="utf-8") as f:
                j = json.load(f)
            if isinstance(j, dict):
                cfg["base_url"] = str(j.get("base_url") or cfg["base_url"]).strip()
                cfg["model"] = str(j.get("model") or cfg["model"]).strip()
                cfg["api_key"] = str(j.get("api_key") or cfg["api_key"]).strip()
                cfg["timeout"] = int(j.get("timeout_seconds", AI_TIMEOUT_DEFAULT))
        except (json.JSONDecodeError, OSError, ValueError, TypeError):
            pass  # 設定檔損壞時不中斷，退回其來源

    # 需求⑤：使用者自備 AI 設定優先。注意：自備端點不沿用內建金鑰，
    # 避免把內建 service 的金鑰外送到使用者指定的任意伺服器。
    user_cfg = load_user_ai_config(username)
    if user_cfg and user_cfg["base_url"]:
        cfg["base_url"] = user_cfg["base_url"]
        if user_cfg["model"]:
            cfg["model"] = user_cfg["model"]
        cfg["api_key"] = user_cfg["api_key"]
        cfg["timeout"] = user_cfg["timeout"]
        cfg["source"] = "user"
    else:
        cfg["source"] = "builtin"

    return cfg


# ----------------------------------------------------------------------
# 需求⑤：使用者自備 AI 設定（依帳號存於 data/user_ai/<username>.json）
# ----------------------------------------------------------------------

def user_ai_path(username):
    """單一使用者自備 AI 設定檔路徑（username 僅保留安全字元）。"""
    safe = re.sub(r"[^a-z0-9_-]", "", str(username).lower())
    return os.path.join(USER_AI_DIR, safe + ".json")


def load_user_ai_config(username):
    """讀取使用者自備 AI 設定；未設定或檔案損壞回傳 None。"""
    if not username:
        return None
    path = user_ai_path(username)
    if not os.path.isfile(path):
        return None
    try:
        with open(path, "r", encoding="utf-8") as f:
            j = json.load(f)
    except (json.JSONDecodeError, OSError):
        return None
    if not isinstance(j, dict):
        return None
    try:
        timeout = int(j.get("timeout") or AI_TIMEOUT_DEFAULT)
    except (TypeError, ValueError):
        timeout = AI_TIMEOUT_DEFAULT
    return {
        "base_url": str(j.get("base_url") or "").strip(),
        "model": str(j.get("model") or "").strip(),
        "api_key": str(j.get("api_key") or "").strip(),
        "timeout": timeout,
    }


def save_user_ai_config(username, base_url, model, api_key, timeout=None):
    """儲存使用者自備 AI 設定；成功回傳 (cfg, None)，失敗回傳 (None, 錯誤)。"""
    base_url = str(base_url or "").strip()
    if not base_url:
        return None, "端點 URL 不可空白。"
    if not base_url.startswith(("http://", "https://")):
        return None, "端點 URL 必須以 http:// 或 https:// 開頭。"
    if len(base_url) > 300:
        return None, "端點 URL 過長（上限 300 字元）。"
    model = str(model or "").strip()[:100] or "local-model"
    api_key = str(api_key or "").strip()[:200]
    if timeout is None:
        existing = load_user_ai_config(username)
        timeout = existing["timeout"] if existing else AI_TIMEOUT_DEFAULT
    try:
        timeout = int(timeout)
    except (TypeError, ValueError):
        timeout = AI_TIMEOUT_DEFAULT
    if timeout < 5 or timeout > 600:
        timeout = AI_TIMEOUT_DEFAULT
    os.makedirs(USER_AI_DIR, exist_ok=True)
    cfg = {"base_url": base_url, "model": model,
           "api_key": api_key, "timeout": timeout}
    with open(user_ai_path(username), "w", encoding="utf-8") as f:
        json.dump(cfg, f, ensure_ascii=False, indent=2)
    return cfg, None


def delete_user_ai_config(username):
    """刪除使用者自備 AI 設定（退回內建 AI）；回傳是否確實刪除。"""
    path = user_ai_path(username)
    if os.path.isfile(path):
        os.remove(path)
        return True
    return False


def mask_api_key(key):
    """金鑰遮罩：只顯示末 4 碼，API 不回傳完整金鑰。"""
    if not key:
        return ""
    if len(key) <= 4:
        return "****"
    return "****" + key[-4:]


def ai_extract_json_array(raw):
    """從模型回應取出第一個完整 JSON 陣列（容忍代碼圍欄與前後廢文）。

    若整段解析失敗，逐步改用更前面的閉括號重試，
    避免陣列之後的廢文（例如多餘的 ]）造成解析失敗。
    """
    start = raw.find("[")
    end = raw.rfind("]")
    while start >= 0 and end > start:
        try:
            return json.loads(raw[start:end + 1])
        except json.JSONDecodeError:
            end = raw.rfind("]", start, end)
    return None


def ai_validate_date(s):
    """驗證 YYYY-MM-DD 且為合法日曆日期；合法回傳標準化字串，否則 None。"""
    m = re.fullmatch(r"(\d{4})-(\d{2})-(\d{2})", s.strip())
    if not m:
        return None
    y, mo, d = int(m.group(1)), int(m.group(2)), int(m.group(3))
    try:
        date(y, mo, d)  # day-of-month must be in range for (year, month)
    except ValueError:
        return None
    return "%04d-%02d-%02d" % (y, mo, d)


def ai_get_type(value):
    """模型回傳的類型轉 0/1（支出/收入）；無法辨識回傳 -1。"""
    if isinstance(value, bool):
        return -1
    if isinstance(value, (int, float)):
        iv = int(value)
        if iv == 0:
            return 0
        if iv == 1:
            return 1
        return -1
    if isinstance(value, str):
        s = value.strip().lower()
        if s in ("income", "收入"):
            return 1
        if s in ("expense", "支出"):
            return 0
    return -1


def ai_normalize_payment(value):
    """AI 解析用的付款方式正規化。

    容忍「信用卡支付」「刷信用卡」等變體與常見英文；
    完全無法辨識時退回「現金」（與手動輸入預設一致）。
    """
    text = str(value or "").strip()
    if text in PAYMENT_METHODS:
        return text
    low = text.lower()
    if "信用卡" in text or "刷卡" in text or "簽帳" in text or "credit" in low:
        return "信用卡"
    if "銀行" in text or "轉帳" in text or "bank" in low:
        return "銀行"
    if "現金" in text or "付現" in text or "cash" in low:
        return "現金"
    return normalize_payment(text)


# 幣別中文代稱 → 三位代碼（AI 常以「歐元」「人民幣」等稱呼幣別）
CURRENCY_ALIASES = {
    "台幣": "TWD", "臺幣": "TWD", "新台幣": "TWD", "新臺幣": "TWD",
    "美元": "USD", "美金": "USD",
    "日圓": "JPY", "日元": "JPY", "日幣": "JPY",
    "歐元": "EUR",
    "人民幣": "CNY", "中國幣": "CNY",
    "韓元": "KRW", "韓幣": "KRW",
    "港幣": "HKD", "港圓": "HKD", "港元": "HKD",
    "英鎊": "GBP",
    "新加坡幣": "SGD", "新加坡元": "SGD", "新幣": "SGD",
    "泰銖": "THB", "泰幣": "THB",
}


def ai_normalize_currency(value):
    """AI 解析用的幣別正規化。

    三位代碼（不分大小寫）直接採用；中文代稱以 CURRENCY_ALIASES 對應；
    無法辨識時退回「TWD」。
    """
    text = str(value or "").strip()
    if not text:
        return "TWD"
    upper = text.upper()
    if upper in CURRENCY_CODES:
        return upper
    alias = CURRENCY_ALIASES.get(text)
    if alias:
        return alias
    return normalize_currency(text)


def ai_request(cfg, prompt):
    """送出 chat completions 請求並取出模型回傳的文字內容。

    成功回傳 (content, None)；失敗回傳 (None, 錯誤訊息)。
    錯誤訊息不含結尾的使用者建議，由呼叫端依情境補上。
    """
    payload = json.dumps({
        "model": cfg["model"],
        "messages": [{"role": "user", "content": prompt}],
        "temperature": 0.0,
    }).encode("utf-8")

    headers = {
        "Content-Type": "application/json",
        # 部分反向代理（Cloudflare 1010）會封鎖 Python-urllib 預設 UA，需附正常 UA
        "User-Agent": "SmartLedger-C-Web/1.0",
    }
    if cfg["api_key"]:
        headers["Authorization"] = "Bearer " + cfg["api_key"]

    req = urllib.request.Request(
        cfg["base_url"], data=payload, headers=headers, method="POST")
    try:
        with urllib.request.urlopen(req, timeout=cfg["timeout"]) as resp:
            raw = resp.read().decode("utf-8", errors="replace")
    except urllib.error.URLError as e:
        return None, f"AI 服務連線失敗（{e.reason}）"
    except OSError:
        return None, "AI 服務連線逾時或中斷"

    try:
        body = json.loads(raw)
    except json.JSONDecodeError:
        return None, "AI 回傳格式異常"

    try:
        content = body["choices"][0]["message"]["content"]
    except (KeyError, IndexError, TypeError):
        content = ""
    if not isinstance(content, str) or not content.strip():
        return None, "AI 未回傳內容"
    return content, None


def ai_parse_record(obj):
    """驗證 AI 回傳陣列中的單一元素。

    成功回傳 (record, None)；失敗回傳 (None, 錯誤訊息)。
    日期缺漏或無效時退回今日日期（批量模式下較寬容）。
    """
    if not isinstance(obj, dict):
        return None, "元素不是物件"

    rec_date = ai_validate_date(str(obj.get("date", "")))
    if rec_date is None:
        rec_date = date.today().isoformat()

    rec_type = ai_get_type(obj.get("type"))
    if rec_type < 0:
        return None, "收支類型無法辨識"

    category = str(obj.get("category", "")).strip()[:32]
    if not category:
        return None, "分類為空"

    try:
        amount = float(obj.get("amount"))
    except (TypeError, ValueError):
        return None, "金額格式錯誤"
    if amount <= 0.0 or amount >= 1e15:
        return None, "金額超出範圍"

    note = str(obj.get("note", "")).strip()[:128]
    return {
        "date": rec_date,
        "type": "income" if rec_type == 1 else "expense",
        "category": category,
        "amount": amount,
        "note": note,
        # 需求④：AI 自動解析付款方式與幣別（無法辨識時退回「現金」「TWD」）
        "payment": ai_normalize_payment(obj.get("payment")),
        "currency": ai_normalize_currency(obj.get("currency")),
    }, None


def handle_ai_parse(post, username=None):
    """處理 /api/ai-parse：把自然語言批量記帳解析為多筆帳目。

    模型需回傳 JSON 陣列，每個元素獨立驗證，無效元素直接跳過；
    至少解析出一筆時回傳 {"ok": True, "records": [...]}，
    前端會顯示預覽清單供使用者確認後新增。
    全部失敗時回傳 {"ok": False, "error": ...}，由前端提示改用手動輸入。
    """
    text = post.get("text", "")
    if not isinstance(text, str) or not text.strip():
        return {"ok": False, "error": "請輸入要解析的記帳內容。"}
    text = text.strip()[:2000]

    cfg = load_ai_config(username)
    if not cfg["base_url"]:
        return {"ok": False, "error": (
            "AI 服務未設定：可在「AI 助手 → AI 設定」填入自備端點，"
            "或請管理員設定 web/ai_config.json，請改用手動輸入。")}

    prompt = AI_PROMPT_TEMPLATE % (date.today().isoformat(), text)
    content, err = ai_request(cfg, prompt)
    if err:
        return {"ok": False, "error": err + "，請改用手動輸入。"}

    arr = ai_extract_json_array(content)
    if not isinstance(arr, list):
        return {"ok": False, "error": "AI 回傳非 JSON 陣列格式，請改用手動輸入。"}
    if not arr:
        return {"ok": False, "error": "AI 未能解析出任何帳目，請檢查輸入內容。"}

    records, errors = [], []
    for obj in arr:
        rec, rec_err = ai_parse_record(obj)
        if rec is not None:
            records.append(rec)
        else:
            errors.append(rec_err)

    if not records:
        return {"ok": False, "error": (
            f"AI 回傳的帳目皆驗證失敗（{errors[0]}），請改用手動輸入。")}

    result = {"ok": True, "records": records}
    if errors:
        result["skipped"] = len(errors)
    return result


def handle_split_ai_parse(post, username):
    """處理 /api/groups/<gid>/ai-parse：把自然語言批量記帳解析為分帳支出。

    與主帳本的 handle_ai_parse 相同策略（prompt → JSON → 逐筆驗證），
    差異在付款人 payer 須對應到群組成員（回傳 payer_id 供前端預覽確認）。
    至少解析出一筆時回傳 {"ok": True, "records": [...]}；
    全部失敗時回傳 {"ok": False, "error": ...}，由前端提示改用手動輸入。
    """
    gid = post.get("gid")
    try:
        group_id = int(gid)
    except (TypeError, ValueError):
        return {"ok": False, "error": "群組編號格式錯誤。"}

    group = next((g for g in split_store.load_groups()
                  if g["group_id"] == group_id), None)
    if group is None:
        return {"ok": False, "error": "找不到群組。"}

    # 身分驗證：操作者必須是該組成員（名稱與登入帳號綁定）
    members = [m for m in split_store.load_members()
               if m["group_id"] == group_id]
    my_name = display_name(username)
    if not any(m["name"] == my_name for m in members):
        return {"ok": False, "error": "無權限：請先以成員身分加入群組。"}

    text = post.get("text", "")
    if not isinstance(text, str) or not text.strip():
        return {"ok": False, "error": "請輸入要解析的記帳內容。"}
    text = text.strip()[:2000]

    cfg = load_ai_config(username)
    if not cfg["base_url"]:
        return {"ok": False, "error": (
            "AI 服務未設定：可在「AI 助手 → AI 設定」填入自備端點，"
            "或請管理員設定 web/ai_config.json，請改用手動輸入。")}

    member_list = "、".join(m["name"] for m in members)
    prompt = SPLIT_AI_PARSE_PROMPT % (
        member_list, date.today().isoformat(), text)
    content, err = ai_request(cfg, prompt)
    if err:
        return {"ok": False, "error": err + "，請改用手動輸入。"}

    arr = ai_extract_json_array(content)
    if not isinstance(arr, list):
        return {"ok": False, "error": "AI 回傳非 JSON 陣列格式，請改用手動輸入。"}
    if not arr:
        return {"ok": False, "error": "AI 未能解析出任何支出，請檢查輸入內容。"}

    records, errors = [], []
    for obj in arr:
        rec, rec_err = _parse_split_ai_record(obj, members)
        if rec is not None:
            records.append(rec)
        else:
            errors.append(rec_err)

    if not records:
        return {"ok": False, "error": (
            f"AI 回傳的支出皆驗證失敗（{errors[0]}），請改用手動輸入。")}

    result = {"ok": True, "records": records}
    if errors:
        result["skipped"] = len(errors)
    return result


def _parse_split_ai_record(obj, members):
    """驗證 AI 回傳陣列中的單一筆分帳支出。

    成功回傳 (record, None)；失敗回傳 (None, 錯誤訊息)。
    付款人比對順序：精確比對 → 單向包含（容忍「華」對「小華」等變體）；
    無法對應到成員時該筆跳過。日期無效時退回今日（批量模式較寬容）。
    """
    if not isinstance(obj, dict):
        return None, "元素不是物件"

    try:
        amount = float(obj.get("amount"))
    except (TypeError, ValueError):
        return None, "金額格式錯誤"
    if amount <= 0.0 or amount >= 1e15:
        return None, "金額超出範圍"

    note = str(obj.get("note", "")).strip()[:128]

    category = str(obj.get("category", "")).strip()[:32]
    if not category:
        category = "其他"

    rec_date = ai_validate_date(str(obj.get("date", "")))
    if rec_date is None:
        rec_date = date.today().isoformat()

    payer_text = str(obj.get("payer", "")).strip()
    payer = None
    for m in members:                       # 1. 精確比對
        if m["name"] == payer_text:
            payer = m
            break
    if payer is None and payer_text:        # 2. 單向包含比對
        for m in members:
            if payer_text in m["name"] or m["name"] in payer_text:
                payer = m
                break
    if payer is None:
        return None, f"付款人「{payer_text}」不是群組成員"

    return {
        "date": rec_date,
        "category": category,
        "amount": amount,
        "note": note,
        "payer_id": payer["member_id"],
        "payer_name": payer["name"],
    }, None


# ----------------------------------------------------------------------
# AI 財務健檢（分析與建議，對應 C 版 ai_financial_advice／選單 7）
# ----------------------------------------------------------------------

AI_ADVICE_PROMPT_TEMPLATE = (
    "%s\n"
    "請根據以上財務數據撰寫約 200 字的繁體中文財務健檢分析，"
    "內容包含：財務現況評估、消費結構觀察、具體可行的節省或理財建議。"
    "直接輸出分析文本，不使用 markdown 格式。"
)


def ai_build_advice_summary(records):
    """彙整總覽、月度趨勢與分類支出，組出 AI 財務健檢用的文字摘要。"""
    total_income = sum(r["amount"] for r in records if r["type"] == 1)
    total_expense = sum(r["amount"] for r in records if r["type"] != 1)
    lines = [
        f"總收入：{total_income:.2f} 元，總支出：{total_expense:.2f} 元，"
        f"結餘：{total_income - total_expense:.2f} 元（共 {len(records)} 筆帳目）。",
    ]

    stats = monthly_stats(records)
    if stats:
        lines.append("月度趨勢：")
        for s in stats:
            lines.append(
                f"{s['month']}：收入 {s['income']:.2f} 元、"
                f"支出 {s['expense']:.2f} 元、結餘 {s['balance']:.2f} 元")

    by_cat = {}
    for r in records:
        if r["type"] != 1:
            by_cat[r["category"]] = by_cat.get(r["category"], 0.0) + r["amount"]
    if by_cat and total_expense > 0:
        lines.append("分類支出佔比：")
        for cat, amt in sorted(by_cat.items(), key=lambda x: -x[1]):
            pct = amt / total_expense * 100
            lines.append(f"{cat}：{amt:.2f} 元（{pct:.1f}%）")

    return "\n".join(lines)


def handle_ai_advice(records, username=None):
    """處理 /api/ai-advice：彙整帳目數據請求本地模型產出財務分析與建議。

    AI 設定缺漏或連線失敗時，退回本地運算的摘要分析（fallback 欄位），
    確保使用者一定看得到目前的財務狀況。
    """
    if not records:
        return {"ok": False, "error": "尚無帳目記錄可供分析，請先新增帳目。"}

    summary = ai_build_advice_summary(records)

    cfg = load_ai_config(username)
    if not cfg["base_url"]:
        return {"ok": False, "fallback": summary, "error": (
            "AI 服務未設定：可在「AI 助手 → AI 設定」填入自備端點，"
            "或請管理員設定 web/ai_config.json，以下為本地摘要分析。")}

    content, err = ai_request(cfg, AI_ADVICE_PROMPT_TEMPLATE % summary)
    if err:
        return {"ok": False, "fallback": summary,
                "error": err + "，以下為本地摘要分析。"}

    return {"ok": True, "advice": content.strip()}


# ----------------------------------------------------------------------
# AI 財務問答（依帳目資料回答花費疑問，例如「我花多少錢在五十嵐」）
# ----------------------------------------------------------------------

AI_QUERY_PROMPT_TEMPLATE = (
    "你是記帳助手，請根據以下帳目資料回答使用者的問題。\n"
    "回應需求：以繁體中文簡潔直接回答（150 字以內），"
    "盡量引用具體金額與日期；資料中沒有相關紀錄時，請誠實說明查無相關資料。\n"
    "不使用 markdown 格式。\n"
    "今日日期：%s\n"
    "%s\n"
    "使用者問題：%s"
)

AI_QUERY_MAX_RECORDS = 200  # 脈絡最多納入的帳目筆數（避免 prompt 過長）


def ai_build_query_context(records):
    """組出 AI 問答用脈絡：財務摘要 ＋ 帳目明細（取最新 N 筆）。"""
    summary = ai_build_advice_summary(records)
    recent = sorted(records, key=lambda r: r["id"])[-AI_QUERY_MAX_RECORDS:]
    lines = ["【帳目明細】（ID,日期,類型,分類,金額,備註,付款方式,幣別）"]
    for r in recent:
        type_name = "收入" if r["type"] == 1 else "支出"
        lines.append(
            f"{r['id']},{r['date']},{type_name},{r['category']},"
            f"{r['amount']:.2f},{r['note']},"
            f"{r.get('payment', '現金')},{r.get('currency', 'TWD')}")
    return summary + "\n\n" + "\n".join(lines)


def handle_ai_query(post, records, username=None):
    """處理 /api/ai-query：依目前帳目資料回答財務問題。

    任何失敗（未設定、連線逾時）都回傳 {"ok": False, "error": ...}；
    問答內容倚賴問題本身，無法提供本地 fallback。
    """
    question = post.get("question", "")
    if not isinstance(question, str) or not question.strip():
        return {"ok": False, "error": "請輸入問題，例如：「我花多少錢在五十嵐」。"}
    question = question.strip()[:200]

    if not records:
        return {"ok": False, "error": "尚無帳目記錄，請先新增帳目再提問。"}

    cfg = load_ai_config(username)
    if not cfg["base_url"]:
        return {"ok": False, "error": (
            "AI 服務未設定：可在「AI 助手 → AI 設定」填入自備端點，"
            "或請管理員設定 web/ai_config.json。")}

    prompt = AI_QUERY_PROMPT_TEMPLATE % (
        date.today().isoformat(), ai_build_query_context(records), question)
    content, err = ai_request(cfg, prompt)
    if err:
        return {"ok": False, "error": err}

    return {"ok": True, "answer": content.strip()}


# ----------------------------------------------------------------------
# 幣別換算：原由 C binary（src/currency.c）處理，已改以純 Python 實作，
# 不再依賴外部 binary 與 subprocess。
# ----------------------------------------------------------------------

# 與 C 版 include/currency.h 一致（順序即索引）
CURRENCY_CODES = ["TWD", "USD", "JPY", "EUR", "CNY",
                  "KRW", "HKD", "GBP", "SGD", "THB"]
CURRENCY_NAMES = {"TWD": "台幣", "USD": "美元", "JPY": "日圓", "EUR": "歐元",
                  "CNY": "人民幣", "KRW": "韓元", "HKD": "港幣",
                  "GBP": "英鎊", "SGD": "新加坡幣", "THB": "泰銖"}

RATE_API_URL = "https://open.er-api.com/v6/latest/USD"
RATE_TIMEOUT = 5          # 秒（與 C 版一致）
RATE_CACHE_PATH = os.path.join(DATA_DIR, "rates_cache.json")


def _extract_rate_table(raw_rates):
    """從 API／快取的 rates 物件抽出 10 種支援幣別的正數匯率表。"""
    if not isinstance(raw_rates, dict):
        return None
    table = {}
    for code in CURRENCY_CODES:
        val = raw_rates.get(code)
        if isinstance(val, (int, float)) and not isinstance(val, bool) and val > 0:
            table[code] = float(val)
    return table or None


def _fetch_rates_live():
    """線上取得匯率表；成功回 (rates_dict, "live")，失敗回 None。"""
    try:
        req = urllib.request.Request(
            RATE_API_URL, headers={"User-Agent": "SmartLedger/1.0"})
        with urllib.request.urlopen(req, timeout=RATE_TIMEOUT) as resp:
            if resp.status < 200 or resp.status >= 300:
                return None
            data = json.loads(resp.read().decode("utf-8"))
    except (urllib.error.URLError, OSError, ValueError):
        return None
    table = _extract_rate_table(data.get("rates"))
    if table is None:
        return None
    return table, "live"


def _load_rates_cache():
    """從本機快取檔讀取匯率表；成功回 (rates_dict, "cache")，失敗回 None。"""
    try:
        with open(RATE_CACHE_PATH, "r", encoding="utf-8") as f:
            data = json.load(f)
    except (OSError, ValueError):
        return None
    table = _extract_rate_table(data.get("rates"))
    if table is None:
        return None
    return table, "cache"


def _save_rates_cache(rates):
    """將匯率表寫入本機快取（線上成功後更新；失敗不影響主流程）。"""
    try:
        os.makedirs(DATA_DIR, exist_ok=True)
        with open(RATE_CACHE_PATH, "w", encoding="utf-8") as f:
            json.dump({"rates": rates}, f)
    except OSError:
        pass


def currency_rates():
    """取得完整匯率表（USD 基準）：先試線上，失敗退回本機快取。

    成功回 {"ok": True, "source": "live|cache", "rates": {...}, "currencies": [...]}；
    線上與快取皆失敗回 {"ok": False, "error": ...}。
    """
    result = _fetch_rates_live()
    if result is not None:
        rates, source = result
        _save_rates_cache(rates)   # 線上成功時更新離線快取
    else:
        result = _load_rates_cache()
        if result is None:
            return {"ok": False, "error": "無法取得匯率，請稍後再試。"}
        rates, source = result
    return {
        "ok": True,
        "source": source,
        "rates": rates,
        "currencies": [
            {"code": c, "name": CURRENCY_NAMES[c]} for c in CURRENCY_CODES],
    }


# 統計用匯率快取：避免每 5 秒輪詢 /api/stats 都向外部 API 抓取匯率。
# TTL 內直接用快取；超過 TTL 且重新整理失敗時，沿用舊值（離線快取兜底）。
_RATES_CACHE = {"ts": 0.0, "rates": None}
_RATES_TTL = 300  # 秒


def stats_rates():
    """取得供統計折算用的匯率表；回 (rates_dict 或 None, source)。"""
    now = time.time()
    if _RATES_CACHE["rates"] and now - _RATES_CACHE["ts"] < _RATES_TTL:
        return _RATES_CACHE["rates"], "cache"

    result = currency_rates()
    if result.get("ok") and isinstance(result.get("rates"), dict):
        _RATES_CACHE["ts"] = now
        _RATES_CACHE["rates"] = result["rates"]
        return result["rates"], result.get("source", "live")

    # 重新整理失敗：退回舊快取（可能為 None）
    return _RATES_CACHE["rates"], "stale" if _RATES_CACHE["rates"] else "none"


def to_twd(amount, currency, rates):
    """將某幣別金額折算為 TWD；無匯率表或不明幣別時原值返回。"""
    if not rates or currency in (None, "", "TWD"):
        return amount
    rate_cur = rates.get(currency)
    rate_twd = rates.get("TWD")
    if not rate_cur or not rate_twd:
        return amount
    return amount * rate_twd / rate_cur


def currency_convert(amount, from_code, to_code):
    """換算金額：以 Python 實作（原 C binary convert 模式）。

    先取得匯率表（線上優先、快取兜底），再經美元中換算：
    result = amount / rates[from] * rates[to]。
    """
    try:
        amount = float(amount)
    except (TypeError, ValueError):
        return {"ok": False, "error": "金額格式不正確。"}
    if amount <= 0:
        return {"ok": False, "error": "金額格式不正確。"}

    from_code = str(from_code).upper()
    to_code = str(to_code).upper()
    if from_code not in CURRENCY_CODES or to_code not in CURRENCY_CODES:
        return {"ok": False, "error": "不支援的幣別。"}

    result = currency_rates()
    rates = result.get("rates") if result.get("ok") else None
    if not isinstance(rates, dict):
        return {"ok": False, "error": "換算失敗，請稍後再試。"}
    rate_from = rates.get(from_code)
    rate_to = rates.get(to_code)
    if not rate_from or not rate_to:
        return {"ok": False, "error": "換算失敗，請稍後再試。"}

    converted = amount / rate_from * rate_to
    return {
        "ok": True,
        "source": result.get("source", "live"),
        "amount": amount,
        "from": from_code,
        "to": to_code,
        "result": converted,
        "from_name": CURRENCY_NAMES.get(from_code, from_code),
        "to_name": CURRENCY_NAMES.get(to_code, to_code),
    }


# ----------------------------------------------------------------------
# 決策轉盤：原由 C binary（src/wheel.c）處理，已改以純 Python 實作。
# ----------------------------------------------------------------------

WHEEL_MAX_OPTIONS = 20    # 與 C 版 include/wheel.h 一致
WHEEL_MAX_LEN = 64        # 單一選項最長位元組數（UTF-8）
WHEEL_OPTIONS_PATH = os.path.join(DATA_DIR, "wheel_options.txt")
# 預設選項：未建立選項檔時使用（與 C 版一致）
WHEEL_DEFAULTS = ["披薩", "壽司", "拉麵", "炸雞", "漢堡", "火鍋"]


def _validate_wheel_options(options):
    """驗證並清理轉盤選項清單。

    回傳 (cleaned_list, error)：error 為 None 時 cleaned 可用。
    """
    if not isinstance(options, list):
        return None, "選項格式不正確。"
    cleaned = []
    for o in options:
        o = str(o).strip()
        if not o:
            continue
        if "|" in o:
            return None, "選項不可包含「|」字元。"
        if len(o.encode("utf-8")) > WHEEL_MAX_LEN:
            return None, "單一選項不可超過 64 字元。"
        if o not in cleaned:      # 去除重複（保留首次出現順序）
            cleaned.append(o)
    if len(cleaned) > WHEEL_MAX_OPTIONS:
        return None, f"選項最多 {WHEEL_MAX_OPTIONS} 個。"
    return cleaned, None


def _load_wheel_options():
    """讀取轉盤選項：選項檔存在且非空則用之，否則回預設選項。"""
    options = []
    try:
        with open(WHEEL_OPTIONS_PATH, "r", encoding="utf-8") as f:
            for line in f:
                line = line.strip()
                if not line:
                    continue
                if len(options) >= WHEEL_MAX_OPTIONS:
                    break
                options.append(line)
    except OSError:
        pass
    return options or list(WHEEL_DEFAULTS)


def wheel_spin(options=None):
    """轉動決策轉盤：隨機選出一個選項（原 C binary spin 模式）。

    options 為 None（或空）時使用已儲存／預設選項；否則使用傳入選項。
    """
    if options:
        cleaned, err = _validate_wheel_options(options)
        if err:
            return {"ok": False, "error": err}
        opts = cleaned
    else:
        opts = _load_wheel_options()

    if not opts:
        return {"ok": False, "error": "轉盤選項不可為空。"}
    return {"ok": True, "winner": random.choice(opts), "options": opts}


def wheel_save_options(options):
    """儲存轉盤選項至 data/wheel_options.txt（原 C binary save_options 模式）。"""
    try:
        os.makedirs(DATA_DIR, exist_ok=True)
        with open(WHEEL_OPTIONS_PATH, "w", encoding="utf-8") as f:
            for o in options:
                f.write(f"{o}\n")
    except OSError:
        return {"ok": False, "error": "儲存選項失敗，請稍後再試。"}
    return {"ok": True, "count": len(options)}


# ----------------------------------------------------------------------
# HTTP 請求處理
# ----------------------------------------------------------------------

class LedgerHandler(BaseHTTPRequestHandler):

    def _send_json(self, data, status=200, extra_headers=None):
        body = json.dumps(data, ensure_ascii=False).encode("utf-8")
        self.send_response(status)
        self.send_header("Content-Type", "application/json; charset=utf-8")
        for key, value in (extra_headers or {}).items():
            self.send_header(key, value)
        self.send_header("Content-Length", str(len(body)))
        self.send_header("Access-Control-Allow-Origin", "*")
        self.end_headers()
        self.wfile.write(body)

    def _send_file(self, path, content_type):
        try:
            with open(path, "rb") as f:
                body = f.read()
            self.send_response(200)
            self.send_header("Content-Type", content_type)
            self.send_header("Content-Length", str(len(body)))
            # 地端伺服器：禁止快取，確保改版後瀏覽器立即載入新的 HTML/JS/CSS
            self.send_header("Cache-Control", "no-cache")
            self.end_headers()
            self.wfile.write(body)
        except FileNotFoundError:
            self.send_error(404, "File not found")

    def _read_body(self):
        length = int(self.headers.get("Content-Length", 0))
        if length == 0:
            return None
        raw = self.rfile.read(length)
        try:
            return json.loads(raw.decode("utf-8"))
        except (json.JSONDecodeError, UnicodeDecodeError):
            return None

    # ----- 登入 session -----

    def _session_username(self):
        """從 Cookie 解析 session，合法回傳 username，否則 None。"""
        for part in self.headers.get("Cookie", "").split(";"):
            part = part.strip()
            if part.startswith("session="):
                return verify_session_token(part[len("session="):])
        return None

    def _require_session(self):
        """Gate Check：已登入回傳 username；未登入回 401（API）或導向登入頁。"""
        username = self._session_username()
        if username:
            return username
        if self.path.startswith("/api/"):
            self._send_json({"ok": False, "error": "尚未登入，請先登入。"}, 401)
        else:
            self.send_response(302)
            self.send_header("Location", "/login?next=" + quote(self.path))
            self.end_headers()
        return None

    def _handle_login(self):
        data = self._read_body()
        if data is None:
            self._send_json({"ok": False, "error": "JSON 格式錯誤。"}, 400)
            return
        username = str(data.get("username", "")).strip().lower()
        password = str(data.get("password", ""))
        user = find_user(username)
        if not user or not verify_password(user, password):
            self._send_json({"ok": False, "error": "帳號或密碼錯誤。"}, 401)
            return
        token = make_session_token(username)
        self._send_json(
            {"ok": True, "user": {"username": username, "name": user["name"]}},
            extra_headers={"Set-Cookie":
                           f"session={token}; Path=/; HttpOnly; SameSite=Lax; "
                           f"Max-Age={SESSION_MAX_AGE}"})

    def _client_ip(self):
        """客戶端 IP（註冊限速用）：優先取 X-Forwarded-For（反向代理後方），
        否則取直接連線位址。"""
        xff = self.headers.get("X-Forwarded-For", "")
        if xff:
            return xff.split(",")[0].strip()
        return self.client_address[0] if self.client_address else "unknown"

    def _handle_register(self):
        """自助註冊：建立帳號（PBKDF2 雜湊密碼）並直接登入。

        帳目與照片自 data/records/<username>.csv 起完全獨立，
        註冊者之間互不可見。
        """
        data = self._read_body()
        if data is None:
            self._send_json({"ok": False, "error": "JSON 格式錯誤。"}, 400)
            return

        # 限速檢查：同 IP 短時間大量嘗試直接拒絕
        ip = self._client_ip()
        now = time.time()
        entry = _register_attempts.get(ip)
        if entry is None or now - entry[1] >= REGISTER_WINDOW_SECONDS:
            entry = [0, now]
            _register_attempts[ip] = entry
        if entry[0] >= REGISTER_MAX_ATTEMPTS:
            self._send_json(
                {"ok": False, "error": "註冊嘗試次數過多，請稍後再試。"}, 429)
            return
        entry[0] += 1

        username = str(data.get("username", "")).strip().lower()
        password = str(data.get("password", ""))
        confirm = str(data.get("confirm", ""))
        name = str(data.get("name", "")).strip() or username

        if not re.fullmatch(r"[a-z0-9_-]{3,20}", username):
            self._send_json(
                {"ok": False, "error":
                    "帳號須為 3–20 字元，僅限小寫字母、數字、連字號或底線。"},
                400)
            return
        if len(password) < 6:
            self._send_json({"ok": False, "error": "密碼至少須 6 字元。"}, 400)
            return
        if password != confirm:
            self._send_json({"ok": False, "error": "兩次輸入的密碼不一致。"}, 400)
            return
        if username in DEMO_USERS or find_user(username):
            self._send_json({"ok": False, "error": "此帳號已被使用。"}, 409)
            return

        users = load_users()
        salt = secrets.token_hex(16)
        users[username] = {"salt": salt,
                           "hash": hash_password(password, salt),
                           "name": name}
        try:
            save_users(users)
        except OSError as e:
            self._send_json({"ok": False, "error": f"註冊失敗：{e}"}, 500)
            return

        # 註冊成功即登入（同登入 API 的 session cookie）
        token = make_session_token(username)
        self._send_json(
            {"ok": True, "user": {"username": username, "name": name}},
            status=201,
            extra_headers={"Set-Cookie":
                           f"session={token}; Path=/; HttpOnly; SameSite=Lax; "
                           f"Max-Age={SESSION_MAX_AGE}"})

    def _handle_logout(self):
        for part in self.headers.get("Cookie", "").split(";"):
            part = part.strip()
            if part.startswith("session="):
                _REVOKED_TOKENS.add(part[len("session="):])
                break
        self._send_json({"ok": True},
                        extra_headers={"Set-Cookie":
                                       "session=; Path=/; HttpOnly; SameSite=Lax; Max-Age=0"})

    def _handle_me(self):
        username = self._session_username()
        if not username:
            self._send_json({"ok": False, "error": "尚未登入。"}, 401)
            return
        user = find_user(username) or {}
        self._send_json({"ok": True,
                         "user": {"username": username,
                                  "name": user.get("name", username)}})

    # ----- 需求⑤：自備 AI 設定 API -----

    def _handle_ai_settings_get(self):
        """回傳目前登入使用者的自備 AI 設定狀態（金鑰僅遮罩）。"""
        username = self._session_username()
        user_cfg = load_user_ai_config(username)
        builtin = load_ai_config()   # 不帶 username → 內建設定
        active = "user" if (user_cfg and user_cfg["base_url"]) else "builtin"
        self._send_json({
            "ok": True,
            "active": active,
            "base_url": user_cfg["base_url"] if user_cfg else "",
            "model": user_cfg["model"] if user_cfg else "",
            "api_key_masked": mask_api_key(user_cfg["api_key"]) if user_cfg else "",
            "timeout": user_cfg["timeout"] if user_cfg else AI_TIMEOUT_DEFAULT,
            "builtin_available": bool(builtin["base_url"]),
            "builtin_model": builtin["model"],
        })

    def _handle_ai_settings_post(self):
        """儲存自備 AI 設定；api_key 空白時保留已存金鑰（前端不回傳完整金鑰）。"""
        username = self._session_username()
        data = self._read_body()
        if data is None:
            self._send_json({"ok": False, "error": "JSON 格式錯誤。"}, 400)
            return
        existing = load_user_ai_config(username)
        api_key = data.get("api_key")
        if api_key is None or not str(api_key).strip():
            api_key = existing["api_key"] if existing else ""
        cfg, err = save_user_ai_config(
            username, data.get("base_url", ""), data.get("model", ""),
            api_key, data.get("timeout"))
        if err:
            self._send_json({"ok": False, "error": err}, 400)
            return
        self._send_json({"ok": True, "message": "AI 設定已儲存，之後的 AI 功能將使用此端點。",
                         "base_url": cfg["base_url"], "model": cfg["model"],
                         "api_key_masked": mask_api_key(cfg["api_key"])})

    def _handle_ai_settings_delete(self):
        """清除自備 AI 設定，退回內建 AI。"""
        username = self._session_username()
        removed = delete_user_ai_config(username)
        self._send_json({
            "ok": True, "removed": removed,
            "message": "已清除自備 AI 設定，改用內建 AI。" if removed
                       else "目前沒有自備 AI 設定。"})

    def _handle_ai_settings_test(self):
        """測試（尚未儲存的）自備 AI 設定：送一個極短 prompt 驗證連線。"""
        username = self._session_username()
        data = self._read_body() or {}
        existing = load_user_ai_config(username) or {}
        base_url = str(data.get("base_url") or existing.get("base_url", "")).strip()
        if not base_url:
            self._send_json({"ok": False, "error": "請先填入端點 URL。"}, 400)
            return
        if not base_url.startswith(("http://", "https://")):
            self._send_json({"ok": False, "error": "端點 URL 必須以 http:// 或 https:// 開頭。"}, 400)
            return
        api_key = data.get("api_key")
        if api_key is None or not str(api_key).strip():
            api_key = existing.get("api_key", "")
        cfg = {
            "base_url": base_url,
            "model": str(data.get("model") or existing.get("model") or "local-model").strip(),
            "api_key": str(api_key).strip(),
            "timeout": 30,   # 連線測試不須等滿 60 秒
        }
        content, err = ai_request(cfg, "請只回覆兩個字：連線成功")
        if err:
            self._send_json({"ok": False, "error": "連線測試失敗：" + err})
            return
        self._send_json({"ok": True,
                         "message": "連線成功！模型回應：" + content.strip()[:60]})

    def do_OPTIONS(self):
        # CORS preflight
        self.send_response(204)
        self.send_header("Access-Control-Allow-Origin", "*")
        self.send_header("Access-Control-Allow-Methods", "GET, POST, PUT, DELETE, OPTIONS")
        self.send_header("Access-Control-Allow-Headers", "Content-Type")
        self.end_headers()

    def do_GET(self):
        parsed = urlparse(self.path)
        path = parsed.path

        # 登入 Gate：除登入頁、靜態資源與 PWA 資源（manifest／service worker）外，
        # 所有路由都需要有效 session
        if (path != "/login" and not path.startswith("/static/")
                and path not in ("/manifest.webmanifest", "/sw.js")):
            if not self._require_session():
                return

        # 登入頁
        if path == "/login":
            self._send_file(
                os.path.join(WEB_DIR, "templates", "login.html"),
                "text/html; charset=utf-8")
            return

        # 需求⑥：帳目照片派送（在登入 Gate 之後＝需登入；
        # 同源 <img> 請求會自動附 cookie，前端無感）
        if path.startswith("/photos/"):
            filename = path[len("/photos/"):]
            # 檔名安全檢查：僅英數字與 _.-，且不含路徑穿越
            if not re.match(r"^[A-Za-z0-9_.-]+$", filename) or ".." in filename:
                self.send_error(400, "Invalid filename")
                return
            ctype = {
                ".jpg": "image/jpeg", ".jpeg": "image/jpeg",
                ".png": "image/png", ".webp": "image/webp",
            }.get(os.path.splitext(filename)[1].lower(),
                  "application/octet-stream")
            # 先找登入使用者的個人目錄，再回退共用目錄（相容移轉前舊照片）
            candidates = []
            session_user = self._session_username()
            if session_user:
                candidates.append(os.path.join(photo_dir(session_user), filename))
            candidates.append(os.path.join(PHOTO_DIR, filename))
            for p in candidates:
                if os.path.exists(p):
                    self._send_file(p, ctype)
                    return
            self.send_error(404, "Not found")
            return

        # API：目前登入使用者（前端啟動時檢查）
        if path == "/api/me":
            self._handle_me()
            return

        # API：需求⑤ 自備 AI 設定（金鑰以遮罩形式回傳）
        if path == "/api/ai-settings":
            self._handle_ai_settings_get()
            return

        # API：取得所有帳目（僅限登入者自己的帳目）
        if path == "/api/records":
            self._send_json(load_records(self._session_username()))
            return

        # API：CSV 匯出（F2，可選 ?start=YYYY-MM-DD&end=YYYY-MM-DD 區間篩選；
        # UTF-8 BOM＋attachment，Excel 開啟中文不亂碼）
        if path == "/api/records/export":
            username = self._session_username()
            qs = parse_qs(parsed.query)
            start = (qs.get("start", [None])[0] or "").strip() or None
            end = (qs.get("end", [None])[0] or "").strip() or None
            for label, value in (("start", start), ("end", end)):
                if value and _valid_date(value) is None:
                    self._send_json({"error": f"{label} 須為 YYYY-MM-DD 格式"}, 400)
                    return
            records = [r for r in load_records(username)
                       if (not start or r["date"] >= start)
                       and (not end or r["date"] <= end)]
            body = build_records_csv(records).encode("utf-8")
            fname = f"smartledger_{_safe_username(username)}"
            if start or end:
                fname += f"_{start or 'all'}_{end or 'all'}"
            self.send_response(200)
            self.send_header("Content-Type", "text/csv; charset=utf-8")
            self.send_header("Content-Disposition",
                             f'attachment; filename="{fname}.csv"')
            self.send_header("Content-Length", str(len(body)))
            self.send_header("Access-Control-Allow-Origin", "*")
            self.end_headers()
            self.wfile.write(body)
            return

        # API：取得統計資料（給圖表用）；可帶 ?start=YYYY-MM-DD&end=YYYY-MM-DD 篩選區間
        if path == "/api/stats":
            qs = parse_qs(parsed.query)
            start = qs.get("start", [None])[0] or None
            end = qs.get("end", [None])[0] or None
            self._send_json(self._build_stats(start, end))
            return

        # API：月度統計（對應 C 版選項 8）
        if path == "/api/monthly":
            self._send_json(monthly_stats(load_records(self._session_username())))
            return

        # API：分類清單（與 C 版 categories.txt 互通）
        if path == "/api/categories":
            self._send_json(load_categories())
            return

        # API：幣別匯率表（含離線快取 fallback）
        if path == "/api/rates":
            self._send_json(currency_rates())
            return

        # API：取得轉盤目前選項（僅取選項清單）
        if path == "/api/wheel":
            result = wheel_spin()
            if not result.get("ok"):
                self._send_json(result, 500)
                return
            self._send_json({"ok": True, "options": result["options"]})
            return

        # API：分類圖示（預設＋自訂合併，僅含仍存在的分類）
        if path == "/api/category_icons":
            self._send_json({"ok": True,
                             "icons": merged_category_icons(load_categories())})
            return

        # API：報表匯出（對應 C 版選項 9，寫入 data/report/<username>.txt）
        if path == "/api/report":
            username = self._session_username()
            records = load_records(username)
            text = build_report(records, load_categories())
            try:
                report_path = os.path.join(
                    DATA_DIR, "report", _safe_username(username) + ".txt")
                os.makedirs(os.path.dirname(report_path), exist_ok=True)
                with open(report_path, "w", encoding="utf-8") as f:
                    f.write(text)
            except OSError as e:
                self._send_json({"error": f"Write failed: {e}"}, 500)
                return
            self._send_json({"ok": True,
                             "path": f"data/report/{_safe_username(username)}.txt",
                             "report": text})
            return

        # ===== 分帳 API（資料存於 data/shared/，與個人記帳無關） =====
        if path == "/api/groups":
            # 需求③：只回傳目前登入帳號「有成員身分」的群組
            username = self._session_username()
            member_name = display_name(username) if username else None
            self._send_json(split_store.list_groups(member_name))
            return

        if path.startswith("/api/groups/"):
            parts = path.split("/")
            # /api/groups/<gid> 或 /api/groups/<gid>/expenses
            if len(parts) >= 4 and parts[3].isdigit():
                gid = int(parts[3])
                if len(parts) == 4:
                    owner_key = parse_qs(parsed.query).get("owner_key", [None])[0]
                    # F1：帶入匯率表，多幣別支出折算 TWD 計算分帳與結算
                    rates, _rates_source = stats_rates()
                    detail = split_store.get_group_detail(gid, owner_key, rates)
                    if detail is None:
                        self._send_json({"error": "Group not found"}, 404)
                    else:
                        self._send_json(detail)
                    return
                self.send_error(404, "Not found")
                return

        if path.startswith("/api/join/"):
            token = path[len("/api/join/"):]
            group = split_store.find_group_by_token(token)
            if group is None:
                self._send_json({"error": "Share link is invalid"}, 404)
                return
            members = [m for m in split_store.load_members()
                       if m["group_id"] == group["group_id"]]
            # 加入時以登入帳號名稱為成員名（不再手動填暱稱）
            username = self._session_username()
            self._send_json({
                "group_id": group["group_id"],
                "name": group["name"],
                "account_name": display_name(username) if username else "",
                "members": [{"member_id": m["member_id"], "name": m["name"]}
                            for m in members],
            })
            return

        # 加入頁面：好友開啟分享連結 /join/<token> 時服務
        if path.startswith("/join/"):
            self._send_file(
                os.path.join(WEB_DIR, "templates", "join.html"),
                "text/html; charset=utf-8")
            return

        # PWA：manifest 與 service worker 需挂在根路徑（scope 才涵蓋全站）
        if path == "/manifest.webmanifest":
            self._send_file(
                os.path.join(WEB_DIR, "static", "manifest.webmanifest"),
                "application/manifest+json; charset=utf-8")
            return
        if path == "/sw.js":
            self._send_file(
                os.path.join(WEB_DIR, "static", "sw.js"),
                "application/javascript; charset=utf-8")
            return

        # 靜態檔案
        if path == "/" or path == "/index.html":
            self._send_file(
                os.path.join(WEB_DIR, "templates", "index.html"),
                "text/html; charset=utf-8")
            return

        # /static/... 對應 web/static/...
        if path.startswith("/static/"):
            rel = path[len("/static/"):]
            full = os.path.join(WEB_DIR, "static", rel)
            # 安全檢查：解析後必須落在 web/static/ 內，避免 ../ 讀到伺服器原始碼
            static_root = os.path.abspath(os.path.join(WEB_DIR, "static"))
            resolved = os.path.abspath(full)
            if not (resolved == static_root or resolved.startswith(static_root + os.sep)):
                self.send_error(403, "Forbidden")
                return
            ctype = self._guess_type(full)
            self._send_file(full, ctype)
            return

        self.send_error(404, "Not found")

    def do_POST(self):
        parsed = urlparse(self.path)

        # 登入 Gate：除登入／註冊 API 外，所有 POST 路由都需要有效 session
        if parsed.path not in ("/api/login", "/api/register"):
            if not self._require_session():
                return

        if parsed.path == "/api/login":
            self._handle_login()
            return

        if parsed.path == "/api/register":
            self._handle_register()
            return

        if parsed.path == "/api/logout":
            self._handle_logout()
            return

        if parsed.path == "/api/categories":
            self._handle_categories_post()
            return

        # 需求⑤：自備 AI 設定（測試連線需先於儲存路由判斷）
        if parsed.path == "/api/ai-settings/test":
            self._handle_ai_settings_test()
            return

        if parsed.path == "/api/ai-settings":
            self._handle_ai_settings_post()
            return

        if parsed.path == "/api/ai-parse":
            data = self._read_body()
            if data is None:
                self._send_json({"error": "Invalid JSON"}, 400)
                return
            self._send_json(handle_ai_parse(data, self._session_username()))
            return

        if parsed.path == "/api/ai-advice":
            # 不需要請求<body>：直接使用目前帳目資料產生分析
            self._send_json(handle_ai_advice(load_records(self._session_username()),
                                             self._session_username()))
            return

        if parsed.path == "/api/ai-query":
            data = self._read_body()
            if data is None:
                self._send_json({"error": "Invalid JSON"}, 400)
                return
            self._send_json(handle_ai_query(data, load_records(self._session_username()),
                                            self._session_username()))
            return

        # API：幣別換算
        if parsed.path == "/api/convert":
            data = self._read_body()
            if data is None:
                self._send_json({"error": "Invalid JSON"}, 400)
                return
            try:
                amount = float(data.get("amount", 0))
            except (TypeError, ValueError):
                self._send_json({"ok": False, "error": "金額格式不正確。"}, 400)
                return
            if amount <= 0:
                self._send_json({"ok": False, "error": "金額必須為正數。"}, 400)
                return
            from_code = str(data.get("from", "")).upper()
            to_code = str(data.get("to", "")).upper()
            if from_code not in CURRENCY_CODES or to_code not in CURRENCY_CODES:
                self._send_json({"ok": False, "error": "不支援的幣別。"}, 400)
                return
            self._send_json(currency_convert(amount, from_code, to_code))
            return

        # API：轉動決策轉盤（可帶自訂選項）
        if parsed.path == "/api/wheel/spin":
            data = self._read_body()
            if data is None:
                self._send_json({"error": "Invalid JSON"}, 400)
                return
            options = data.get("options")
            if options is not None:
                options, err = _validate_wheel_options(options)
                if err:
                    self._send_json({"ok": False, "error": err}, 400)
                    return
            self._send_json(wheel_spin(options))
            return

        # API：儲存轉盤選項
        if parsed.path == "/api/wheel/options":
            data = self._read_body()
            if data is None:
                self._send_json({"error": "Invalid JSON"}, 400)
                return
            options, err = _validate_wheel_options(data.get("options"))
            if err:
                self._send_json({"ok": False, "error": err}, 400)
                return
            if not options:
                self._send_json({"ok": False, "error": "選項不可空白。"}, 400)
                return
            self._send_json(wheel_save_options(options))
            return

        # ===== 分帳 API =====
        if parsed.path == "/api/groups":
            data = self._read_body()
            if data is None:
                self._send_json({"error": "Invalid JSON"}, 400)
                return
            # 建立者名稱直接取登入帳號，確保成員身分與帳號綁定
            username = self._session_username()
            result, err = split_store.create_group(
                data.get("name", ""), display_name(username))
            if err:
                self._send_json({"error": err}, 400)
                return
            self._send_json(result, 201)
            return

        if parsed.path.startswith("/api/join/"):
            token = parsed.path[len("/api/join/"):]
            if split_store.find_group_by_token(token) is None:
                self._send_json({"error": "Share link is invalid"}, 404)
                return
            self._read_body()   # body 可為空，成員名稱改以登入帳號為準
            # 加入者名稱直接取登入帳號（同名的重複加入會自動沿用既有成員）
            username = self._session_username()
            result, err = split_store.join_by_token(
                token, display_name(username))
            if err:
                self._send_json({"error": err}, 400)
                return
            self._send_json(result, 201)
            return

        # 分帳 AI 智能記帳：解析自然語言成多筆支出（前端預覽確認後新增）
        if parsed.path.startswith("/api/groups/") and \
                parsed.path.endswith("/ai-parse"):
            parts = parsed.path.split("/")
            if len(parts) >= 5 and parts[3].isdigit():
                data = self._read_body()
                if data is None:
                    self._send_json({"error": "Invalid JSON"}, 400)
                    return
                data["gid"] = int(parts[3])
                self._send_json(handle_split_ai_parse(
                    data, self._session_username()))
                return

        if parsed.path.startswith("/api/groups/") and \
                parsed.path.endswith("/expenses"):
            parts = parsed.path.split("/")
            if len(parts) >= 5 and parts[3].isdigit():
                data = self._read_body()
                if data is None:
                    self._send_json({"error": "Invalid JSON"}, 400)
                    return
                # F1：幣別白名單驗證（未填＝TWD；非法代碼明確退件）
                currency = str(data.get("currency") or "").strip().upper()
                if currency and currency not in CURRENCY_CODES:
                    self._send_json({"error": "不支援的幣別。"}, 400)
                    return
                data["currency"] = currency or "TWD"
                expense, err = split_store.add_expense(int(parts[3]), data)
                if err:
                    self._send_json({"error": err}, 400)
                    return
                self._send_json({"ok": True, "expense": expense}, 201)
                return

        # ===== F2：CSV 匯入（預覽比對 → 確認後寫入，ID 重新配號） =====

        # 匯入預覽：body {"csv": "<檔案文字>"}；只解析驗證、不落盤
        if parsed.path == "/api/records/import/preview":
            data = self._read_body()
            if data is None:
                self._send_json({"error": "Invalid JSON"}, 400)
                return
            text = data.get("csv", "")
            if not isinstance(text, str) or not text.strip():
                self._send_json({"error": "缺少 CSV 內容。"}, 400)
                return
            if len(text) > 4 * 1024 * 1024:   # 4MB 上限，避免超大檔案
                self._send_json({"error": "檔案過大（上限 4MB）。"}, 400)
                return
            rows, errors = parse_import_csv(text)
            self._send_json({"ok": True,
                             "valid_count": len(rows),
                             "error_count": len(errors),
                             "records": rows,
                             "errors": errors[:200]})
            return

        # 匯入確認：body {"records": [...]}；每筆重新驗證＋重新配號後寫入
        if parsed.path == "/api/records/import/confirm":
            data = self._read_body()
            if data is None:
                self._send_json({"error": "Invalid JSON"}, 400)
                return
            incoming = data.get("records")
            if not isinstance(incoming, list) or not incoming:
                self._send_json({"error": "沒有可匯入的資料。"}, 400)
                return
            username = self._session_username()
            records = load_records(username)
            nid = next_id(records)   # 避開 ID 衝突：一律由最大流水號 +1 起算
            imported = 0
            for row in incoming[:MAX_IMPORT_ROWS]:
                if not isinstance(row, dict):
                    continue
                rec, err = validate_import_row(row)
                if err:
                    continue
                rec["id"] = nid
                records.append(rec)
                nid += 1
                imported += 1
            if not imported:
                self._send_json({"error": "沒有通過驗證的資料。"}, 400)
                return
            save_records(records, username)
            self._send_json({"ok": True, "imported": imported}, 201)
            return

        if parsed.path != "/api/records":
            self.send_error(404, "Not found")
            return

        data = self._read_body()
        if data is None:
            self._send_json({"error": "Invalid JSON"}, 400)
            return

        records = load_records(self._session_username())
        rec = {
            "id": next_id(records),
            "date": str(data.get("date", "")),
            "type": int(data.get("type", 0)),
            "category": str(data.get("category", "其他")),
            "amount": float(data.get("amount", 0)),
            "note": str(data.get("note", "")),
            "payment": normalize_payment(data.get("payment", "")),
            "currency": normalize_currency(data.get("currency", "")),
            "photo": "",
            # 時間戳：新增時同時記錄建立與編輯時間
            "created_at": now_str(),
            "updated_at": now_str(),
        }

        # 需求⑥：帳目可附一張照片（前端送 data URI）
        if data.get("photo_data"):
            filename, err = save_photo(rec["id"], data["photo_data"],
                                       username=self._session_username())
            if err:
                self._send_json({"error": err}, 400)
                return
            rec["photo"] = filename

        records.append(rec)
        save_records(records, self._session_username())
        self._send_json({"ok": True, "record": rec}, 201)

    def do_PUT(self):
        parsed = urlparse(self.path)

        # 登入 Gate：PUT 皆為修改操作，必須已登入
        if not self._require_session():
            return

        # 修改分類圖示：body {"name": "旅行", "icon": "✈️"}；icon 空字串＝移除自訂圖示
        if parsed.path == "/api/category_icons":
            data = self._read_body()
            if data is None:
                self._send_json({"error": "Invalid JSON"}, 400)
                return

            name = str(data.get("name", "")).strip()
            icon = str(data.get("icon", "")).strip()
            if not name:
                self._send_json({"error": "Category name required"}, 400)
                return
            if name not in load_categories():
                self._send_json({"error": "Category not found"}, 404)
                return
            if len(icon) > 8:
                self._send_json({"error": "Icon too long (max 8)"}, 400)
                return

            icons = load_category_icons()
            if icon:
                icons[name] = icon
            else:
                icons.pop(name, None)
            save_category_icons(icons)
            self._send_json({"ok": True,
                             "icons": merged_category_icons(load_categories())})
            return

        # 分帳：建立者重新命名群組（需求②）
        # 路徑 /api/groups/<gid>；body {"name": "新名稱", "owner_key": "..."}
        if parsed.path.startswith("/api/groups/"):
            parts = parsed.path.split("/")
            if len(parts) == 4 and parts[3].isdigit():
                data = self._read_body()
                if data is None:
                    self._send_json({"error": "Invalid JSON"}, 400)
                    return
                group, err = split_store.rename_group(
                    int(parts[3]),
                    data.get("owner_key"),
                    data.get("name"))
                if err:
                    self._send_json({"error": err}, 403)
                    return
                self._send_json({"ok": True, "group": {
                    "group_id": group["group_id"],
                    "name": group["name"],
                }})
                return

        if not parsed.path.startswith("/api/records/"):
            self.send_error(404, "Not found")
            return

        try:
            target_id = int(parsed.path.rsplit("/", 1)[-1])
        except ValueError:
            self.send_error(400, "Invalid id")
            return

        data = self._read_body()
        if data is None:
            self._send_json({"error": "Invalid JSON"}, 400)
            return

        records = load_records(self._session_username())
        for r in records:
            if r["id"] == target_id:
                r["date"] = str(data.get("date", r["date"]))
                r["type"] = int(data.get("type", r["type"]))
                r["category"] = str(data.get("category", r["category"]))
                r["amount"] = float(data.get("amount", r["amount"]))
                r["note"] = str(data.get("note", r["note"]))
                if "payment" in data:
                    r["payment"] = normalize_payment(data.get("payment"))
                if "currency" in data:
                    r["currency"] = normalize_currency(data.get("currency"))
                # 需求⑥：照片更新——送新照片＝取代（舊檔自動清除）；
                # photo 明確為空字串＝移除照片
                if data.get("photo_data"):
                    filename, err = save_photo(
                        target_id, data["photo_data"], r.get("photo", ""),
                        username=self._session_username())
                    if err:
                        self._send_json({"error": err}, 400)
                        return
                    r["photo"] = filename
                elif data.get("photo") == "":
                    delete_photo(r.get("photo", ""), self._session_username())
                    r["photo"] = ""
                # 時間戳：任何修改都更新「上次編輯時間」
                r["updated_at"] = now_str()
                save_records(records, self._session_username())
                self._send_json({"ok": True, "record": r})
                return

        self._send_json({"error": "Record not found"}, 404)

    def do_DELETE(self):
        parsed = urlparse(self.path)

        # 登入 Gate：DELETE 皆為刪除操作，必須已登入
        if not self._require_session():
            return

        if parsed.path == "/api/categories":
            self._handle_categories_delete()
            return

        # 需求⑤：清除自備 AI 設定（退回內建 AI）
        if parsed.path == "/api/ai-settings":
            self._handle_ai_settings_delete()
            return

        # 刪除分帳支出：路徑 /api/groups/<gid>/expenses/<eid>
        # ?member_id=...（新增者本人）或 ?owner_key=...（建立者）
        if parsed.path.startswith("/api/groups/") and \
                "/expenses/" in parsed.path:
            parts = parsed.path.split("/")
            if len(parts) >= 6 and parts[3].isdigit() and parts[5].isdigit():
                qs = parse_qs(parsed.query)
                member_id = qs.get("member_id", [None])[0]
                owner_key = qs.get("owner_key", [None])[0]
                ok, err = split_store.delete_expense(
                    int(parts[3]), int(parts[5]), member_id, owner_key)
                if not ok:
                    self._send_json({"error": err}, 403)
                    return
                self._send_json({"ok": True})
                return

        # 刪除分帳群組（需求②，僅建立者）：路徑 /api/groups/<gid>?owner_key=...
        # 注意：需在支出刪除路由之前判斷，但支出路徑含 /expenses/ 不受影響
        if parsed.path.startswith("/api/groups/"):
            parts = parsed.path.split("/")
            if len(parts) == 4 and parts[3].isdigit():
                owner_key = parse_qs(parsed.query).get("owner_key", [None])[0]
                ok, err = split_store.delete_group(int(parts[3]), owner_key)
                if not ok:
                    self._send_json({"error": err}, 403)
                    return
                self._send_json({"ok": True})
                return

        # 批次刪除：DELETE /api/records（無尾Slash），body {"ids": [1, 2, ...]}
        # 一筆筆清掉對應照片檔後整批移除，回傳實際刪除筆數
        if parsed.path == "/api/records":
            data = self._read_body()
            if data is None:
                self._send_json({"error": "Invalid JSON"}, 400)
                return
            ids_raw = data.get("ids")
            if not isinstance(ids_raw, list) or not ids_raw:
                self._send_json({"error": "缺少要刪除的 ID 清單。"}, 400)
                return
            try:
                ids = {int(i) for i in ids_raw}
            except (TypeError, ValueError):
                self._send_json({"error": "ID 格式錯誤。"}, 400)
                return
            username = self._session_username()
            records = load_records(username)
            deleted = 0
            kept = []
            for r in records:
                if r["id"] in ids:
                    delete_photo(r.get("photo", ""), username)
                    deleted += 1
                else:
                    kept.append(r)
            if not deleted:
                self._send_json({"error": "沒有找到符合的帳目。"}, 404)
                return
            save_records(kept, username)
            self._send_json({"ok": True, "deleted": deleted})
            return

        if not parsed.path.startswith("/api/records/"):
            self.send_error(404, "Not found")
            return

        try:
            target_id = int(parsed.path.rsplit("/", 1)[-1])
        except ValueError:
            self.send_error(400, "Invalid id")
            return

        records = load_records(self._session_username())
        target = next((r for r in records if r["id"] == target_id), None)
        if target is None:
            self._send_json({"error": "Record not found"}, 404)
            return

        # 需求⑥：帳目刪除時一併清掉附上的照片檔
        delete_photo(target.get("photo", ""), self._session_username())

        new_records = [r for r in records if r["id"] != target_id]
        save_records(new_records, self._session_username())
        self._send_json({"ok": True})

    # ------------------------------------------------------------------
    # 分類管理（與 C 版共用 data/categories.txt）
    # ------------------------------------------------------------------

    def _handle_categories_post(self):
        """新增一個分類：body {"name": "旅行", "icon": "✈️"}（icon 可省略）。"""
        data = self._read_body()
        if data is None:
            self._send_json({"error": "Invalid JSON"}, 400)
            return

        name = str(data.get("name", "")).strip()
        if not name:
            self._send_json({"error": "Category name required"}, 400)
            return
        if len(name) > 31:
            self._send_json({"error": "Category name too long (max 31)"}, 400)
            return

        categories = load_categories()
        if name in categories:
            self._send_json({"error": "Category already exists"}, 409)
            return
        if len(categories) >= MAX_CATEGORIES:
            self._send_json({"error": f"Max {MAX_CATEGORIES} categories"}, 400)
            return

        categories.append(name)
        save_categories(categories)

        # 有附圖示一併寫入（限短字串，前端僅從固定選板送出）
        icon = str(data.get("icon", "")).strip()
        if icon and len(icon) <= 8:
            icons = load_category_icons()
            icons[name] = icon
            save_category_icons(icons)

        self._send_json({"ok": True, "categories": categories}, 201)

    def _handle_categories_delete(self):
        """刪除分類：?name=旅行。至少保留一個分類（對應 C 版 min-1 保護）。"""
        parsed = urlparse(self.path)
        qs = parse_qs(parsed.query)
        name = qs.get("name", [""])[0].strip()
        if not name:
            self._send_json({"error": "Missing name"}, 400)
            return

        categories = load_categories()
        if name not in categories:
            self._send_json({"error": "Category not found"}, 404)
            return
        if len(categories) <= 1:
            self._send_json({"error": "At least one category required"}, 400)
            return

        categories.remove(name)
        save_categories(categories)

        # 一併清除該分類的自訂圖示（預設圖示會隨分類消失自動不顯示）
        icons = load_category_icons()
        if name in icons:
            del icons[name]
            save_category_icons(icons)

        self._send_json({"ok": True, "categories": categories})

    # ------------------------------------------------------------------
    # 輔助
    # ------------------------------------------------------------------

    def _build_stats(self, start=None, end=None):
        """彙整各分類支出與總收支，供前端圖表使用。

        start／end（YYYY-MM-DD）可選：只統計該日期區間（含）內的帳目。
        非 TWD 帳目以匯率表（含離線快取）折算為 TWD 後再加總。
        """
        records = load_records(self._session_username())
        if start:
            records = [r for r in records if r["date"] >= start]
        if end:
            records = [r for r in records if r["date"] <= end]

        rates, rates_source = stats_rates()

        total_income = 0.0
        total_expense = 0.0
        by_category = {}

        for r in records:
            amt_twd = to_twd(r["amount"], r.get("currency", "TWD"), rates)
            if r["type"] == 1:  # 收入
                total_income += amt_twd
            else:  # 支出
                total_expense += amt_twd
                cat = r["category"]
                by_category[cat] = by_category.get(cat, 0.0) + amt_twd

        return {
            "total_income": total_income,
            "total_expense": total_expense,
            "balance": total_income - total_expense,
            "count": len(records),
            "by_category": [
                {"category": k, "amount": v}
                for k, v in sorted(by_category.items(), key=lambda x: -x[1])
            ],
            "rates_source": rates_source,
        }

    def _guess_type(self, path):
        if path.endswith(".html"):
            return "text/html; charset=utf-8"
        if path.endswith(".css"):
            return "text/css; charset=utf-8"
        if path.endswith(".js"):
            return "application/javascript; charset=utf-8"
        if path.endswith(".json"):
            return "application/json; charset=utf-8"
        if path.endswith(".webmanifest"):
            return "application/manifest+json; charset=utf-8"
        if path.endswith(".png"):
            return "image/png"
        if path.endswith(".svg"):
            return "image/svg+xml"
        return "application/octet-stream"

    def log_message(self, format, *args):
        # 簡化日誌輸出
        sys.stderr.write("[web] %s\n" % (args[0] if args else ""))


def main():
    server = HTTPServer(("0.0.0.0", PORT), LedgerHandler)
    print("=" * 50)
    print("  SmartLedger-C Web 前端")
    print("=" * 50)
    print(f"  資料檔：{CSV_PATH}")
    print(f"  啟動成功！請用瀏覽器打開：")
    print(f"  http://localhost:{PORT}")
    print(f"  按 Ctrl+C 結束")
    print("=" * 50)
    try:
        server.serve_forever()
    except KeyboardInterrupt:
        print("\n  伺服器已結束。")
        server.server_close()


if __name__ == "__main__":
    main()