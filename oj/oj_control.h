#pragma once
#include "../comm/httplib.h"
#include "../comm/log.h"
#include "../comm/util.h"
#include "oj_model_mysql.h" // 文件版改成 "oj_model.h"
#include "oj_view.h"
#include <algorithm> // std::sort
#include <chrono>
#include <condition_variable>
#include <fstream>
#include <jsoncpp/json/json.h>
#include <mutex>
#include <stdexcept>
#include <thread>
namespace bear
{
namespace oj
{
namespace control
{
using std::string;
using namespace bear::oj::model;
using namespace bear::oj::logging;
using namespace bear::oj::util;
using namespace bear::oj::view;
using std::endl;
using std::vector;
using namespace httplib;
class Machine
{
public:
    Machine(const string& ip, int port)
        : ip_(ip)
        , port_(port)
    {
    }

    const string& GetIp() const { return ip_; }
    int GetPort() const { return port_; }

private:
    friend class LoadBalance;
    string ip_;
    int port_;
    int balance_ = 0;
    bool online_ = true;
    unsigned long long generation_ = 0;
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
        health_thread_ = std::thread(&LoadBalance::CheckOffline, this);
    }

    ~LoadBalance()
    {
        {
            std::lock_guard<std::mutex> lock(mutex_);
            stop_ = true;
        }
        cv_.notify_one();
        health_thread_.join();
    }

    size_t MachineCount() const { return machines_.size(); }

    bool SmartChoice(const vector<bool>& tried, Choice* choice)
    {
        std::lock_guard<std::mutex> lock(mutex_);
        int best = -1;
        for (size_t i = 0; i < machines_.size(); ++i)
        {
            if (!tried[i] && machines_[i].online_ && (best == -1 || machines_[i].balance_ < machines_[best].balance_))
            {
                best = i;
            }
        }
        if (best == -1)
        {
            return false;
        }

        Machine& m = machines_[best];
        //选中和增加负载放在同一把锁里
        ++m.balance_;
        *choice = {best, m.generation_, &m};
        return true;
    }

    int Finish(const Choice& choice, bool disconnected)
    {
        std::lock_guard<std::mutex> lock(mutex_);
        Machine& m = machines_[choice.id];
        --m.balance_;

        //节点下线也保留在途请求的计数，旧请求只能结束自己的计数
        if (disconnected && m.online_ && choice.generation == m.generation_)
        {
            m.online_ = false;
            BEAR_OJ_LOG(warning) << "编译服务器下线 " << m.GetIp() << ":" << m.GetPort() << endl;
        }
        return m.balance_;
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
            machines_.emplace_back(token[0], static_cast<int>(port));
        }
        if (machines_.empty())
        {
            return false;
        }
        BEAR_OJ_LOG(info) << "主机配置文件加载成功" << endl;
        return true;
    }

    void CheckOffline()
    {
        std::unique_lock<std::mutex> lock(mutex_);
        while (!cv_.wait_for(lock, std::chrono::seconds(2), [this] { return stop_; }))
        {
            for (Machine& m : machines_)
            {
                if (m.online_)
                {
                    continue;
                }

                // HTTP 探测期间放开锁，让其他节点照常接收请求
                lock.unlock();
                Client clt(m.GetIp(), m.GetPort());
                clt.set_connection_timeout(1);
                clt.set_read_timeout(1);
                clt.set_write_timeout(1);
                auto res = clt.Get("/health");
                lock.lock();

                if (stop_)
                {
                    return;
                }
                if (res && res->status == 200 && res->body == "bearOJ compiler")
                {
                    m.online_ = true;
                    ++m.generation_;
                    BEAR_OJ_LOG(info) << "编译服务器恢复上线 " << m.GetIp() << ":" << m.GetPort() << endl;
                }
            }
        }
    }

    vector<Machine> machines_;
    std::mutex mutex_;
    std::condition_variable cv_;
    bool stop_ = false;
    std::thread health_thread_;
};

class Control
{
public:
    Control() {}
    ~Control() {}
    bool AllQuestion(string* html)
    {
        vector<Question> arr;
        if (model_.GetAllQuestions(&arr))
        {
            std::sort(arr.begin(), arr.end(),
                      [](const Question& q1, const Question& q2) { return atoi(q1.id.c_str()) < atoi(q2.id.c_str()); });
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
        Question q;
        if (model_.GetQuestionById(id, &q) && view_.OneAppendHtml(q, html))
        {
            return true;
        }
        *html = "获取题目详情失败";
        return false;
    }

    bool Judge(const string& id, const string& code, Json::Value* out)
    {
        Json::Reader reader;
        Question q;
        if (!model_.GetQuestionById(id, &q))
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
                clt.set_payload_max_length(256 * 1024);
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
                if (reader.parse(res->body, result) && result.isObject() && result["code"].isInt() &&
                    result["result"].isString())
                {
                    *out = std::move(result);
                    BEAR_OJ_LOG(info) << "运行主机 " << choice.id << " " << m->GetIp() << ":" << m->GetPort()
                                      << " 当前负载 " << balance << endl;
                    return true;
                }
            }
            if (res)
            {
                BEAR_OJ_LOG(warning) << "编译服务器返回异常 " << m->GetIp() << ":" << m->GetPort() << " HTTP "
                                     << res->status << endl;
            }
        }
        return JudgeError("编译服务暂不可用", out);
    }

private:
    bool JudgeError(const string& message, Json::Value* out)
    {
        Json::Value value;
        value["code"] = -4;
        value["result"] = message;
        *out = std::move(value);
        return false;
    }

    Model model_;
    View view_;
    LoadBalance best_;
};
} // namespace control
} // namespace oj
} // namespace bear
