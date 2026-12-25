#!/usr/bin/env python3
"""
SmartLedger-C 分帳（群組共同支出）資料模組。

與個人記帳完全獨立：所有群組資料存放於 data/shared/ 目錄，
不讀寫 data/records.csv，因此不影響個人記帳與 C 版程式。

儲存檔案：
    data/shared/groups.csv    group_id,name,created_at,token,owner_key
    data/shared/members.csv   group_id,member_id,name,joined_at
    data/shared/expenses.csv  expense_id,group_id,date,category,amount,currency,
                              note,payer_id,splits,created_by

splits 為「共同分攤成員」的 member_id JSON 陣列（所選成員平均拆分）。
currency：支出幣別（F1 多幣別支援），舊資料無此欄時視為 TWD；
          分帳與結算一律折算為 TWD 計算（匯率表由 server 傳入）。
token     ：分享連結用亂數碼（/join/<token>），僅建立者可見。
owner_key ：建立者管理密鑰（刪改任何帳目、查看分享連結），
            建立時回傳一次後由前端保存於 localStorage，不會出現在列表 API。
"""

import ast
import csv
import json
import os
import re
import secrets
from datetime import date

BASE_DIR = os.path.dirname(os.path.dirname(os.path.abspath(__file__)))
# 與 server.py 一致：DATA_DIR 可用環境變數覆寫（部署到雲端時指向可持久化磁碟，
# 例：Hugging Face Spaces 的 /data），否則分帳資料會寫進容器內部、重啟即遺失。
DATA_DIR = os.environ.get("SMARTLEDGER_DATA_DIR") or os.path.join(BASE_DIR, "data")
SHARED_DIR = os.path.join(DATA_DIR, "shared")

GROUPS_CSV = os.path.join(SHARED_DIR, "groups.csv")
MEMBERS_CSV = os.path.join(SHARED_DIR, "members.csv")
EXPENSES_CSV = os.path.join(SHARED_DIR, "expenses.csv")

DATE_RE = re.compile(r"^\d{4}-\d{2}-\d{2}$")
MAX_NAME_LEN = 32
MAX_NOTE_LEN = 128
EPS = 0.005  # 金額比較誤差門檻


# ----------------------------------------------------------------------
# 基礎讀寫
# ----------------------------------------------------------------------

def _ensure_dir():
    os.makedirs(SHARED_DIR, exist_ok=True)


def _read_rows(path):
    """讀取 CSV 為 dict 列表；檔案不存在時回傳空列表。"""
    if not os.path.exists(path):
        return []
    with open(path, "r", encoding="utf-8", newline="") as f:
        return list(csv.DictReader(f))


def _write_rows(path, fieldnames, rows):
    _ensure_dir()
    with open(path, "w", encoding="utf-8", newline="") as f:
        writer = csv.DictWriter(f, fieldnames=fieldnames)
        writer.writeheader()
        for row in rows:
            writer.writerow({k: row.get(k, "") for k in fieldnames})


GROUP_FIELDS = ["group_id", "name", "created_at", "token", "owner_key"]
MEMBER_FIELDS = ["group_id", "member_id", "name", "joined_at"]
EXPENSE_FIELDS = ["expense_id", "group_id", "date", "category", "amount",
                  "currency", "note", "payer_id", "splits", "created_by"]

CURRENCY_RE = re.compile(r"^[A-Z]{3}$")
DEFAULT_CURRENCY = "TWD"


def load_groups():
    groups = []
    for row in _read_rows(GROUPS_CSV):
        try:
            groups.append({
                "group_id": int(row["group_id"]),
                "name": row["name"],
                "created_at": row["created_at"],
                "token": row["token"],
                "owner_key": row["owner_key"],
            })
        except (KeyError, ValueError):
            continue
    return groups


def load_members():
    members = []
    for row in _read_rows(MEMBERS_CSV):
        try:
            members.append({
                "group_id": int(row["group_id"]),
                "member_id": row["member_id"],
                "name": row["name"],
                "joined_at": row["joined_at"],
            })
        except (KeyError, ValueError):
            continue
    return members


