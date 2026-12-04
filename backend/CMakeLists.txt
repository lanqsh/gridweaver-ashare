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
add_executable(ashare main.cpp logger.cpp)
target_include_directories(ashare PRIVATE ${http_SOURCE_DIR})
target_link_libraries(ashare PRIVATE
  SQLite::SQLite3 OpenSSL::Crypto CURL::libcurl nlohmann_json::nlohmann_json
  Threads::Threads PkgConfig::SODIUM)
include(CTest)
if(BUILD_TESTING)
  foreach(module engine market)
    add_executable(${module}_test tests/${module}_test.cpp)
    target_include_directories(${module}_test PRIVATE
      ${CMAKE_CURRENT_SOURCE_DIR})
    target_link_libraries(${module}_test PRIVATE
      nlohmann_json::nlohmann_json CURL::libcurl)
    add_test(NAME ${module} COMMAND ${module}_test)
  endforeach()
  add_executable(service_test tests/service_test.cpp logger.cpp)
  target_link_libraries(service_test PRIVATE
    nlohmann_json::nlohmann_json SQLite::SQLite3 Threads::Threads CURL::libcurl)
  add_test(NAME service COMMAND service_test)
endif()
