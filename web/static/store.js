/* ===== SmartLedger-C 本地資料層（IndexedDB） ===== */
"use strict";

const DB_NAME = "smartledger-c";
const DB_VERSION = 1;
const STORE_RECORDS = "records";
const STORE_META = "meta";
const STORE_GROUPS = "groups";
const STORE_SETTINGS = "settings";

let _dbPromise = null;

function openDB() {
  if (_dbPromise) return _dbPromise;
  _dbPromise = new Promise((resolve, reject) => {
    const req = indexedDB.open(DB_NAME, DB_VERSION);
    req.onupgradeneeded = () => {
      const db = req.result;
      if (!db.objectStoreNames.contains(STORE_RECORDS)) {
        db.createObjectStore(STORE_RECORDS, { keyPath: "id" });
      }
      if (!db.objectStoreNames.contains(STORE_META)) {
        db.createObjectStore(STORE_META, { keyPath: "key" });
      }
      if (!db.objectStoreNames.contains(STORE_GROUPS)) {
        db.createObjectStore(STORE_GROUPS, { keyPath: "group_id" });
      }
      if (!db.objectStoreNames.contains(STORE_SETTINGS)) {
        db.createObjectStore(STORE_SETTINGS, { keyPath: "key" });
      }
    };
    req.onsuccess = () => resolve(req.result);
    req.onerror = () => reject(req.error);
  });
  return _dbPromise;
}

function tx(storeNames, mode, fn) {
  return openDB().then((db) => new Promise((resolve, reject) => {
    const t = db.transaction(storeNames, mode);
    const req = fn(t);
    t.oncomplete = () => resolve(req && req.result);
    t.onerror = () => reject(t.error);
    t.onabort = () => reject(t.error || new Error("transaction aborted"));
  }));
}

/* ---------- 帳目 ---------- */

async function dbGetRecords() {
  const rows = await tx(STORE_RECORDS, "readonly", (t) =>
    t.objectStore(STORE_RECORDS).getAll());
  return rows;
}

async function dbPutRecord(rec) {
  return tx(STORE_RECORDS, "readwrite", (t) =>
    t.objectStore(STORE_RECORDS).put(rec));
}

async function dbPutRecords(records) {
  return tx(STORE_RECORDS, "readwrite", (t) => {
    const store = t.objectStore(STORE_RECORDS);
    return records.forEach((r) => store.put(r));
  });
}

async function dbDeleteRecord(id) {
  return tx(STORE_RECORDS, "readwrite", (t) =>
    t.objectStore(STORE_RECORDS).delete(id));
}

async function dbNextRecordId() {
  const max = await tx(STORE_RECORDS, "readonly", (t) => {
    let result = null;
    t.objectStore(STORE_RECORDS).openCursor(null, "prev").onsuccess = (e) => {
      const c = e.target.result;
      if (c && result === null) result = c.value.id;
    };
  });
  return (max || 0) + 1;
}

/* ---------- meta（分類、名稱、匯率快取…） ---------- */

async function dbGetMeta(key, fallback = null) {
  const row = await tx(STORE_META, "readonly", (t) =>
    t.objectStore(STORE_META).get(key));
  return row ? row.value : fallback;
}

async function dbSetMeta(key, value) {
  return tx(STORE_META, "readwrite", (t) =>
    t.objectStore(STORE_META).put({ key, value }));
}

/* ---------- AI 設定（API key 留在裝置本機） ---------- */

async function dbGetAiConfig() {
  return dbGetMeta(STORE_SETTINGS + ":ai", null);
}

async function dbSetAiConfig(cfg) {
  return dbSetMeta(STORE_SETTINGS + ":ai", cfg);
}

/* ---------- 分帳群組 ---------- */

async function dbGetGroups() {
  return tx(STORE_GROUPS, "readonly", (t) =>
    t.objectStore(STORE_GROUPS).getAll());
}

async function dbGetGroup(id) {
  return tx(STORE_GROUPS, "readonly", (t) =>
    t.objectStore(STORE_GROUPS).get(id));
}

async function dbPutGroup(group) {
  return tx(STORE_GROUPS, "readwrite", (t) =>
    t.objectStore(STORE_GROUPS).put(group));
}

async function dbDeleteGroup(id) {
  return tx(STORE_GROUPS, "readwrite", (t) =>
    t.objectStore(STORE_GROUPS).delete(id));
}

async function dbGetMyProfile() {
  return dbGetMeta("profile", null);
}

async function dbSetMyProfile(profile) {
  return dbSetMeta("profile", profile);
}