#pragma once
#include "util.h"
#include <iostream>
namespace bear
{
namespace oj
{
namespace logging
{
using namespace bear::oj::util;
enum class LogLevel
{
    kDebug,
    kInfo,
    kWarning,
    kError,
    kFatal
};
inline std::ostream& WriteLog(const char* level, const char* filename, int line)
{
    std::string message;
    message += "[";
    message += level;
    message += "]";

    message += "[";
    message += filename;
    message += "]";

    message += "[";
    message += std::to_string(line);
    message += "]";

    message += "[";
    message += TimeUtil::GetTimestamp();
    message += "]";

    std::cout << message;

    return std::cout;
}
#define BEAR_OJ_LOG(level) ::bear::oj::logging::WriteLog(#level, __FILE__, __LINE__)

} // namespace logging
} // namespace oj
} // namespace bear