def load_expenses():
    expenses = []
    for row in _read_rows(EXPENSES_CSV):
        try:
            splits = json.loads(row["splits"])
        except (json.JSONDecodeError, KeyError):
            # 相容舊檔：曾以 Python list repr（單引號）寫入的 splits
            try:
                splits = ast.literal_eval(row["splits"])
            except (ValueError, SyntaxError, KeyError):
                continue
        if not isinstance(splits, list):
            continue
        try:
            expenses.append({
                "expense_id": int(row["expense_id"]),
                "group_id": int(row["group_id"]),
                "date": row["date"],
                "category": row["category"],
                "amount": float(row["amount"]),
                # F1：舊資料無 currency 欄時視為 TWD（向後相容）
                "currency": _normalize_currency(row.get("currency")),
                "note": row.get("note", ""),
                "payer_id": row["payer_id"],
                "splits": [str(s) for s in splits],
                "created_by": row.get("created_by", ""),
            })
        except (KeyError, ValueError):
            # 跳過格式錯誤的列，避免整個伺服器掛掉
            continue
    return expenses


# ----------------------------------------------------------------------
# 群組／成員
# ----------------------------------------------------------------------

def _normalize_currency(value):
    """正規化幣別代碼：空白或非法格式一律退回 TWD（向後相容舊資料）。"""
    text = str(value or "").strip().upper()
    return text if CURRENCY_RE.match(text) else DEFAULT_CURRENCY


def _to_twd(amount, currency, rates):
    """將某幣別金額折算為 TWD；無匯率表或不明幣別時原值返回。

    與 server.to_twd 相同語意（匯率表為 {CODE: 對美元匯率}）。
    """
    if not rates or currency in (None, "", DEFAULT_CURRENCY):
        return amount
    rate_cur = rates.get(currency)
    rate_twd = rates.get(DEFAULT_CURRENCY)
    if not rate_cur or not rate_twd:
        return amount
    return amount * rate_twd / rate_cur


def _next_id(rows, key):
    if not rows:
        return 1
    return max(int(r[key]) for r in rows) + 1


def _clean_name(name):
    name = str(name or "").strip()
    return name[:MAX_NAME_LEN]


def create_group(name, owner_name):
    """建立分帳群組＋建立者成員。回傳含 token／owner_key（僅此一次）。"""
    name = _clean_name(name)
    owner_name = _clean_name(owner_name)
    if not name or not owner_name:
        return None, "群組名稱與建立者暱稱不可為空"

    groups = load_groups()
    group = {
        "group_id": _next_id(groups, "group_id"),
        "name": name,
        "created_at": date.today().isoformat(),
        "token": secrets.token_hex(6),
        "owner_key": secrets.token_hex(8),
    }
    member = {
        "group_id": group["group_id"],
        "member_id": "m" + secrets.token_hex(3),
        "name": owner_name,
        "joined_at": date.today().isoformat(),
    }
    groups.append(group)
    members = load_members()
    members.append(member)
    _write_rows(GROUPS_CSV, GROUP_FIELDS, groups)
    _write_rows(MEMBERS_CSV, MEMBER_FIELDS, members)

    return {"group": group, "member": member}, None


def find_group_by_token(token):
    for g in load_groups():
        if secrets.compare_digest(g["token"], str(token)):
            return g
    return None


def join_group(group_id, name):
    """成員透過分享連結加入群組。回傳 (member, error)。"""
    name = _clean_name(name)
    if not name:
        return None, "暱稱不可為空"

    members = load_members()
    if not any(m["group_id"] == group_id for m in members):
        return None, "群組不存在"

    # 同組已有相同暱稱時直接沿用（避免重複加入）
    for m in members:
        if m["group_id"] == group_id and m["name"] == name:
            return m, None

    member = {
        "group_id": group_id,
        "member_id": "m" + secrets.token_hex(3),
        "name": name,
        "joined_at": date.today().isoformat(),
    }
    members.append(member)
    _write_rows(MEMBERS_CSV, MEMBER_FIELDS, members)
    return member, None


def join_by_token(token, name):
    group = find_group_by_token(token)
    if group is None:
        return None, "分享連結無效"
    member, err = join_group(group["group_id"], name)
    if err:
        return None, err
    return {"member": member, "group": group}, None


def list_groups(member_name=None):
    """群組列表（不含 token／owner_key 等敏感欄位）。

    member_name 不為 None 時，只回傳該名稱「有成員身分」的群組
    （需求③：使用者只看得到自己加入／建立的群組）。
    """
    groups = load_groups()
    members = load_members()
    result = []
    for g in groups:
        count = sum(1 for m in members
                    if m["group_id"] == g["group_id"])
        if member_name is not None:
            is_member = any(m["group_id"] == g["group_id"]
                            and m["name"] == member_name
                            for m in members)
            if not is_member:
                continue
        result.append({
            "group_id": g["group_id"],
            "name": g["name"],
            "created_at": g["created_at"],
            "member_count": count,
        })
    return result


