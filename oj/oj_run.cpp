#include "../comm/httplib.h"
#include "judge_queue.h"
#include "oj_control.h"
#include <iostream>
#include <sstream>
#include <string>
using namespace httplib;
using namespace bear::oj::control;
using std::string;
int main()
try
{
    Control ctrl;
    JudgeQueue queue([&ctrl](const string& id, const string& code, Json::Value* result)
                     { return ctrl.Judge(id, code, result); });
    Server server;
    server.set_payload_max_length(128 * 1024);
    server.Get("/all_questions",
               [&ctrl](const Request& req, Response& res)
               {
                   string message;
                   ctrl.AllQuestion(&message);
                   res.set_content(message, "text/html;charset=utf-8");
               });
    server.Get(R"(/question/(\d+))",
               [&ctrl](const Request& req, Response& res)
               {
                   std::string id = req.matches[1].str();
                   std::string message;
                   ctrl.OneQuestion(id, &message);
                   res.set_content(message, "text/html;charset=utf-8");
               });

    server.Post(R"(/judge/(\d+))",
                [&queue](const Request& req, Response& res)
                {
                    Json::Value input, reply;
                    Json::CharReaderBuilder parser;
                    parser["failIfExtra"] = true;
                    parser["stackLimit"] = 32;
                    std::istringstream body(req.body);
                    bool valid = false;
                    try
                    {
                        valid = Json::parseFromStream(parser, body, &input, nullptr);
                    }
                    catch (const Json::Exception&)
                    {
                    }
                    if (!valid || !input.isObject() || !input["code"].isString() || input["code"].asString().empty())
                    {
                        res.status = 400;
                        reply["result"] = "请提交包含非空 code 字符串的 JSON";
                    }
                    else if (!queue.Submit(req.matches[1].str(), input["code"].asString(), &reply))
                    {
                        res.status = 503;
                        res.set_header("Retry-After", "2");
                        reply["result"] = "判题队列已满，请稍后重试";
                    }
                    else
                        res.status = 202;
                    res.set_header("Cache-Control", "no-store");
                    res.set_content(Json::FastWriter().write(reply), "application/json;charset=utf-8");
                });

    server.Get(R"(/result/([0-9a-f]{32}))",
               [&queue](const Request& req, Response& res)
               {
                   Json::Value reply;
                   if (!queue.Lookup(req.matches[1].str(), req.get_header_value("X-Result-Token"), &reply))
                   {
                       res.status = 404;
                       reply["result"] = "提交不存在、已过期或查询凭据无效";
                   }
                   res.set_header("Cache-Control", "no-store");
                   res.set_content(Json::FastWriter().write(reply), "application/json;charset=utf-8");
               });
    server.set_base_dir("./wwwroot");
    if (!server.listen("0.0.0.0", 8080))
    {
        BEAR_OJ_LOG(error) << "OJ 启动失败" << std::endl;
        return 1;
    }
    return 0;
}
catch (const std::exception& e)
{
    BEAR_OJ_LOG(error) << e.what() << std::endl;
    return 1;
}
