#pragma once
#include "../comm/log.hpp"
#include "../comm/util.hpp"
#include <cerrno>
#include <fcntl.h>
#include <iostream>
#include <string>
#include <sys/stat.h>
#include <sys/types.h>
#include <sys/wait.h>
#include <unistd.h>
using std::string;
namespace core_compiler
{
using namespace core_util;
using namespace core_log;
class Compiler
{
public:
    Compiler();
    ~Compiler();
    static bool CompileProgram(const string& compilefile)
    {
        string source = PathUtil::GetSourcePatn(compilefile);
        string exe = PathUtil::GetExePatn(compilefile);
        string comperr = PathUtil::GetComperrPatn(compilefile);

        pid_t pid = fork();
        if (pid < 0)
        {
            Log(error) << "创建编译子进程失败" << std::endl;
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

        if (result < 0 || !WIFEXITED(status) || WEXITSTATUS(status) != 0 || !FileUtil::IfFileExist(exe))
        {
            Log(warning) << "没有编译出程序" << std::endl;
            return false;
        }
        return true;
    }
};
} // namespace core_compiler
