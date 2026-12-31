#pragma once
#include "compiler.h"
#include "run_service.h"
#include <jsoncpp/json/json.h>
#include <string>
namespace bear
{
namespace oj
{
namespace judge
{
using namespace bear::oj::compiler;
using namespace bear::oj::runner;
class CompilerAndRun
{
public:
    CompilerAndRun();
    ~CompilerAndRun();
    //清理文件
    static void RemoveAllTemp(const string& filename)
    {
        //删除可能生成的文件 .cpp .comperr .exe .stdin .stdout .stderr
        string source_path = PathUtil::GetSourcePath(filename);
        if (FileUtil::FileExists(source_path))
        {
            unlink(source_path.c_str());
        }

        string compile_error_path = PathUtil::GetCompileErrorPath(filename);
        if (FileUtil::FileExists(compile_error_path))
        {
            unlink(compile_error_path.c_str());
        }

        string executable_path = PathUtil::GetExePath(filename);
        if (FileUtil::FileExists(executable_path))
        {
            unlink(executable_path.c_str());
        }

        string stderr_path = PathUtil::GetStderrPath(filename);
        if (FileUtil::FileExists(stderr_path))
        {
            unlink(stderr_path.c_str());
        }

        string stdin_path = PathUtil::GetStdinPath(filename);
        if (FileUtil::FileExists(stdin_path))
        {
            unlink(stdin_path.c_str());
        }

        string stdout_path = PathUtil::GetStdoutPath(filename);
        if (FileUtil::FileExists(stdout_path))
        {
            unlink(stdout_path.c_str());
        }
    }
    //状态码转为原因
    static string CodeToResult(int code, const string& filename)
    {
        string desc;

        switch (code)
        {
        case 0:
            desc = "编译运行成功";
            break;
        case -1:
            desc = "提交的代码是空";
            break;
        case -2:
            desc = "编译运行服务出错";
            break;
        case -3:
            if (!FileUtil::ReadFile(PathUtil::GetCompileErrorPath(filename), &desc, true) || desc.empty())
            {
                desc = "编译失败";
            }
            break;
        case -4:
            desc = "编译请求格式错误";
            break;
        case SIGABRT: // 6
            desc = "内存超过范围";
            break;
        case SIGXCPU: // 24
            desc = "CPU使用超时";
            break;
        case SIGFPE: // 8
            desc = "浮点数溢出";
            break;
        default:
            desc = "未知: " + std::to_string(code);
            break;
        }

        return desc;
    }
    static void Start(const string& in_json, string* out_json)
    {
        Json::Value in_value;
        Json::Reader reader;
        Json::Value out_value;
        string filename;
        string code;
        int cpu_limit = 0;
        int mem_limit = 0;
        int status_code = 0;
        int result_code = 0;
        if (!reader.parse(in_json, in_value) || !in_value.isObject() || !in_value["code"].isString() ||
            !in_value["cpu_limit"].isInt() || !in_value["mem_limit"].isInt())
        {
            status_code = -4;
            goto END;
        }

        code = in_value["code"].asString();
        cpu_limit = in_value["cpu_limit"].asInt();
        mem_limit = in_value["mem_limit"].asInt();
        if (cpu_limit <= 0 || mem_limit <= 0)
        {
            status_code = -4;
            goto END;
        }

        if (code.size() == 0)
        {
            status_code = -1; //空代码
            goto END;
        }

        filename = FileUtil::UniqueFileName();

        if (!FileUtil::WriteFile(PathUtil::GetSourcePath(filename), code))
        {
            status_code = -2; //写文件失败
            goto END;
        }

        if (!Compiler::CompileProgram(filename))
        {
            status_code = -3; //编译出错
            goto END;
        }

        result_code = RunService::GetRunStatus(filename, cpu_limit, mem_limit);
        if (result_code == 0)
        {
            //运行成功
            status_code = 0;
        }
        else if (result_code < 0)
        {
            status_code = -2; //运行出错
            goto END;
        }
        else
        {
            status_code = result_code; //运行异常
            goto END;
        }
    END:
        out_value["code"] = status_code;
        out_value["result"] = CodeToResult(status_code, filename);
        //如果run成功运行 则需要运行结果相关信息
        if (status_code == 0)
        {
            //输出运行结果
            string outstring;
            FileUtil::ReadFile(PathUtil::GetStdoutPath(filename), &outstring, true);
            out_value["stdout"] = outstring;

            //输出运行错误信息
            string errstring;
            FileUtil::ReadFile(PathUtil::GetStderrPath(filename), &errstring, true);
            out_value["stderr"] = errstring;
        }
        Json::StyledWriter writer;
        *out_json = writer.write(out_value);
        if (!filename.empty())
        {
            RemoveAllTemp(filename);
        }
    }
};

} // namespace judge
} // namespace oj
} // namespace bear
