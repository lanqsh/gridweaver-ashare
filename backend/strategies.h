#pragma once

#include "service.h"

class Strategies {
 public:
  explicit Strategies(Service& service);

  Json List(int uid);

  Json Create(int uid, const Json& input);
  Json Update(int uid, const std::string& sid, const Json& input);
  void Delete(int uid, const std::string& sid);

  Json RecordTrade(int uid, const std::string& sid, Json input);

 private:
  Service& service;
  DbManager& db_manager;
};
