#pragma once
#include "../comm/log.h"
#include "../comm/util.h"
#include <cerrno>
#include <fcntl.h>
#include <iostream>
#include <string>
#include <sys/stat.h>
#include <sys/types.h>
#include <sys/wait.h>
#include <unistd.h>
using std::string;
namespace bear
{
namespace oj
{
namespace compiler
{
using namespace bear::oj::util;
using namespace bear::oj::logging;
class Compiler
{
public:
    Compiler();
    ~Compiler();
    static bool CompileProgram(const string& compile_file)
    {
        string source = PathUtil::GetSourcePath(compile_file);
        string exe = PathUtil::GetExePath(compile_file);
        string comperr = PathUtil::GetCompileErrorPath(compile_file);

        pid_t pid = fork();
        if (pid < 0)
        {
            BEAR_OJ_LOG(error) << "创建编译子进程失败" << std::endl;
            return false;
        }
        if (pid == 0)
        {
            int fd = open(comperr.c_str(), O_CREAT | O_WRONLY | O_TRUNC, 0644);
            if (fd < 0 || dup2(fd, STDERR_FILENO) < 0)
            {
                _exit(1);
            }
            if (fd != STDERR_FILENO)
            {
                close(fd);
            }

            execlp("g++", "g++", "-o", exe.c_str(), source.c_str(), "-std=c++11", "-D", "COMPILER_ONLINE", nullptr);
            _exit(2);
        }

        int status = 0;
        pid_t result;
        do
        {
            result = waitpid(pid, &status, 0);
        } while (result < 0 && errno == EINTR);

        if (result < 0 || !WIFEXITED(status) || WEXITSTATUS(status) != 0 || !FileUtil::FileExists(exe))
        {
            BEAR_OJ_LOG(warning) << "没有编译出程序" << std::endl;
            return false;
        }
        return true;
    }
};
} // namespace compiler
} // namespace oj
} // namespace bear
