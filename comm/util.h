#pragma once
#include <atomic>
#include <boost/algorithm/string.hpp>
#include <cerrno>
#include <cstring>
#include <fcntl.h>
#include <fstream>
#include <iostream>
#include <string>
#include <sys/stat.h>
#include <sys/time.h>
#include <sys/types.h>
#include <unistd.h>
#include <vector>
using std::string;
namespace bear
{
namespace oj
{
namespace util
{
using std::vector;
class TimeUtil
{
public:
    //获取时间戳
    static string GetTimestamp()
    {
        struct timeval now;
        gettimeofday(&now, nullptr);
        return std::to_string(now.tv_sec);
    }

    //获取毫秒级时间戳
    static string GetTimeMs()
    {
        struct timeval now;
        gettimeofday(&now, nullptr);
        return std::to_string(now.tv_sec * 1000 + now.tv_usec / 1000);
    }
};
class PathUtil
{

    //获取具体路径
    static string GetFilePath(const string& compile_file, const char* file_type)
    {
        string path = "./Temp/";
        path += compile_file;
        path += file_type;
        return path;
    }

public:
    //编译输出
    static string GetSourcePath(const string& compile_file) { return GetFilePath(compile_file, ".cpp"); }
    static string GetExePath(const string& compile_file) { return GetFilePath(compile_file, ".exe"); }
    static string GetCompileErrorPath(const string& compile_file) { return GetFilePath(compile_file, ".comperr"); }
    //运行输出
    static string GetStdinPath(const string& compile_file) { return GetFilePath(compile_file, ".stdin"); }
    static string GetStdoutPath(const string& compile_file) { return GetFilePath(compile_file, ".stdout"); }
    static string GetStderrPath(const string& compile_file) { return GetFilePath(compile_file, ".stderr"); }
};

class FileUtil
{
public:
    //判断文件是否存在
    static bool FileExists(const string& filename)
    {

        struct stat st;
        int stat_result = stat(filename.c_str(), &st);
        if (stat_result == 0)
        {
            return true;
        }
        else
        {
            return false;
        }
    }

    //获取唯一文件名
    static string UniqueFileName()
    {
        static std::atomic<int> num(0);
        const int id = ++num;
        return "bear" + TimeUtil::GetTimeMs() + "_" + std::to_string(getpid()) + "_" + std::to_string(id);
    }

    //写文件
    static bool WriteFile(const string& compile_file, const string& code)
    {
        std::ofstream fout(compile_file);
        if (!fout.is_open())
        {
            return false;
        }
        fout.write(code.data(), code.size());
        fout.close();
        return !fout.fail();
    }

    //读文件
    static bool ReadFile(const string& compile_file, string* out, bool keep)
    {
        out->clear();
        std::ifstream fin(compile_file);
        if (!fin.is_open())
        {
            return false;
        }
        std::string message;

        // getline 不保留换行符
        while (getline(fin, message))
        {
            (*out) += message;
            (*out) += keep ? "\n" : "";
        }
        return true;
    }
};
class StringUtil
{
public:
    static void StringSplit(const string& mes, vector<string>* token, string split)
    {
        boost::split(*token, mes, boost::is_any_of(split), boost::token_compress_on);
    }
};

} // namespace util
} // namespace oj
} // namespace bear
