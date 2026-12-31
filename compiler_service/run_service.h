#pragma once
#include "../comm/log.h"
#include "../comm/util.h"
#include <cerrno>
#include <fcntl.h>
#include <string>
#include <sys/resource.h>
#include <sys/stat.h>
#include <sys/time.h>
#include <sys/types.h>
#include <sys/wait.h>
namespace bear
{
namespace oj
{
namespace runner
{
using namespace bear::oj::util;
using namespace bear::oj::logging;
class RunService
{
    static bool SetProcLimit(int cpu_limit, int mem_limit)
    {
        struct rlimit cpu_rlimit;
        if (getrlimit(RLIMIT_CPU, &cpu_rlimit) != 0)
        {
            return false;
        }
        cpu_rlimit.rlim_cur = static_cast<rlim_t>(cpu_limit);
        if (setrlimit(RLIMIT_CPU, &cpu_rlimit) != 0)
        {
            return false;
        }

        struct rlimit mem_rlimit;
        if (getrlimit(RLIMIT_AS, &mem_rlimit) != 0)
        {
            return false;
        }
        mem_rlimit.rlim_cur = static_cast<rlim_t>(mem_limit) * 1024; // KB 转字节
        return setrlimit(RLIMIT_AS, &mem_rlimit) == 0;
    }

public:
    RunService();
    ~RunService();
    static int GetRunStatus(const std::string& compile_file, int cpu_limit, int mem_limit)
    {
        string input = PathUtil::GetStdinPath(compile_file);
        string output = PathUtil::GetStdoutPath(compile_file);
        string errpath = PathUtil::GetStderrPath(compile_file);
        string exe = PathUtil::GetExePath(compile_file);
        pid_t pid = fork();
        if (pid < 0)
        {
            BEAR_OJ_LOG(error) << "创建运行子进程失败" << std::endl;
            return -1;
        }
        if (pid == 0)
        {
            int infd = open(input.c_str(), O_CREAT | O_RDONLY, 0644);
            int outfd = open(output.c_str(), O_CREAT | O_WRONLY | O_TRUNC, 0644);
            int errfd = open(errpath.c_str(), O_CREAT | O_WRONLY | O_TRUNC, 0644);
            if (infd < 0 || outfd < 0 || errfd < 0 || dup2(infd, STDIN_FILENO) < 0 || dup2(outfd, STDOUT_FILENO) < 0 ||
                dup2(errfd, STDERR_FILENO) < 0)
            {
                _exit(127);
            }
            if (infd > STDERR_FILENO)
            {
                close(infd);
            }
            if (outfd > STDERR_FILENO)
            {
                close(outfd);
            }
            if (errfd > STDERR_FILENO)
            {
                close(errfd);
            }
            if (!SetProcLimit(cpu_limit, mem_limit))
            {
                _exit(127);
            }
            execl(exe.c_str(), exe.c_str(), nullptr);
            _exit(127);
        }

        int status = 0;
        pid_t result;
        do
        {
            result = waitpid(pid, &status, 0);
        } while (result < 0 && errno == EINTR);

        if (result < 0)
        {
            BEAR_OJ_LOG(error) << "等待运行子进程失败" << std::endl;
            return -1;
        }
        if (WIFSIGNALED(status))
        {
            return WTERMSIG(status);
        }
        if (WIFEXITED(status) && WEXITSTATUS(status) == 0)
        {
            return 0;
        }
        BEAR_OJ_LOG(warning) << "运行子进程异常退出" << std::endl;
        return -1;
    }
};
} // namespace runner
} // namespace oj
} // namespace bear
