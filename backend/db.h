#ifndef GRIDWEAVER_ASHARE_BACKEND_DB_H_
#define GRIDWEAVER_ASHARE_BACKEND_DB_H_

#include <sqlite3.h>

#include <cstdint>
#include <string>

class Database {
 public:
  explicit Database(const char* path);

  Database(const Database&) = delete;

  ~Database();

  void Execute(const char* sql);

  sqlite3* handle() const;

 private:
  sqlite3* handle_ = nullptr;
};

class Query {
 public:
  Query(Database& database, const char* sql);

  Query(const Query&) = delete;

  ~Query();

  Query& Bind(int index, std::int64_t value);

  Query& Bind(int index, const std::string& value);

  bool Next();

  std::int64_t Number(int index) const;

  std::string Text(int index) const;

 private:
  void Check(int result);

  sqlite3_stmt* statement_ = nullptr;
  sqlite3* database_;
};

class Transaction {
 public:
  explicit Transaction(Database& database);

  void Commit();

  ~Transaction();

 private:
  Database& database_;
  bool committed_ = false;
};

#endif
