#ifndef GRIDWEAVER_ASHARE_BACKEND_LOGGER_H_
#define GRIDWEAVER_ASHARE_BACKEND_LOGGER_H_

#include <fstream>
#include <iostream>
#include <mutex>
#include <sstream>
#include <string>

enum class LogLevel {
  kTrace = 0,
  kDebug = 1,
  kInfo = 2,
  kNotice = 3,
  kWarning = 4,
  kError = 5,
  kFatal = 6
};

class Logger {
 public:
  static Logger& GetInstance();

  void Init(const std::string& log_file, LogLevel level = LogLevel::kInfo,
            size_t max_file_size = 100 * 1024 * 1024);
  void Init(const std::string& log_file, const std::string& level_str,
            size_t max_file_size = 100 * 1024 * 1024);
  void SetLevel(LogLevel level);
  void SetLevel(const std::string& level_str);
  void SetConsoleOutput(bool enabled);

  void Log(LogLevel level, const std::string& message,
           const char* file = nullptr, int line = 0);

  class LogBuilder {
   public:
    LogBuilder(Logger& logger, LogLevel level, const char* file, int line)
        : logger_(logger), level_(level), file_(file), line_(line) {}

    ~LogBuilder() { logger_.Log(level_, stream_.str(), file_, line_); }

    template <typename T>
    LogBuilder& operator<<(const T& value) {
      stream_ << value;
      return *this;
    }

   private:
    Logger& logger_;
    LogLevel level_;
    const char* file_;
    int line_;
    std::ostringstream stream_;
  };

  LogBuilder operator()(LogLevel level, const char* file = nullptr,
                        int line = 0);

 private:
  Logger() : level_(LogLevel::kInfo) {}

  Logger(const Logger&) = delete;
  Logger& operator=(const Logger&) = delete;

  std::string LevelToString(LogLevel level);
  std::string GetShortFileName(const char* file);
  void RotateLogFile();

  std::ofstream log_file_;
  LogLevel level_;
  std::mutex mutex_;
  bool console_output_ = true;
  std::string log_file_path_;
  size_t max_file_size_;
};

#define LOG_TRACE() Logger::GetInstance()(LogLevel::kTrace, __FILE__, __LINE__)
#define LOG_DEBUG() Logger::GetInstance()(LogLevel::kDebug, __FILE__, __LINE__)
#define LOG_INFO() Logger::GetInstance()(LogLevel::kInfo, __FILE__, __LINE__)
#define LOG_NOTICE() \
  Logger::GetInstance()(LogLevel::kNotice, __FILE__, __LINE__)
#define LOG_WARNING() \
  Logger::GetInstance()(LogLevel::kWarning, __FILE__, __LINE__)
#define LOG_ERROR() Logger::GetInstance()(LogLevel::kError, __FILE__, __LINE__)
#define LOG_FATAL() Logger::GetInstance()(LogLevel::kFatal, __FILE__, __LINE__)

#define LOG(logger_name, level) \
  Logger::GetInstance()(level, __FILE__, __LINE__) << "[" << logger_name << "] "

#endif
