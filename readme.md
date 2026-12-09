# BearOJ

BearOJ 是一个基于 C++11 的负载均衡在线判题系统，支持题目浏览、C++ 代码提交、编译运行和测试结果展示。OJ 服务负责题库与请求调度，多个独立的编译节点负责评测。

## 项目特点

- **最少在途请求调度**。从在线节点中选择待完成请求最少的节点，选择和负载加一在同一临界区完成。请求结束后释放计数。
- **故障切换与恢复**。请求失败时可尝试其他节点，每次提交在同一节点最多尝试一次。后台检查离线节点，`/health` 探测成功后恢复派单。
- **子进程编译与运行**。使用 `fork`、`exec`、`dup2` 和 `waitpid` 启动并等待子进程。运行阶段设置 CPU 时间和地址空间上限，并收集编译诊断、标准输出和标准错误。

## 系统架构

OJ 服务采用 MVC 分层。HTTP 路由接收浏览器请求，并调用 Controller 处理题目浏览和提交。

```mermaid
flowchart LR
    Browser[浏览器] <-->|HTTP| Routes
    subgraph OJ[OJ 服务]
        Routes[HTTP 路由] <--> Controller[Controller 控制层]
        Controller <-->|查询题目| Model[Model 数据层]
        Controller <-->|题目数据与 HTML| View[View 视图层]
    end
    Model <-->|读取| DB[(MySQL / 文件题库)]
    Controller <-->|HTTP + JSON| Workers[多个编译节点]
    Workers --> Run[g++ 编译及子进程运行]
```

| MVC 层 | 源码 | 职责 |
| --- | --- | --- |
| Model | [`oj_model_mysql.hpp`](oj/oj_model_mysql.hpp)、[`oj_model.hpp`](oj/oj_model.hpp) | 读取题目列表、题目详情和判题所需的数据 |
| View | [`oj_view.hpp`](oj/oj_view.hpp) | 用 ctemplate 渲染题目列表页和题目详情页 |
| Controller | [`oj_control.hpp`](oj/oj_control.hpp) | 协调题库查询和页面渲染，处理代码提交并选择编译节点 |

浏览器提交代码后，Controller 通过 Model 读取题目，将测试代码拼接到用户代码后，再选一个编译节点发起评测。节点将编译和运行结果以 JSON 返回，浏览器根据响应展示编译错误、运行异常或逐用例结果。

| 目录 | 职责 |
| --- | --- |
| [`comm/`](comm) | HTTP 库、日志和工具函数 |
| [`oj/`](oj) | MVC 层和 HTTP 路由 |
| [`compiler_service/`](compiler_service) | 编译、运行、临时文件管理和健康检查 |

主要依赖为 cpp-httplib、JsonCpp、ctemplate、Boost 和 MySQL C API。

## 本地运行

运行环境为 Linux 或 WSL，默认题库需要可访问的 MySQL 服务。Ubuntu 可通过以下命令安装构建依赖并编译。

```bash
sudo apt install build-essential libboost-dev libjsoncpp-dev libctemplate-dev libmysqlclient-dev
make -C oj
make -C compiler_service
```

页面运行需要本地资源 `oj/template/` 和 `oj/wwwroot/`。这两个目录和 `oj/question/` 均由 `.gitignore` 排除。从 Git 克隆后需另外准备对应资源。

### 题库配置

在 MySQL 创建 `oj` 数据库后，执行 [`oj/questions.sql`](oj/questions.sql) 建表。示例数据位于本地 `oj/question/seed_questions.sql`，可导入 `oj`。运行账号需要 `oj.questions` 的 `SELECT` 权限。

| 环境变量 | 默认值 |
| --- | --- |
| `BEAROJ_MYSQL_HOST` | `127.0.0.1` |
| `BEAROJ_MYSQL_PORT` | `3306` |
| `BEAROJ_MYSQL_DB` | `oj` |
| `BEAROJ_MYSQL_USER` | `sleepybear` |
| `BEAROJ_MYSQL_PASSWORD` | 运行时提供 |

文件题库读取 `oj/question/question.list` 和各题目录下的 `desc.txt`、`header.cpp`、`tail.cpp`。切换时把 [`oj/oj_control.hpp`](oj/oj_control.hpp) 中的 `oj_model_mysql.hpp` 改为 `oj_model.hpp`，再执行 `make -C oj`。

### 启动服务

编译节点地址在 [`oj/service/machine.list`](oj/service/machine.list) 中配置，默认使用本机的 `8081`、`8082`、`8083`。在三个终端中分别从 `compiler_service/` 目录启动，将端口替换为各节点的端口。

```bash
cd compiler_service
mkdir -p Temp
./run 8081
```

在另一个终端从项目根目录启动 OJ。

```bash
cd oj
read -rsp 'MySQL password: ' BEAROJ_MYSQL_PASSWORD
printf '\n'
BEAROJ_MYSQL_PASSWORD="$BEAROJ_MYSQL_PASSWORD" ./run
```

浏览器访问 `http://127.0.0.1:8080/all_questions`。编译节点可通过 `curl -fsS http://127.0.0.1:8081/health` 检查。

## 验证

文件版和 MySQL 版均通过 20 道题的端到端评测验证，共包含 103 个测试用例。另外验证了节点下线、重启后恢复派单，以及异常响应时的有限重试。

## 后续开发计划

| 预计时间 | 计划交付 |
| --- | --- |
| 2026 年 12 月底 | 使用 Redis 缓存题目详情，缓存未命中或 Redis 不可用时由 MySQL 提供数据。 |
| 2027 年 1 月中旬 | 通过 Docker Compose 启动多个编译节点，支持资源限制和单次评测超时。 |
| 2027 年 1 月底 | 页面展示通过、答案错误、编译错误、运行错误和超时，并提供提交历史。 |
| 2027 年 2 月中旬 | 限制并发编译和排队长度，队列满时返回繁忙，记录各阶段耗时。 |
| 2027 年 2 月底 | 支持切换轮询、最少在途请求和加权调度，提供节点请求分布与 P95 延迟对比。 |
| 2027 年 3 月中旬 | 提供 gRPC 评测接口，支持提交代码并获取结构化评测结果。 |

## 许可证

[Apache License 2.0](LICENSE)
