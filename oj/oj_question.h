#pragma once
#include <string>

namespace bear
{
namespace oj
{
namespace model
{
struct Question
{
    std::string id;
    std::string title;
    std::string level;
    int cpu_limit;
    int mem_limit;
    std::string desc;
    std::string header;
    std::string tail;
};
} // namespace model
} // namespace oj
} // namespace bear
