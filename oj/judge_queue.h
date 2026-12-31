#pragma once
#include <condition_variable>
#include <functional>
#include <jsoncpp/json/json.h>
#include <mutex>
#include <queue>
#include <stdexcept>
#include <string>
#include <sys/random.h>
#include <thread>
#include <unordered_map>
#include <vector>

namespace bear
{
namespace oj
{
namespace control
{
class JudgeQueue
{
    using string = std::string;
    using Judge = std::function<bool(const string&, const string&, Json::Value*)>;
    struct Task
    {
        string id, question, code;
    };
    struct Record
    {
        string token;
        string state = "PENDING";
        Json::Value result;
    };

public:
    explicit JudgeQueue(Judge judge, size_t workers = 3, size_t capacity = 64, size_t history = 256)
        : judge_(std::move(judge))
        , capacity_(capacity)
        , history_(history)
    {
        if (!workers || !capacity || !history)
            throw std::invalid_argument("判题线程数、队列长度和结果容量必须为正");
        try
        {
            for (size_t i = 0; i < workers; ++i)
                workers_.emplace_back(&JudgeQueue::JudgeWorker, this);
        }
        catch (...)
        {
            Stop();
            throw;
        }
    }

    ~JudgeQueue() { Stop(); }

    bool Submit(const string& question, string code, Json::Value* reply)
    {
        string id = RandomHex(), token = RandomHex();
        {
            std::lock_guard<std::mutex> lock(mutex_);
            if (stopping_ || pending_.size() >= capacity_)
                return false;
            while (records_.count(id))
                id = RandomHex();
            records_[id].token = token;
            pending_.push({id, question, std::move(code)});
        }
        ready_.notify_one();
        (*reply)["submission_id"] = id;
        (*reply)["token"] = token;
        return true;
    }

    bool Lookup(const string& id, const string& token, Json::Value* reply)
    {
        std::lock_guard<std::mutex> lock(mutex_);
        auto it = records_.find(id);
        if (it == records_.end() || it->second.token != token)
            return false;
        *reply = it->second.result;
        (*reply)["state"] = it->second.state;
        return true;
    }

private:
    static string RandomHex()
    {
        unsigned char bytes[16];
        if (getrandom(bytes, sizeof(bytes), 0) != sizeof(bytes))
            throw std::runtime_error("无法生成提交凭据");
        const char* hex = "0123456789abcdef";
        string value;
        for (auto byte : bytes)
        {
            value += hex[byte >> 4];
            value += hex[byte & 15];
        }
        return value;
    }

    void Stop()
    {
        {
            std::lock_guard<std::mutex> lock(mutex_);
            stopping_ = true;
        }
        ready_.notify_all();
        for (auto& worker : workers_)
            worker.join();
    }

    void JudgeWorker()
    {
        for (;;)
        {
            Task task;
            {
                std::unique_lock<std::mutex> lock(mutex_);
                ready_.wait(lock, [this] { return stopping_ || !pending_.empty(); });
                if (pending_.empty())
                    return; // 正常析构时先处理完已接收的任务
                task = std::move(pending_.front());
                pending_.pop();
                records_.at(task.id).state = "RUNNING";
            }

            Json::Value result;
            bool ok = false;
            try
            {
                ok = judge_(task.question, task.code, &result);
            }
            catch (...)
            {
                result = Json::Value();
                result["code"] = -4;
                result["result"] = "判题服务内部异常";
            }

            std::lock_guard<std::mutex> lock(mutex_);
            auto& record = records_.at(task.id);
            record.result = std::move(result);
            record.state = ok ? "FINISHED" : "FAILED";
            completed_.push(task.id);
            if (completed_.size() > history_)
            {
                records_.erase(completed_.front());
                completed_.pop();
            }
        }
    }

    Judge judge_;
    const size_t capacity_, history_;
    std::mutex mutex_;
    std::condition_variable ready_;
    bool stopping_ = false;
    std::queue<Task> pending_;
    std::queue<string> completed_;
    std::unordered_map<string, Record> records_;
    std::vector<std::thread> workers_;
};
} // namespace control
} // namespace oj
} // namespace bear
