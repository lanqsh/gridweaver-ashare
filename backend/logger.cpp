#include "logger.h"

#include <algorithm>
#include <cctype>
#include <chrono>
#include <ctime>
#include <filesystem>
#include <iomanip>
#include <sstream>

static std::string ToLower(const std::string& str) {
  std::string result = str;
  std::transform(result.begin(), result.end(), result.begin(),
                 [](unsigned char c) { return std::tolower(c); });
  return result;
}

Logger& Logger::GetInstance() {
  static Logger instance;
  return instance;
}

void Logger::Init(const std::string& log_file, LogLevel level,
                  size_t max_file_size) {
  std::lock_guard<std::mutex> lock(mutex_);

  if (log_file_.is_open()) {
    log_file_.close();
  }

  log_file_path_ = log_file;
  max_file_size_ = max_file_size;
  if (!log_file.empty()) {
    log_file_.open(log_file, std::ios::app);
    if (!log_file_.is_open()) {
      std::cerr << "Failed to open log file: " << log_file << std::endl;
    }
  }
  level_ = level;
}

void Logger::Init(const std::string& log_file, const std::string& level_str,
                  size_t max_file_size) {
  LogLevel level = LogLevel::kInfo;
  std::string s = ToLower(level_str);
  if (s == "trace") {
    level = LogLevel::kTrace;
  } else if (s == "debug") {
    level = LogLevel::kDebug;
  } else if (s == "info" || s == "information") {
    level = LogLevel::kInfo;
  } else if (s == "notice") {
    level = LogLevel::kNotice;
  } else if (s == "warning" || s == "warn") {
    level = LogLevel::kWarning;
  } else if (s == "error" || s == "err") {
    level = LogLevel::kError;
  } else if (s == "fatal" || s == "critical") {
    level = LogLevel::kFatal;
  }

  Init(log_file, level, max_file_size);
}

void Logger::RotateLogFile() {
  if (!log_file_.is_open() || log_file_path_.empty()) {
    return;
  }

  log_file_.close();

  std::string backup_path = log_file_path_ + ".0";
  std::filesystem::remove(backup_path);
  std::filesystem::rename(log_file_path_, backup_path);

  log_file_.open(log_file_path_, std::ios::trunc);
}

void Logger::SetLevel(LogLevel level) {
  std::lock_guard<std::mutex> lock(mutex_);
  level_ = level;
}

void Logger::SetLevel(const std::string& level_str) {
  std::string s = ToLower(level_str);
  if (s == "trace") {
    SetLevel(LogLevel::kTrace);
  } else if (s == "debug") {
    SetLevel(LogLevel::kDebug);
  } else if (s == "info" || s == "information") {
    SetLevel(LogLevel::kInfo);
  } else if (s == "notice") {
    SetLevel(LogLevel::kNotice);
  } else if (s == "warning" || s == "warn") {
    SetLevel(LogLevel::kWarning);
  } else if (s == "error" || s == "err") {
    SetLevel(LogLevel::kError);
  } else if (s == "fatal" || s == "critical") {
    SetLevel(LogLevel::kFatal);
  }
}

void Logger::SetConsoleOutput(bool enabled) {
  std::lock_guard<std::mutex> lock(mutex_);
  console_output_ = enabled;
}

void Logger::Log(LogLevel level, const std::string& message, const char* file,
                 int line) {
  if (level < level_) {
    return;
  }

  std::lock_guard<std::mutex> lock(mutex_);

  auto now = std::chrono::system_clock::now();
  auto ms = std::chrono::duration_cast<std::chrono::milliseconds>(
                now.time_since_epoch()) %
            1000;
  auto timer = std::chrono::system_clock::to_time_t(now);
  std::tm tm_buf;
#ifdef _WIN32
  localtime_s(&tm_buf, &timer);
#else
  localtime_r(&timer, &tm_buf);
#endif

  std::ostringstream oss;
  oss << std::put_time(&tm_buf, "%Y-%m-%d %H:%M:%S");
  oss << "." << std::setfill('0') << std::setw(3) << ms.count();
  oss << " [" << LevelToString(level) << "]";

  std::string short_file = GetShortFileName(file);
  if (!short_file.empty()) {
    oss << " [" << short_file << ":" << line << "]";
  }

  oss << " " << message;

  std::string line_output = oss.str();

  if (console_output_) {
    if (level >= LogLevel::kWarning) {
      std::cerr << line_output << std::endl;
    } else {
      std::cout << line_output << std::endl;
    }
  }

  if (log_file_.is_open()) {
    log_file_ << line_output << std::endl;

    if (level >= LogLevel::kWarning) {
      log_file_.flush();
    }

    if (log_file_.tellp() > static_cast<std::streampos>(max_file_size_)) {
      RotateLogFile();
    }
  }
}

Logger::LogBuilder Logger::operator()(LogLevel level, const char* file,
                                      int line) {
  return LogBuilder(*this, level, file, line);
}

std::string Logger::LevelToString(LogLevel level) {
  switch (level) {
    case LogLevel::kTrace:
      return "TRACE";
    case LogLevel::kDebug:
      return "DEBUG";
    case LogLevel::kInfo:
      return "INFO";
    case LogLevel::kNotice:
      return "NOTICE";
    case LogLevel::kWarning:
      return "WARNING";
    case LogLevel::kError:
      return "ERROR";
    case LogLevel::kFatal:
      return "FATAL";
    default:
      return "UNKNOWN";
  }
}

std::string Logger::GetShortFileName(const char* file) {
  if (file == nullptr) {
    return "";
  }
  std::string path(file);
  size_t pos = path.find_last_of("/\\");
  if (pos != std::string::npos) {
    return path.substr(pos + 1);
  }
  return path;
}