def rename_group(group_id, owner_key, new_name):
    """建立者重新命名群組。回傳 (group, error)。"""
    new_name = _clean_name(new_name)
    if not new_name:
        return None, "群組名稱不可為空"

    groups = load_groups()
    group = next((g for g in groups if g["group_id"] == group_id), None)
    if group is None:
        return None, "群組不存在"

    if not owner_key or not secrets.compare_digest(group["owner_key"],
                                                   str(owner_key)):
        return None, "無權限：僅建立者可重新命名群組"

    group["name"] = new_name
    _write_rows(GROUPS_CSV, GROUP_FIELDS, groups)
    return group, None


def delete_group(group_id, owner_key):
    """建立者刪除群組，並級聯刪除其成員與支出。回傳 (ok, error)。"""
    groups = load_groups()
    group = next((g for g in groups if g["group_id"] == group_id), None)
    if group is None:
        return False, "群組不存在"

    if not owner_key or not secrets.compare_digest(group["owner_key"],
                                                   str(owner_key)):
        return False, "無權限：僅建立者可刪除群組"

    _write_rows(GROUPS_CSV, GROUP_FIELDS,
                [g for g in groups if g["group_id"] != group_id])
    _write_rows(MEMBERS_CSV, MEMBER_FIELDS,
                [m for m in load_members()
                 if m["group_id"] != group_id])
    _write_rows(EXPENSES_CSV, EXPENSE_FIELDS,
                [e for e in load_expenses()
                 if e["group_id"] != group_id])
    return True, None


def get_group_detail(group_id, owner_key=None, rates=None):
    """群組詳情：成員、支出、餘額、結算建議。

    owner_key 正確時才回傳分享 token 並標記 is_owner。
    rates（F1）：匯率表 {CODE: 對美元匯率}，供多幣別支出折算 TWD；
    每筆支出另附 amount_twd 欄位供前端直接顯示折算金額。
    回傳 None 表示群組不存在。
    """
    group = next((g for g in load_groups()
                  if g["group_id"] == group_id), None)
    if group is None:
        return None

    members = [m for m in load_members() if m["group_id"] == group_id]
    expenses = [e for e in load_expenses() if e["group_id"] == group_id]
    expenses.sort(key=lambda e: (e["date"], e["expense_id"]), reverse=True)

    is_owner = bool(owner_key) and secrets.compare_digest(
        group["owner_key"], str(owner_key))

    # F1：逐筆附 TWD 折算金額（無匯率時等於原值）
    for e in expenses:
        e["amount_twd"] = round(
            _to_twd(e["amount"], e.get("currency"), rates), 2)

    balances = compute_balances(members, expenses, rates)
    settlements = compute_settlements(balances, members)

    return {
        "group_id": group_id,
        "name": group["name"],
        "created_at": group["created_at"],
        "is_owner": is_owner,
        # 僅建立者（通過 owner_key 驗證）可取得分享連結
        "token": group["token"] if is_owner else None,
        "owner_member_id": _owner_member_id(group, members),
        "members": members,
        "expenses": expenses,
        "balances": balances,
        "settlements": settlements,
    }


def _owner_member_id(group, members):
    """建立者即群組最早加入的成員。

    成員依寫入順序存放（建立者永遠是第一筆），不可用 joined_at／member_id
    排序判斷——同日加入時會誤判。
    """
    return members[0]["member_id"] if members else None


# ----------------------------------------------------------------------
# 支出（記帳）
# ----------------------------------------------------------------------

