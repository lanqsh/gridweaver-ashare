#pragma once

#include "accounts.h"
#include "encrypted_api.h"
#include "strategies.h"

void RegisterAccountRoutes(httplib::Server& http, EncryptedApi& api,
                           Accounts& accounts);

void RegisterStrategyRoutes(httplib::Server& http, EncryptedApi& api,
                            Accounts& accounts, Strategies& strategies);
