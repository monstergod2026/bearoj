#pragma once
#include "../comm/httplib.h"
#include "../comm/log.hpp"
#include "../comm/util.hpp"
#include "oj_model_mysql.hpp" // 文件版改成 "oj_model.hpp"
#include "oj_view.hpp"
#include <algorithm> // std::sort
#include <jsoncpp/json/json.h>
#include <chrono>
#include <condition_variable>
#include <fstream>
#include <mutex>
#include <stdexcept>
#include <thread>
namespace core_control
{
using std::string;
using namespace core_model;
using namespace core_log;
using namespace core_util;
using namespace core_view;
using std::endl;
using std::vector;
using namespace httplib;
class Machine
{
public:
    Machine(const string& ip, int port)
        : _ip(ip)
        , _port(port)
    {
    }

    const string& GetIp() const { return _ip; }
    int GetPort() const { return _port; }

private:
    friend class LoadBalance;
    string _ip;
    int _port;
    int _balance = 0;
    bool _online = true;
    unsigned long long _generation = 0;
};

//负载均衡模块
class LoadBalance
{
public:
    struct Choice
    {
        int id;
        unsigned long long generation;
        const Machine* machine;
    };

    LoadBalance()
    {
        if (!LoadConfigFile("./service/machine.list"))
        {
            throw std::runtime_error("没有可用的编译服务器配置");
        }
        _health = std::thread(&LoadBalance::CheckOffline, this);
    }

    ~LoadBalance()
    {
        {
            std::lock_guard<std::mutex> lock(_mtx);
            _stop = true;
        }
        _cv.notify_one();
        _health.join();
    }

    size_t MachineCount() const { return mac.size(); }

    bool SmartChoice(const vector<bool>& tried, Choice* choice)
    {
        std::lock_guard<std::mutex> lock(_mtx);
        int best = -1;
        for (size_t i = 0; i < mac.size(); ++i)
        {
            if (!tried[i] && mac[i]._online && (best == -1 || mac[i]._balance < mac[best]._balance))
            {
                best = i;
            }
        }
        if (best == -1)
        {
            return false;
        }

        Machine& m = mac[best];
        //选中和增加负载放在同一把锁里
        ++m._balance;
        *choice = {best, m._generation, &m};
        return true;
    }

    int Finish(const Choice& choice, bool disconnected)
    {
        std::lock_guard<std::mutex> lock(_mtx);
        Machine& m = mac[choice.id];
        --m._balance;

        //节点下线也保留在途请求的计数，旧请求只能结束自己的计数
        if (disconnected && m._online && choice.generation == m._generation)
        {
            m._online = false;
            Log(warning) << "编译服务器下线 " << m.GetIp() << ":" << m.GetPort() << endl;
        }
        return m._balance;
    }

private:
    bool LoadConfigFile(const string& config)
    {
        std::ifstream in(config);
        string line;
        while (getline(in, line))
        {
            vector<string> token;
            StringUtil::StringSplit(line, &token, ":");
            if (token.size() != 2 || token[0].empty())
            {
                continue;
            }
            char* end = nullptr;
            long port = std::strtol(token[1].c_str(), &end, 10);
            if (port < 1 || port > 65535 || (*end != '\0' && !(*end == '\r' && end[1] == '\0')))
            {
                continue;
            }
            mac.emplace_back(token[0], static_cast<int>(port));
        }
        if (mac.empty())
        {
            return false;
        }
        Log(info) << "主机配置文件加载成功" << endl;
        return true;
    }

    void CheckOffline()
    {
        std::unique_lock<std::mutex> lock(_mtx);
        while (!_cv.wait_for(lock, std::chrono::seconds(2), [this] { return _stop; }))
        {
            for (Machine& m : mac)
            {
                if (m._online)
                {
                    continue;
                }

                //HTTP 探测期间放开锁，让其他节点照常接收请求
                lock.unlock();
                Client clt(m.GetIp(), m.GetPort());
                clt.set_connection_timeout(1);
                clt.set_read_timeout(1);
                clt.set_write_timeout(1);
                auto res = clt.Get("/health");
                lock.lock();

                if (_stop)
                {
                    return;
                }
                if (res && res->status == 200 && res->body == "bearOJ compiler")
                {
                    m._online = true;
                    ++m._generation;
                    Log(info) << "编译服务器恢复上线 " << m.GetIp() << ":" << m.GetPort() << endl;
                }
            }
        }
    }