def add_expense(group_id, data):
    """新增一筆共同支出。回傳 (expense, error)。"""
    # 基本欄位驗證
    try:
        amount = round(float(data.get("amount", 0)), 2)
    except (TypeError, ValueError):
        return None, "金額格式錯誤"
    if amount <= 0:
        return None, "金額必須大於 0"

    exp_date = str(data.get("date", "")).strip()
    if not DATE_RE.match(exp_date):
        return None, "日期格式須為 YYYY-MM-DD"

    category = str(data.get("category", "")).strip()[:MAX_NAME_LEN]
    if not category:
        return None, "分類不可為空"

    note = str(data.get("note", "")).strip()[:MAX_NOTE_LEN]

    # F1：幣別（預設 TWD；非法代碼退回 TWD， server 端另有白名單驗證）
    currency = _normalize_currency(data.get("currency"))

    members = [m for m in load_members() if m["group_id"] == group_id]
    member_ids = {m["member_id"] for m in members}

    payer_id = str(data.get("payer_id", ""))
    if payer_id not in member_ids:
        return None, "付款人必須為群組成員"

    split_ids = data.get("split_ids")
    if not isinstance(split_ids, list) or not split_ids:
        return None, "至少需勾選一位分攤成員"
    split_ids = [str(s) for s in split_ids]
    if len(set(split_ids)) != len(split_ids):
        return None, "分攤成員不可重複"
    if not set(split_ids) <= member_ids:
        return None, "分攤成員須皆為群組成員"

    # 身分驗證：操作者必須是該組成員
    requester_id = str(data.get("member_id", ""))
    if requester_id not in member_ids:
        return None, "無權限：請先以成員身分加入群組"

    expenses = load_expenses()
    expense = {
        "expense_id": _next_id(expenses, "expense_id"),
        "group_id": group_id,
        "date": exp_date,
        "category": category,
        "amount": amount,
        "currency": currency,
        "note": note,
        "payer_id": payer_id,
        "splits": json.dumps(split_ids),
        "created_by": requester_id,
    }
    expenses.append(expense)
    _write_rows(EXPENSES_CSV, EXPENSE_FIELDS, expenses)
    return expense, None


def delete_expense(group_id, expense_id, member_id=None, owner_key=None):
    """刪除支出。建立者（owner_key）或新增者本人可刪。回傳 (ok, error)。"""
    group = next((g for g in load_groups()
                  if g["group_id"] == group_id), None)
    if group is None:
        return False, "群組不存在"

    expenses = load_expenses()
    target = next((e for e in expenses
                   if e["expense_id"] == expense_id
                   and e["group_id"] == group_id), None)
    if target is None:
        return False, "帳目不存在"

    is_owner = bool(owner_key) and secrets.compare_digest(
        group["owner_key"], str(owner_key))
    is_creator = bool(member_id) and target["created_by"] == member_id
    if not (is_owner or is_creator):
        return False, "無權限：僅建立者或新增者可刪除"

    _write_rows(EXPENSES_CSV, EXPENSE_FIELDS,
                [e for e in expenses if e["expense_id"] != expense_id])
    return True, None


# ----------------------------------------------------------------------
# 結算計算
# ----------------------------------------------------------------------

def compute_balances(members, expenses, rates=None):
    """每位成員的淨額：已付總額 − 應付總額（正＝應收，負＝應付）。

    F1：多幣別支出一律先折算為 TWD 再拆分與結算；
    rates 為 None 或無該幣別匯率時，該筆以原值計算（退回單幣別行為）。
    """
    paid = {m["member_id"]: 0.0 for m in members}
    owed = {m["member_id"]: 0.0 for m in members}

    for e in expenses:
        amount_twd = _to_twd(e["amount"], e.get("currency"), rates)
        if e["payer_id"] in paid:
            paid[e["payer_id"]] += amount_twd
        n = len(e["splits"])
        if n == 0:
            continue
        # 平均拆分，除不盡的零頭歸給第一位分攤者，確保總和等於原金額
        base = round(amount_twd / n, 2)
        shares = [base] * n
        shares[0] = round(amount_twd - base * (n - 1), 2)
        for mid, share in zip(e["splits"], shares):
            if mid in owed:
                owed[mid] += share

    return {mid: round(paid[mid] - owed[mid], 2) for mid in paid}


def compute_settlements(balances, members):
    """貪心演算法提議最少筆數轉帳：欠款最多者先還給收款最多者。"""
    debt = {mid: -b for mid, b in balances.items() if b < -EPS}
    cred = {mid: b for mid, b in balances.items() if b > EPS}

    transfers = []
    while debt and cred:
        dmid = min(debt, key=lambda k: debt[k])   # 欠最多
        cmid = max(cred, key=lambda k: cred[k])   # 被收最多
        amt = round(min(debt[dmid], cred[cmid]), 2)
        transfers.append({"from": dmid, "to": cmid, "amount": amt})
        debt[dmid] -= amt
        cred[cmid] -= amt
        if debt[dmid] <= EPS:
            del debt[dmid]
        if cred[cmid] <= EPS:
            del cred[cmid]
    return transfers