cmake_minimum_required(VERSION 3.20)
project(gridweaver_ashare LANGUAGES CXX)

set(CMAKE_CXX_STANDARD 17)
set(CMAKE_CXX_STANDARD_REQUIRED ON)
find_package(SQLite3 3.38 REQUIRED)
find_package(OpenSSL REQUIRED)
find_package(CURL REQUIRED)
find_package(nlohmann_json 3.9 REQUIRED)
find_package(Threads REQUIRED)
find_package(PkgConfig REQUIRED)
pkg_check_modules(SODIUM REQUIRED IMPORTED_TARGET libsodium>=1.0.15)
if(POLICY CMP0135)
  cmake_policy(SET CMP0135 NEW)
endif()
include(FetchContent)
set(http_source https://codeload.github.com/yhirose/cpp-httplib)
set(http_sha256
  b74b1c2c150be2841eba80192f64d93e9a6711985b3ae8aaa1a9cec4863d1dd9)
FetchContent_Declare(http
  URL ${http_source}/tar.gz/refs/tags/v0.20.1
  URL_HASH SHA256=${http_sha256})
FetchContent_GetProperties(http)
if(NOT http_POPULATED)
  FetchContent_Populate(http)
endif()
add_library(ashare_core STATIC db.cpp db_manager.cpp engine.cpp logger.cpp market.cpp service.cpp)
target_include_directories(ashare_core PUBLIC ${CMAKE_CURRENT_SOURCE_DIR})
target_link_libraries(ashare_core PUBLIC SQLite::SQLite3 CURL::libcurl
  nlohmann_json::nlohmann_json Threads::Threads)
add_executable(ashare main.cpp accounts.cpp auth.cpp background_workers.cpp
  encrypted_api.cpp request_error.cpp routes.cpp settings.cpp strategies.cpp)
target_include_directories(ashare PRIVATE ${http_SOURCE_DIR})
target_link_libraries(ashare PRIVATE
  ashare_core OpenSSL::Crypto PkgConfig::SODIUM)
