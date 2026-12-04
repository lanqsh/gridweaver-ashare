#pragma once
#include <sqlite3.h>

#include <cstdint>
#include <stdexcept>
#include <string>

class Database {
 public:
  sqlite3* handle = nullptr;
  explicit Database(const char* path) {
    if (sqlite3_open(path, &handle) != SQLITE_OK)
      throw std::runtime_error("cannot open database");
    sqlite3_busy_timeout(handle, 5000);
    Execute("PRAGMA foreign_keys=ON; PRAGMA journal_mode=WAL;");
    Execute(R"SQL(BEGIN IMMEDIATE;
            CREATE TABLE IF NOT EXISTS users(id INTEGER PRIMARY KEY, name TEXT UNIQUE NOT NULL, hash TEXT NOT NULL, admin INTEGER NOT NULL, bark TEXT NOT NULL DEFAULT '');
            CREATE TABLE IF NOT EXISTS sessions(token TEXT PRIMARY KEY, uid INTEGER NOT NULL REFERENCES users ON DELETE CASCADE, expires INTEGER NOT NULL);
            CREATE TABLE IF NOT EXISTS strategies(id INTEGER PRIMARY KEY, uid INTEGER NOT NULL REFERENCES users ON DELETE CASCADE, doc TEXT NOT NULL, minute TEXT NOT NULL DEFAULT '', day TEXT NOT NULL DEFAULT '');
            CREATE TABLE IF NOT EXISTS requests(sid INTEGER NOT NULL REFERENCES strategies ON DELETE CASCADE, nonce TEXT NOT NULL, payload TEXT NOT NULL, PRIMARY KEY(sid,nonce));
            CREATE TABLE IF NOT EXISTS quotes(symbol TEXT NOT NULL, minute TEXT NOT NULL, PRIMARY KEY(symbol,minute));
            CREATE TABLE IF NOT EXISTS outbox(id INTEGER PRIMARY KEY, uid INTEGER NOT NULL REFERENCES users ON DELETE CASCADE, title TEXT NOT NULL, body TEXT NOT NULL, attempts INTEGER NOT NULL DEFAULT 0, due INTEGER NOT NULL DEFAULT 0);
            PRAGMA user_version=1; COMMIT;)SQL");
  }
  Database(const Database&) = delete;
  ~Database() { sqlite3_close(handle); }
  void Execute(const char* sql) {
    if (sqlite3_exec(handle, sql, nullptr, nullptr, nullptr) != SQLITE_OK)
      throw std::runtime_error(sqlite3_errmsg(handle));
  }
};

class Query {
  sqlite3_stmt* stmt = nullptr;
  sqlite3* db;
  void Check(int rc) {
    if (rc != SQLITE_OK) throw std::runtime_error(sqlite3_errmsg(db));
  }

 public:
  Query(Database& d, const char* sql) : db(d.handle) {
    Check(sqlite3_prepare_v2(db, sql, -1, &stmt, nullptr));
  }
  Query(const Query&) = delete;
  ~Query() { sqlite3_finalize(stmt); }
  Query& Bind(int n, std::int64_t v) {
    Check(sqlite3_bind_int64(stmt, n, v));
    return *this;
  }
  Query& Bind(int n, const std::string& v) {
    Check(sqlite3_bind_text(stmt, n, v.data(), static_cast<int>(v.size()),
                            SQLITE_TRANSIENT));
    return *this;
  }
  bool Next() {
    int rc = sqlite3_step(stmt);
    if (rc == SQLITE_ROW) return true;
    if (rc == SQLITE_DONE) return false;
    throw std::runtime_error(sqlite3_errmsg(db));
  }
  std::int64_t Number(int n) const { return sqlite3_column_int64(stmt, n); }
  std::string Text(int n) const {
    return reinterpret_cast<const char*>(sqlite3_column_text(stmt, n));
  }
};

class Transaction {
  Database& db;
  bool committed = false;

 public:
  explicit Transaction(Database& d) : db(d) { db.Execute("BEGIN IMMEDIATE"); }
  void Commit() {
    db.Execute("COMMIT");
    committed = true;
  }
  ~Transaction() {
    if (!committed)
      sqlite3_exec(db.handle, "ROLLBACK", nullptr, nullptr, nullptr);
  }
};
