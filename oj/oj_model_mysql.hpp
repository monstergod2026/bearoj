#pragma once
#include "../comm/log.hpp"
#include "oj_question.hpp"
#include <algorithm>
#include <chrono>
#include <condition_variable>
#include <cstdlib>
#include <memory>
#include <mutex>
#include <mysql.h>
#include <stdexcept>
#include <vector>

namespace core_model
{
using namespace core_log;
using std::string;
using std::vector;

class MysqlPool
{
    struct ReturnConnection
    {
        MysqlPool* pool;
        void operator()(MYSQL* my) const { pool->PutBack(my); }
    };

    static const char* Config(const char* name, const char* default_value)
    {
        const char* value = std::getenv(name);
        return value ? value : default_value;
    }

public:
    using Connection = std::unique_ptr<MYSQL, ReturnConnection>;

    MysqlPool()
        : _idle(4, nullptr)
        , _host(Config("BEAROJ_MYSQL_HOST", "127.0.0.1"))
        , _user(Config("BEAROJ_MYSQL_USER", "sleepybear"))
        , _password(Config("BEAROJ_MYSQL_PASSWORD", ""))
        , _database(Config("BEAROJ_MYSQL_DB", "oj"))
    {
        const char* port = Config("BEAROJ_MYSQL_PORT", "3306");
        char* end = nullptr;
        long value = std::strtol(port, &end, 10);
        if (*end != '\0' || value < 1 || value > 65535)
        {
            throw std::runtime_error("MySQL 端口配置错误");
        }
        _port = static_cast<unsigned int>(value);

        //先在主线程初始化客户端库，再启动处理请求的线程
        static struct MysqlLibrary
        {
            MysqlLibrary()
            {
                if (mysql_library_init(0, nullptr, nullptr) != 0)
                {
                    throw std::runtime_error("MySQL 客户端初始化失败");
                }
            }
            ~MysqlLibrary() { mysql_library_end(); }
        } library;
    }

    ~MysqlPool()
    {
        for (MYSQL* my : _idle)
        {
            if (my)
            {
                mysql_close(my);
            }
        }
    }

    Connection GetConnection()
    {
        //一个线程可能借到其他线程之前创建的连接
        thread_local struct MysqlThread
        {
            bool ready = mysql_thread_init() == 0;
            ~MysqlThread()
            {
                if (ready)
                {
                    mysql_thread_end();
                }
            }
        } thread;
        if (!thread.ready)
        {
            return Connection(nullptr, {this});
        }

        MYSQL* my = nullptr;
        {
            std::unique_lock<std::mutex> lock(_mtx);
            if (!_cv.wait_for(lock, std::chrono::seconds(2), [this] { return !_idle.empty(); }))
            {
                Log(warning) << "等待 MySQL 连接超时" << std::endl;
                return Connection(nullptr, {this});
            }
            my = _idle.back();
            _idle.pop_back();
        }

        //空位第一次使用时建连接，失效的连接重新建立
        if (my && mysql_ping(my) != 0)
        {
            mysql_close(my);
            my = nullptr;
        }
        if (!my)
        {
            my = Connect();
            if (!my)
            {
                PutBack(nullptr);
            }
        }
        return Connection(my, {this});
    }

private:
    MYSQL* Connect()
    {
        MYSQL* my = mysql_init(nullptr);
        if (!my)
        {
            Log(error) << "创建 MySQL 连接句柄失败" << std::endl;
            return nullptr;
        }

        unsigned int timeout = 2;
        mysql_options(my, MYSQL_OPT_CONNECT_TIMEOUT, &timeout);
        mysql_options(my, MYSQL_OPT_READ_TIMEOUT, &timeout);
        mysql_options(my, MYSQL_OPT_WRITE_TIMEOUT, &timeout);
        if (!mysql_real_connect(my, _host.c_str(), _user.c_str(), _password.c_str(),
                                _database.c_str(), _port, nullptr, 0) ||
            mysql_set_character_set(my, "utf8mb4") != 0)
        {
            Log(error) << "连接 MySQL 失败 " << mysql_error(my) << std::endl;
            mysql_close(my);
            return nullptr;
        }
        return my;
    }

    void PutBack(MYSQL* my)
    {
        {
            std::lock_guard<std::mutex> lock(_mtx);
            _idle.push_back(my);
        }
        _cv.notify_one();
    }

    vector<MYSQL*> _idle;
    string _host;
    string _user;
    string _password;
    string _database;
    unsigned int _port;
    std::mutex _mtx;
    std::condition_variable _cv;
};

class Model
{
public:
    bool GetAllQuestion(vector<question>* out)
    {
        return QueryMysql("SELECT id, title, star FROM questions", false, out) && !out->empty();
    }

    bool GetNumQusetion(const string& id, question* ques)
    {
        //题号只接受数字，检查后才能拼到 SQL 里
        if (id.empty() || id.size() > 10 ||
            !std::all_of(id.begin(), id.end(), [](char c) { return c >= '0' && c <= '9'; }))
        {
            return false;
        }

        vector<question> result;
        string sql = "SELECT id, title, star, question_desc, header, tail, time_limit, mem_limit "
                     "FROM questions WHERE id = " + id;
        if (!QueryMysql(sql, true, &result) || result.size() != 1)
        {
            return false;
        }
        *ques = result[0];
        return true;
    }

private:
    bool QueryMysql(const string& sql, bool detail, vector<question>* out)
    {
        auto my = _pool.GetConnection();
        if (!my)
        {
            return false;
        }
        if (mysql_query(my.get(), sql.c_str()) != 0)
        {
            Log(error) << "查询 MySQL 失败 " << mysql_error(my.get()) << std::endl;
            return false;
        }

        std::unique_ptr<MYSQL_RES, decltype(&mysql_free_result)> res(mysql_store_result(my.get()), mysql_free_result);
        if (!res)
        {
            Log(error) << "读取 MySQL 结果失败 " << mysql_error(my.get()) << std::endl;
            return false;
        }
        while (MYSQL_ROW row = mysql_fetch_row(res.get()))
        {
            question q{};
            q.id = row[0];
            q.title = row[1];
            q.level = row[2];
            if (detail)
            {
                q.desc = row[3];
                q.header = row[4];
                q.tail = row[5];
                q.cpu_limit = row[6] ? atoi(row[6]) : 1;
                q.mem_limit = row[7] ? atoi(row[7]) : 30000;
            }
            out->push_back(q);
        }
        return true;
    }

    MysqlPool _pool;
};
} // namespace core_model
