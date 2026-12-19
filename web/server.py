#!/usr/bin/env python3
"""
SmartLedger-C Web 前端伺服器。

使用 Python 內建的 http.server，不需要額外安裝任何套件。
與 C 程式共用同一份 data/records.csv，兩者可互通。

啟動方式：
    python3 web/server.py
    然後瀏覽器打開 http://localhost:8080
"""

import csv
import json
import os
import sys
from http.server import BaseHTTPRequestHandler, HTTPServer
from urllib.parse import urlparse, parse_qs

# 路徑設定：web/server.py 的上層是專案根目錄
BASE_DIR = os.path.dirname(os.path.dirname(os.path.abspath(__file__)))
DATA_DIR = os.path.join(BASE_DIR, "data")
CSV_PATH = os.path.join(DATA_DIR, "records.csv")
WEB_DIR = os.path.join(BASE_DIR, "web")

PORT = 8080

# 與 C 版 ui.c 的分類選單一致
DEFAULT_CATEGORIES = ["飲食", "交通", "娛樂", "居住", "醫療", "購物", "薪資", "其他"]

# 與 C 版共用的自訂分類檔（data/categories.txt，一行一個分類）
CATEGORIES_PATH = os.path.join(DATA_DIR, "categories.txt")
MAX_CATEGORIES = 32


# ----------------------------------------------------------------------
# CSV 讀寫（與 C 版 ledger.c 的格式一致：id,date,type,category,amount,note）
# ----------------------------------------------------------------------

def load_records():
    """讀取 records.csv，回傳帳目列表。檔案不存在時回傳空列表。"""
    records = []
    if not os.path.exists(CSV_PATH):
        return records

    with open(CSV_PATH, "r", encoding="utf-8", newline="") as f:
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
                })
            except (KeyError, ValueError):
                # 跳過格式錯誤的列，避免整個伺服器掛掉
                continue
    return records


def save_records(records):
    """將帳目列表寫回 records.csv。"""
    os.makedirs(DATA_DIR, exist_ok=True)
    with open(CSV_PATH, "w", encoding="utf-8", newline="") as f:
        writer = csv.writer(f)
        writer.writerow(["id", "date", "type", "category", "amount", "note"])
        for r in records:
            writer.writerow([
                r["id"],
                r["date"],
                r["type"],
                r["category"],
                f"{r['amount']:.2f}",
                r["note"],
            ])


def next_id(records):
    """回傳目前最大流水號 +1。"""
    if not records:
        return 1
    return max(r["id"] for r in records) + 1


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
    lines.append("ID,日期,類型,分類,金額,備註")
    for r in sorted(records, key=lambda x: x["id"]):
        type_name = "收入" if r["type"] == 1 else "支出"
        lines.append(
            f"{r['id']},{r['date']},{type_name},{r['category']},"
            f"{r['amount']:.2f},{r['note']}")
    lines.append("")
    return "\n".join(lines)


# ----------------------------------------------------------------------
# HTTP 請求處理
# ----------------------------------------------------------------------

class LedgerHandler(BaseHTTPRequestHandler):

    def _send_json(self, data, status=200):
        body = json.dumps(data, ensure_ascii=False).encode("utf-8")
        self.send_response(status)
        self.send_header("Content-Type", "application/json; charset=utf-8")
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

        # API：取得所有帳目
        if path == "/api/records":
            self._send_json(load_records())
            return

        # API：取得統計資料（給圖表用）
        if path == "/api/stats":
            self._send_json(self._build_stats())
            return

        # API：月度統計（對應 C 版選項 8）
        if path == "/api/monthly":
            self._send_json(monthly_stats(load_records()))
            return

        # API：分類清單（與 C 版 categories.txt 互通）
        if path == "/api/categories":
            self._send_json(load_categories())
            return

        # API：報表匯出（對應 C 版選項 9，寫入 data/report.txt）
        if path == "/api/report":
            records = load_records()
            text = build_report(records, load_categories())
            try:
                os.makedirs(DATA_DIR, exist_ok=True)
                with open(os.path.join(DATA_DIR, "report.txt"), "w",
                          encoding="utf-8") as f:
                    f.write(text)
            except OSError as e:
                self._send_json({"error": f"Write failed: {e}"}, 500)
                return
            self._send_json({"ok": True, "path": "data/report.txt",
                            "report": text})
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

        if parsed.path == "/api/categories":
            self._handle_categories_post()
            return

        if parsed.path != "/api/records":
            self.send_error(404, "Not found")
            return

        data = self._read_body()
        if data is None:
            self._send_json({"error": "Invalid JSON"}, 400)
            return

        records = load_records()
        rec = {
            "id": next_id(records),
            "date": str(data.get("date", "")),
            "type": int(data.get("type", 0)),
            "category": str(data.get("category", "其他")),
            "amount": float(data.get("amount", 0)),
            "note": str(data.get("note", "")),
        }
        records.append(rec)
        save_records(records)
        self._send_json({"ok": True, "record": rec}, 201)

    def do_PUT(self):
        parsed = urlparse(self.path)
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

        records = load_records()
        for r in records:
            if r["id"] == target_id:
                r["date"] = str(data.get("date", r["date"]))
                r["type"] = int(data.get("type", r["type"]))
                r["category"] = str(data.get("category", r["category"]))
                r["amount"] = float(data.get("amount", r["amount"]))
                r["note"] = str(data.get("note", r["note"]))
                save_records(records)
                self._send_json({"ok": True, "record": r})
                return

        self._send_json({"error": "Record not found"}, 404)

    def do_DELETE(self):
        parsed = urlparse(self.path)

        if parsed.path == "/api/categories":
            self._handle_categories_delete()
            return

        if not parsed.path.startswith("/api/records/"):
            self.send_error(404, "Not found")
            return

        try:
            target_id = int(parsed.path.rsplit("/", 1)[-1])
        except ValueError:
            self.send_error(400, "Invalid id")
            return

        records = load_records()
        new_records = [r for r in records if r["id"] != target_id]
        if len(new_records) == len(records):
            self._send_json({"error": "Record not found"}, 404)
            return

        save_records(new_records)
        self._send_json({"ok": True})

    # ------------------------------------------------------------------
    # 分類管理（與 C 版共用 data/categories.txt）
    # ------------------------------------------------------------------

    def _handle_categories_post(self):
        """新增一個分類：body {"name": "旅行"}。"""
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
        self._send_json({"ok": True, "categories": categories})

    # ------------------------------------------------------------------
    # 輔助
    # ------------------------------------------------------------------

    def _build_stats(self):
        """彙整各分類支出與總收支，供前端圖表使用。"""
        records = load_records()
        total_income = 0.0
        total_expense = 0.0
        by_category = {}

        for r in records:
            if r["type"] == 1:  # 收入
                total_income += r["amount"]
            else:  # 支出
                total_expense += r["amount"]
                cat = r["category"]
                by_category[cat] = by_category.get(cat, 0.0) + r["amount"]

        return {
            "total_income": total_income,
            "total_expense": total_expense,
            "balance": total_income - total_expense,
            "count": len(records),
            "by_category": [
                {"category": k, "amount": v}
                for k, v in sorted(by_category.items(), key=lambda x: -x[1])
            ],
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