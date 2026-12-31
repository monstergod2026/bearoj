# BearOJ

BearOJ 是一个基于 C++11 的负载均衡在线判题系统，支持题目浏览、C++ 代码提交、编译运行和测试结果展示。OJ 服务负责题库与请求调度，多个独立的编译节点负责评测。

[系统架构](#系统架构) · [核心设计](#核心设计) · [本地运行](#本地运行) · [验证](#验证) · [项目演进与开发计划](#项目演进与开发计划)

## 项目特点

- **异步判题**。提交成功返回查询凭据，独立调度线程从有界队列取任务，题目页轮询结果。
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
        Routes <-->|提交与查询| Queue[有界队列与结果表]
        Queue --> Scheduler[判题线程] --> Controller
        Controller <-->|查询题目| Model[Model 数据层]
        Controller <-->|题目数据与 HTML| View[View 视图层]
    end
    Model <-->|读取| DB[(MySQL / 文件题库)]
    Controller <-->|HTTP + JSON| Workers[多个编译节点]
    Workers --> Run[g++ 编译及子进程运行]
```

| MVC 层 | 源码 | 职责 |
| --- | --- | --- |
| Model | [`oj_model_mysql.h`](oj/oj_model_mysql.h)、[`oj_model.h`](oj/oj_model.h) | 读取题目列表、题目详情和判题所需的数据 |
| View | [`oj_view.h`](oj/oj_view.h) | 用 ctemplate 渲染题目列表页和题目详情页 |
| Controller | [`oj_control.h`](oj/oj_control.h) | 协调题库查询和页面渲染，处理代码提交并选择编译节点 |

调度线程出队并释放队列锁后，Controller 通过 Model 读取题目，将测试代码拼接到用户代码后，再选一个编译节点发起评测。节点将编译和运行结果以 JSON 返回，浏览器根据响应展示编译错误、运行异常或逐用例结果。

| 目录 | 职责 |
| --- | --- |
| [`comm/`](comm) | HTTP 库、日志和工具函数 |
| [`oj/`](oj) | MVC 层和 HTTP 路由 |
| [`compiler_service/`](compiler_service) | 编译、运行、临时文件管理和健康检查 |

主要依赖为 cpp-httplib、JsonCpp、ctemplate、Boost 和 MySQL C API。

## 核心设计

### 异步提交与查询

1. `POST /judge/1` 发送 `{"code":"..."}`。请求体上限 128 KiB，超限返回 413，格式错误或空代码返回 400。入队成功返回 202 和 `submission_id`、`token` 两个字符串。旧客户端需改为查询结果。
2. `GET /result/{submission_id}` 携带请求头 `X-Result-Token: <token>`。令牌是本次提交的查询凭证，勿放入 URL。凭证错误、记录已淘汰或不存在都返回 404。
3. 读取 `state`。排队为 `PENDING`，执行中为 `RUNNING`。有效评测响应为 `FINISHED`，保留原有的 `code`、`result` 等字段，编译错误也属于这一状态。题目读取失败、无可用节点或调度异常为 `FAILED`，错误码为 -4。页面只重试查询，不自动重复提交。

[JudgeQueue](oj/judge_queue.h) 默认启动 3 个线程，另允许 64 个任务排队。满时立即返回 503 和 `Retry-After: 2`。调度线程出队后才查询题目、选择节点，等待节点期间不持有队列锁。单次节点响应限制为 256 KiB。正常析构时停止接收并处理剩余任务，强制终止进程无法保证完成。

状态仅在单个 OJ 进程内保存，按完成顺序保留最近 256 条终态记录。重启会丢失任务和结果。当前没有账户级提交历史或持久化恢复。


### 多个请求同时到达时，如何选择编译节点？

编译耗时随提交内容变化。即使各节点收到的请求总数相同，尚未完成的任务数也可能相差很大。BearOJ 用每个节点的**在途请求数**估计当前负载。

在 [LoadBalance](oj/oj_control.h) 中，`SmartChoice()` 跳过离线节点和本次提交已经尝试过的节点，选出在途请求最少的节点，并在释放互斥锁前将计数加一。如果先解锁再计数，两个线程就可能根据同一份旧计数做出选择。

HTTP 请求在锁外执行。收到响应、连接失败或调用抛出异常时，`Finish()` 都会扣回这次请求的计数。这个策略无需节点上报 CPU 指标，代价是一次耗时很长的编译和一次很快结束的编译都只计为一个请求。

### 节点恢复后，旧请求失败怎么办？

假设两个请求先后发往同一个节点。第一个请求连接失败后，节点下线。后台探测确认节点已恢复，此时第二个请求才报告失败。如果只检查节点当前是否在线，刚恢复的节点就会再次被下线。

```mermaid
sequenceDiagram
    participant A as 请求 A
    participant B as 请求 B
    participant S as 调度器
    participant H as 健康检查线程
    S->>A: 分配节点 N，记录第 3 代
    S->>B: 分配节点 N，记录第 3 代
    A->>S: 连接失败，节点 N 下线
    H->>S: 健康检查通过，节点 N 恢复为第 4 代
    B->>S: 第 3 代请求延迟报错
    Note over S: 扣回 B 的计数，保留第 4 代在线状态
```

[调度器](oj/oj_control.h) 在派单时保存节点的 `generation_`。后台线程对离线节点发起 `GET /health`，收到 HTTP 200 且正文为 `bearOJ compiler` 时恢复派单并递增代际。只有请求记录的代际与节点当前代际一致，连接失败才会触发下线。

| 编译节点返回情况 | 当前提交如何处理 | 节点状态 |
| --- | --- | --- |
| 返回有效评测结果，包括用户代码编译失败 | 直接返回结果 | 保持在线 |
| 收到非 200 响应或结果格式异常 | 尝试其他在线节点 | 不因这次响应下线 |
| 未收到 HTTP 响应 | 尝试其他在线节点 | 按代际判断是否下线 |

每次提交对每个节点最多尝试一次。没有可选节点时，OJ 返回“编译服务暂不可用”。若节点已经执行了代码但响应丢失，其他节点仍可能重复执行这次提交。

### 题目列表和详情为何采用两种 SQL 写法？

[MySQL 数据层](oj/oj_model_mysql.h) 将查询方式与连接管理分开。`MysqlPool` 使用互斥锁和条件变量管理四个连接槽位，首次借用时建连，等待空位最多两秒。借出前检查已有连接，失效时尝试重连。连接由带自定义删除器的 `unique_ptr` 持有，函数提前返回也会自动归还。

| 场景 | 查询方式 | 结果处理 |
| --- | --- | --- |
| 浏览题目列表 | `mysql_query()` 执行固定 SQL | 用 `mysql_store_result()` 获取结果集，逐行读取题号、标题和难度 |
| 打开题目或提交代码 | 检查题号格式和范围，将整数绑定到 `WHERE id = ?` | 先读取变长字段的字节数，再用 `mysql_stmt_fetch_column()` 取回完整题面和代码 |

### 编译和运行分别由谁负责？

[编译模块](compiler_service/compiler.h) 创建子进程执行 g++，将编译诊断重定向到文件。编译成功后，[运行模块](compiler_service/run_service.h) 在另一个子进程中重定向标准输入输出和标准错误，设置资源限制并执行程序。父进程通过 `waitpid()` 获取退出状态，[评测模块](compiler_service/compiler_and_run.h) 汇总结果并清理临时文件。

`RLIMIT_CPU` 限制进程消耗的 CPU 时间，`RLIMIT_AS` 限制虚拟地址空间。等待 I/O 的时间可能超过 CPU 时间限制。当前实现没有完整的沙箱隔离，适合在受控环境中运行。

## 本地运行

运行环境为 Linux 或 WSL，默认题库需要可访问的 MySQL 服务。Ubuntu 可通过以下命令安装构建依赖并编译。

```bash
sudo apt install build-essential libboost-dev libjsoncpp-dev libctemplate-dev libmysqlclient-dev
make -C oj
make -C compiler_service
```

题目页模板随源码维护。从 Git 克隆后还需准备 `oj/template/allquestion.html`、`oj/wwwroot/`，文件题库模式另需 `oj/question/`。

### 题库配置

在 MySQL 创建 `oj` 数据库后，执行 [`oj/questions.sql`](oj/questions.sql) 建表。示例数据位于本地 `oj/question/seed_questions.sql`，可导入 `oj`。运行账号需要 `oj.questions` 的 `SELECT` 权限。

| 环境变量 | 默认值 |
| --- | --- |
| `BEAROJ_MYSQL_HOST` | `127.0.0.1` |
| `BEAROJ_MYSQL_PORT` | `3306` |
| `BEAROJ_MYSQL_DB` | `oj` |
| `BEAROJ_MYSQL_USER` | `sleepybear` |
| `BEAROJ_MYSQL_PASSWORD` | 运行时提供 |

文件题库读取 `oj/question/question.list` 和各题目录下的 `desc.txt`、`header.cpp`、`tail.cpp`。切换时把 [`oj/oj_control.h`](oj/oj_control.h) 中的 `oj_model_mysql.h` 改为 `oj_model.h`，再执行 `make -C oj`。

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

运行 `make -C oj test` 可独立验证队列满载、查询凭据、异常恢复、结果淘汰和析构时处理待执行任务，无需启动数据库或编译节点。

异步接口在文件题库模式下验证过 3 个线程忙、64 个任务排队时返回 503，题目仍能访问，放行后 67 条结果逐一匹配。另用真实编译节点验证了第 1 题的 4 个用例及编译错误。以下为改造前的验证记录。

文件版和 MySQL 版均通过 20 道题的端到端评测验证，共包含 103 个测试用例。另外验证了节点下线、重启后恢复派单，以及异常响应时的有限重试。

## 项目演进与开发计划

| 问题描述 | 解决方案 | 开发进度 |
| --- | --- | --- |
| 并发请求可能依据同一份负载数据选中同一节点 | 在同一临界区内选择在途请求最少的在线节点并递增计数，请求结束后扣回计数。 | 已完成（2026.12） |
| 编译节点失联后，后续请求仍可能被派往故障节点 | 暂停向失联节点派单，本次提交改试其他节点。后台健康检查通过后恢复派单。 | 已完成（2026.12） |
| 节点恢复后，旧请求的延迟报错可能使其再次下线 | 派单时记录节点代际，恢复时递增代际。旧请求只扣回自己的在途计数。 | 已完成（2026.12） |
| 每次查询都新建 MySQL 连接会产生重复开销 | 通过线程安全的连接池复用连接，使用 RAII 自动归还，借出前检查连接是否有效。 | 已完成（2026.12） |
| 热门题目被反复访问时，每次都要读取相同的题目详情 | 引入 Redis 缓存题目详情，设置过期时间，未命中或缓存不可用时回查 MySQL。 | 预计 2026 年 12 月底 |
| 同步评测期间，HTTP 工作线程需要等待编译和运行结束 | 用线程池和有界队列异步评测，提交后返回任务 ID，支持查询进度与结果。 | 已完成（2026.12），提交历史待做 |
| 现有进程资源限制无法隔离宿主机文件，也无法限制实际等待时长 | 用 Docker 隔离评测环境，限制 CPU、内存和进程数，增加单次评测超时。 | 预计 2027 年 1 月底 |
| 短时间内大量提交可能占满评测队列 | 队列已满时返回 503，后续增加用户级限流。 | 预计 2027 年 2 月中旬 |
| 在途请求数相同时，不同节点的处理能力和任务耗时仍可能相差很大 | 结合节点处理能力、在途请求数和历史响应时间调整调度权重。 | 预计 2027 年 2 月底 |
| 评测变慢时，难以区分排队等待和节点执行耗时 | 使用 Prometheus 采集队列长度、节点负载、各阶段耗时与失败率，通过 Grafana 展示变化趋势。 | 预计 2027 年 3 月中旬 |

## 许可证

[Apache License 2.0](LICENSE)

## C++ 命名迁移

自有头文件从 `.hpp` 改为 `.h`，例如 `oj/judge_queue.h`。调用方将 `core_control::JudgeQueue` 改为 `bear::oj::control::JudgeQueue`。编译服务入口为 `compiler_service/compiler_service.cpp`。

类和函数使用大驼峰，普通变量使用下划线分词，私有成员追加下划线。格式遵循仓库根目录的 `.clang-format`。HTTP 路径、JSON 字段和数据库字段保持不变。
