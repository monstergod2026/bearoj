#pragma once
#include <string>

namespace core_model
{
struct question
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
} // namespace core_model
