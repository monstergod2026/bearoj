#pragma once
#include "../comm/log.hpp"
#include "oj_question.hpp"
#include <algorithm>
#include <chrono>
#include <condition_variable>
#include <cstdlib>
#include <limits>
#include <memory>
#include <mutex>
#include <mysql.h>
#include <stdexcept>
#include <utility>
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
    // 写法一：题目列表没有外部参数，直接执行固定 SQL。
    bool GetAllQuestion(vector<question>* out)
    {
        auto my = _pool.GetConnection();
        if (!my)
            return false;

        const char* sql = "SELECT id, title, star FROM questions";
        if (mysql_query(my.get(), sql) != 0)
        {
            Log(error) << "查询题目列表失败 " << mysql_error(my.get()) << std::endl;
            return false;
        }

        // mysql_store_result 取回结果集，逐行读取，离开作用域时自动释放。
        std::unique_ptr<MYSQL_RES, decltype(&mysql_free_result)> res(mysql_store_result(my.get()), mysql_free_result);
        if (!res)
        {
            Log(error) << "读取题目列表失败 " << mysql_error(my.get()) << std::endl;
            return false;
        }
        while (MYSQL_ROW row = mysql_fetch_row(res.get()))
        {
            question q{};
            q.id = row[0];
            q.title = row[1];
            q.level = row[2];
            out->push_back(q);
        }
        return !out->empty();
    }

    // 写法二：题号来自请求，先检查输入，再将数值绑定到 SQL 的 ? 上。
    bool GetNumQusetion(const string& id, question* ques)
    {
        if (id.empty() || id.size() > 10 ||
            !std::all_of(id.begin(), id.end(), [](char c) { return c >= '0' && c <= '9'; }))
            return false;
        const long long value = std::stoll(id);
        if (value > std::numeric_limits<int>::max())
            return false;
        int number = static_cast<int>(value);

        auto my = _pool.GetConnection();
        if (!my)
            return false;

        // 1. 语句属于当前连接。局部变量按逆序析构，先关闭语句，再归还连接。
        std::unique_ptr<MYSQL_STMT, decltype(&mysql_stmt_close)> stmt(mysql_stmt_init(my.get()), mysql_stmt_close);
        if (!stmt)
        {
            Log(error) << "创建预处理语句失败 " << mysql_error(my.get()) << std::endl;
            return false;
        }
        const char sql[] = "SELECT title, star, question_desc, header, tail, time_limit, mem_limit "
                           "FROM questions WHERE id = ?";
        if (mysql_stmt_prepare(stmt.get(), sql, sizeof(sql) - 1) != 0)
        {
            Log(error) << "预处理题目查询失败 " << mysql_stmt_error(stmt.get()) << std::endl;
            return false;
        }

        // 2. 输入绑定按占位符顺序排列。MySQL 的 INT 对应 MYSQL_TYPE_LONG。
        MYSQL_BIND param{};
        param.buffer_type = MYSQL_TYPE_LONG;
        param.buffer = &number;
        if (mysql_stmt_bind_param(stmt.get(), &param) != 0 || mysql_stmt_execute(stmt.get()) != 0)
        {
            Log(error) << "执行题目查询失败 " << mysql_stmt_error(stmt.get()) << std::endl;
            return false;
        }

        // 3. 输出绑定按 SELECT 列顺序排列。主键唯一，找到一行即可。
        question q{};
        q.id = std::to_string(number);
        if (!FetchQuestion(stmt.get(), q))
            return false;
        *ques = std::move(q);
        return true;
    }

private:
    static bool FetchQuestion(MYSQL_STMT* stmt, question& q)
    {
        MYSQL_BIND columns[7]{};
        string* text[] = {&q.title, &q.level, &q.desc, &q.header, &q.tail};
        unsigned long lengths[5]{};
        // 变长文本先绑定长度，缓冲区保持为零，避免按固定大小截断题面或代码。
        for (unsigned int i = 0; i < 5; ++i)
        {
            columns[i].buffer_type = MYSQL_TYPE_STRING;
            columns[i].length = &lengths[i];
        }
        columns[5].buffer_type = MYSQL_TYPE_LONG;
        columns[5].buffer = &q.cpu_limit;
        columns[6].buffer_type = MYSQL_TYPE_LONG;
        columns[6].buffer = &q.mem_limit;
        if (mysql_stmt_bind_result(stmt, columns) != 0)
        {
            Log(error) << "绑定题目结果失败 " << mysql_stmt_error(stmt) << std::endl;
            return false;
        }

        const int status = mysql_stmt_fetch(stmt);
        if (status == MYSQL_NO_DATA)
            return false;
        // 第一次只取文本长度，非空文本可能使 fetch 返回 MYSQL_DATA_TRUNCATED。
        if (status != 0 && status != MYSQL_DATA_TRUNCATED)
        {
            Log(error) << "读取题目失败 " << mysql_stmt_error(stmt) << std::endl;
            return false;
        }

        // 按实际字节数分配空间，从当前行取回每个字段的完整内容。
        for (unsigned int i = 0; i < 5; ++i)
        {
            if (lengths[i] == 0)
                continue;
            text[i]->resize(lengths[i]);
            columns[i].buffer = &(*text[i])[0];
            columns[i].buffer_length = lengths[i];
            if (mysql_stmt_fetch_column(stmt, &columns[i], i, 0) != 0)
            {
                Log(error) << "读取题目文本失败 " << mysql_stmt_error(stmt) << std::endl;
                return false;
            }
        }
        return true;
    }

    MysqlPool _pool;
};
} // namespace core_model