    vector<Machine> mac;
    std::mutex _mtx;
    std::condition_variable _cv;
    bool _stop = false;
    std::thread _health;
};

class Control
{
public:
    Control() {}
    ~Control() {}
    bool AllQuestion(string* html)
    {
        vector<question> arr;
        if (model_.GetAllQuestion(&arr))
        {
            std::sort(arr.begin(), arr.end(),
                      [](const question& q1, const question& q2) { return atoi(q1.id.c_str()) < atoi(q2.id.c_str()); });
            if (view_.AllAppendHtml(arr, html))
            {
                return true;
            }
        }
        *html = "获取题目列表失败";
        return false;
    }

    bool OneQuestion(const string& id, string* html)
    {
        question q;
        if (model_.GetNumQusetion(id, &q) && view_.OneAppendHtml(q, html))
        {
            return true;
        }
        *html = "获取题目详情失败";
        return false;
    }

    bool Judge(const string& id, const string& in_json, string* out)
    {
        Json::Value in_value;
        Json::Reader reader;
        if (!reader.parse(in_json, in_value) || !in_value.isObject() || !in_value["code"].isString())
        {
            return JudgeError("提交格式错误", out);
        }
        string code = in_value["code"].asString();
        if (code.empty())
        {
            return JudgeError("提交的代码是空", out);
        }

        question q;
        if (!model_.GetNumQusetion(id, &q))
        {
            return JudgeError("获取题目失败", out);
        }

        Json::Value out_value;
        out_value["code"] = code + "\n" + q.tail; //加个换行符 防止出现}#这种错误
        out_value["input"] = "";
        out_value["cpu_limit"] = q.cpu_limit;
        out_value["mem_limit"] = q.mem_limit;
        Json::FastWriter writer;
        string outfile = writer.write(out_value);

        //一次提交最多请求每台机器一次
        vector<bool> tried(best_.MachineCount(), false);
        LoadBalance::Choice choice;
        while (best_.SmartChoice(tried, &choice))
        {
            tried[choice.id] = true;
            const Machine* m = choice.machine;
            Result res;
            try
            {
                Client clt(m->GetIp(), m->GetPort());
                clt.set_connection_timeout(2);
                clt.set_read_timeout(std::max<time_t>(60, static_cast<time_t>(q.cpu_limit) + 30));
                clt.set_write_timeout(5);
                res = clt.Post("/compiler_and_run", outfile, "application/json");
            }
            catch (...)
            {
                best_.Finish(choice, false);
                throw;
            }

            int balance = best_.Finish(choice, !res);
            if (res && res->status == 200)
            {
                Json::Value result;
                if (reader.parse(res->body, result) && result.isObject() &&
                    result["code"].isInt() && result["result"].isString())
                {
                    *out = res->body;
                    Log(info) << "运行主机 " << choice.id << " " << m->GetIp() << ":" << m->GetPort()
                              << " 当前负载 " << balance << endl;
                    return true;
                }
            }
            if (res)
            {
                Log(warning) << "编译服务器返回异常 " << m->GetIp() << ":" << m->GetPort()
                             << " HTTP " << res->status << endl;
            }
        }
        return JudgeError("编译服务暂不可用", out);
    }

private:
    bool JudgeError(const string& message, string* out)
    {
        Json::Value value;
        value["code"] = -4;
        value["result"] = message;
        Json::FastWriter writer;
        *out = writer.write(value);
        return false;
    }

    Model model_;
    View view_;
    LoadBalance best_;
};
} // namespace core_control