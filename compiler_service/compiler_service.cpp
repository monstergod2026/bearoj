#include "../comm/httplib.h"
#include "compiler_and_run.h"
using namespace bear::oj::judge;
using namespace httplib;
void Usage()
{
    std::cout << "参数不对";
}
int main(int argc, char* argv[])
{
    if (argc != 2)
    {

        Usage();
        return -1;
    }

    Server server;
    server.Get("/health", [](const Request&, Response& res) { res.set_content("bearOJ compiler", "text/plain"); });

    server.Post("/compiler_and_run",
                [](const Request& req, Response& res)
                {
                    string in_json = req.body;
                    string out_json;

                    CompilerAndRun::Start(in_json, &out_json);
                    res.set_content(out_json, "application/json;charset=utf-8");
                });
    if (!server.listen("0.0.0.0", atoi(argv[1])))
    {
        BEAR_OJ_LOG(error) << "编译服务启动失败，端口 " << argv[1] << std::endl;
        return 1;
    }
    return 0;
}
