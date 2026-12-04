#ifndef GRIDWEAVER_ASHARE_BACKEND_DB_HPP_
#define GRIDWEAVER_ASHARE_BACKEND_DB_HPP_

#include <sqlite3.h>

#include <cstdint>
#include <stdexcept>
#include <string>

class Database {
 public:
  explicit Database(const char* path) {
    if (sqlite3_open(path, &handle_) != SQLITE_OK) {
      throw std::runtime_error("cannot open database");
    }
    sqlite3_busy_timeout(handle_, 5000);
    Execute("PRAGMA foreign_keys=ON; PRAGMA journal_mode=WAL;");
    Execute(R"SQL(
      BEGIN IMMEDIATE;
      CREATE TABLE IF NOT EXISTS users(
        id INTEGER PRIMARY KEY, name TEXT UNIQUE NOT NULL, hash TEXT NOT NULL,
        admin INTEGER NOT NULL, bark TEXT NOT NULL DEFAULT '');
      CREATE TABLE IF NOT EXISTS sessions(
        token TEXT PRIMARY KEY, uid INTEGER NOT NULL REFERENCES users
        ON DELETE CASCADE, expires INTEGER NOT NULL);
      CREATE TABLE IF NOT EXISTS strategies(
        id INTEGER PRIMARY KEY, uid INTEGER NOT NULL REFERENCES users
        ON DELETE CASCADE, doc TEXT NOT NULL, minute TEXT NOT NULL DEFAULT '',
        day TEXT NOT NULL DEFAULT '');
      CREATE TABLE IF NOT EXISTS requests(
        sid INTEGER NOT NULL REFERENCES strategies ON DELETE CASCADE,
        nonce TEXT NOT NULL, payload TEXT NOT NULL, PRIMARY KEY(sid,nonce));
      CREATE TABLE IF NOT EXISTS quotes(
        symbol TEXT NOT NULL, minute TEXT NOT NULL, PRIMARY KEY(symbol,minute));
      CREATE TABLE IF NOT EXISTS market_closures(day TEXT PRIMARY KEY);
      CREATE TABLE IF NOT EXISTS outbox(
        id INTEGER PRIMARY KEY, uid INTEGER NOT NULL REFERENCES users
        ON DELETE CASCADE, title TEXT NOT NULL, body TEXT NOT NULL,
        attempts INTEGER NOT NULL DEFAULT 0, due INTEGER NOT NULL DEFAULT 0);
      PRAGMA user_version=1;
      COMMIT;
    )SQL");
  }

  Database(const Database&) = delete;

  ~Database() { sqlite3_close(handle_); }

  void Execute(const char* sql) {
    if (sqlite3_exec(handle_, sql, nullptr, nullptr, nullptr) != SQLITE_OK) {
      throw std::runtime_error(sqlite3_errmsg(handle_));
    }
  }

  sqlite3* handle() const { return handle_; }

 private:
  sqlite3* handle_ = nullptr;
};

class Query {
 public:
  Query(Database& database, const char* sql) : database_(database.handle()) {
    Check(sqlite3_prepare_v2(database_, sql, -1, &statement_, nullptr));
  }

  Query(const Query&) = delete;

  ~Query() { sqlite3_finalize(statement_); }

  Query& Bind(int index, std::int64_t value) {
    Check(sqlite3_bind_int64(statement_, index, value));
    return *this;
  }

  Query& Bind(int index, const std::string& value) {
    Check(sqlite3_bind_text(statement_, index, value.data(),
                            static_cast<int>(value.size()), SQLITE_TRANSIENT));
    return *this;
  }

  bool Next() {
    int rc = sqlite3_step(statement_);
    if (rc == SQLITE_ROW) {
      return true;
    }
    if (rc == SQLITE_DONE) {
      return false;
    }
    throw std::runtime_error(sqlite3_errmsg(database_));
  }

  std::int64_t Number(int index) const {
    return sqlite3_column_int64(statement_, index);
  }

  std::string Text(int index) const {
    return reinterpret_cast<const char*>(
        sqlite3_column_text(statement_, index));
  }

 private:
  void Check(int result) {
    if (result != SQLITE_OK) {
      throw std::runtime_error(sqlite3_errmsg(database_));
    }
  }

  sqlite3_stmt* statement_ = nullptr;
  sqlite3* database_;
};

class Transaction {
 public:
  explicit Transaction(Database& database) : database_(database) {
    database_.Execute("BEGIN IMMEDIATE");
  }

  void Commit() {
    database_.Execute("COMMIT");
    committed_ = true;
  }

  ~Transaction() {
    if (!committed_) {
      sqlite3_exec(database_.handle(), "ROLLBACK", nullptr, nullptr, nullptr);
    }
  }

 private:
  Database& database_;
  bool committed_ = false;
};

#endif
