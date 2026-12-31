/* Copyright (c) 2023 Renmin University of China
RMDB is licensed under Mulan PSL v2.
You can use this software according to the terms and conditions of the Mulan PSL v2.
You may obtain a copy of Mulan PSL v2 at:
        http://license.coscl.org.cn/MulanPSL2
THIS SOFTWARE IS PROVIDED ON AN "AS IS" BASIS, WITHOUT WARRANTIES OF ANY KIND,
EITHER EXPRESS OR IMPLIED, INCLUDING BUT NOT LIMITED TO NON-INFRINGEMENT,
MERCHANTABILITY OR FIT FOR A PARTICULAR PURPOSE.
See the Mulan PSL v2 for more details. */

#include <netinet/in.h>
#include <readline/history.h>
#include <readline/readline.h>
#include <signal.h>
#include <strings.h>
#include <sys/socket.h>
#include <unistd.h>
#include <atomic>
#include <condition_variable>
#include <cstring>
#include <new>
#include <string_view>
#include <unordered_set>

#include "errors.h"
#include "optimizer/optimizer.h"
#include "recovery/log_recovery.h"
#include "optimizer/plan.h"
#include "optimizer/planner.h"
#include "portal.h"
#include "analyze/analyze.h"

#define SOCK_PORT 8765
#define MAX_CONN_LIMIT 8

static volatile sig_atomic_t should_exit = 0;
static volatile sig_atomic_t listening_socket = -1;
static std::mutex clients_mutex;
static std::condition_variable clients_finished;
static std::unordered_set<int> clients;

// 构建全局所需的管理器对象
auto disk_manager = std::make_unique<DiskManager>();
auto buffer_pool_manager = std::make_unique<BufferPoolManager>(BUFFER_POOL_SIZE, disk_manager.get());
auto rm_manager = std::make_unique<RmManager>(disk_manager.get(), buffer_pool_manager.get());
auto ix_manager = std::make_unique<IxManager>(disk_manager.get(), buffer_pool_manager.get());
auto sm_manager = std::make_unique<SmManager>(disk_manager.get(), buffer_pool_manager.get(), rm_manager.get(), ix_manager.get());
auto lock_manager = std::make_unique<LockManager>();
auto txn_manager = std::make_unique<TransactionManager>(lock_manager.get(), sm_manager.get());
auto ql_manager = std::make_unique<QlManager>(sm_manager.get(), txn_manager.get());
auto log_manager = std::make_unique<LogManager>(disk_manager.get());
auto recovery = std::make_unique<RecoveryManager>(disk_manager.get(), buffer_pool_manager.get(), sm_manager.get(), log_manager.get());
auto planner = std::make_unique<Planner>(sm_manager.get());
auto optimizer = std::make_unique<Optimizer>(sm_manager.get(), planner.get());
auto portal = std::make_unique<Portal>(sm_manager.get());
auto analyze = std::make_unique<Analyze>(sm_manager.get());
pthread_mutex_t *buffer_mutex;

// 只唤醒监听线程，把连接收尾和写盘留给普通执行流程。
void sigint_handler(int /*signo*/) {
    should_exit = 1;
    const int fd = listening_socket;
    if (fd >= 0) {
        shutdown(fd, SHUT_RDWR);
    }
}

void close_client(int fd) {
    std::lock_guard<std::mutex> lock(clients_mutex);
    close(fd);
    clients.erase(fd);
    clients_finished.notify_all();
}

// 判断当前正在执行的是显式事务还是单条SQL语句的事务，并更新事务ID
void SetTransaction(txn_id_t *txn_id, Context *context) {
    context->txn_ = txn_manager->get_transaction(*txn_id);
    if(context->txn_ == nullptr || context->txn_->get_state() == TransactionState::COMMITTED ||
        context->txn_->get_state() == TransactionState::ABORTED) {
        txn_manager->retire(*txn_id);
        context->txn_ = txn_manager->begin(nullptr, context->log_mgr_);
        *txn_id = context->txn_->get_transaction_id();
        context->txn_->set_txn_mode(false);
    }
}

// 表级共享锁覆盖范围和空范围，事务结束前阻止同表写入产生幻读。
// 数据库目录锁保护表和索引元数据，允许不同表上的数据操作并行。
void lock_statement(const ast::TreeNode& statement, Context* context) {
    constexpr int catalog_fd = -1;
    auto* txn = context->txn_;
    if (dynamic_cast<const ast::TxnBegin*>(&statement) || dynamic_cast<const ast::TxnCommit*>(&statement) ||
        dynamic_cast<const ast::TxnAbort*>(&statement) || dynamic_cast<const ast::TxnRollback*>(&statement)) {
        return;
    }

    if (dynamic_cast<const ast::CreateTable*>(&statement) || dynamic_cast<const ast::DropTable*>(&statement) ||
        dynamic_cast<const ast::CreateIndex*>(&statement) || dynamic_cast<const ast::DropIndex*>(&statement)) {
        lock_manager->lock_exclusive_on_table(txn, catalog_fd);
        return;
    }
    lock_manager->lock_shared_on_table(txn, catalog_fd);
    const auto table_fd = [](const std::string& name) {
        sm_manager->db_.get_table(name);
        return sm_manager->fhs_.at(name)->fd();
    };
    if (const auto* query = dynamic_cast<const ast::SelectStmt*>(&statement)) {
        for (const auto& table : query->tabs) {
            lock_manager->lock_shared_on_table(txn, table_fd(table));
        }
    } else if (const auto* insert = dynamic_cast<const ast::InsertStmt*>(&statement)) {
        lock_manager->lock_IX_on_table(txn, table_fd(insert->tab_name));
    } else if (const auto* update = dynamic_cast<const ast::UpdateStmt*>(&statement)) {
        lock_manager->lock_IX_on_table(txn, table_fd(update->tab_name));
    } else if (const auto* remove = dynamic_cast<const ast::DeleteStmt*>(&statement)) {
        lock_manager->lock_IX_on_table(txn, table_fd(remove->tab_name));
    }
}

namespace {
enum class ClientCommand { Sql, Exit, Crash };

ClientCommand client_command(std::string_view request) {
    constexpr std::string_view space = " \t\r\n\f\v";
    const auto start = request.find_first_not_of(space);
    if (start == std::string_view::npos) {
        return ClientCommand::Sql;
    }
    request.remove_prefix(start);
    request.remove_suffix(request.size() - request.find_last_not_of(space) - 1);
    if (request.back() == ';') {
        request.remove_suffix(1);
        const auto last = request.find_last_not_of(space);
        request = request.substr(0, last == std::string_view::npos ? 0 : last + 1);
    }
    // 控制命令使用 SQL 的大小写习惯，也接受测试脚本附加的分号和换行。
    if (request.size() == 5 && ::strncasecmp(request.data(), "crash", request.size()) == 0) {
        return ClientCommand::Crash;
    }
    if (request.size() == 4 && ::strncasecmp(request.data(), "exit", request.size()) == 0) {
        return ClientCommand::Exit;
    }
    return ClientCommand::Sql;
}
}

// 这个处理函数服务一个客户端连接，并在整个连接期间保留当前事务 ID。
void *client_handler(void *sock_fd) {
    // 每个客户端独立持有连接参数，避免引用监听循环里的局部变量。
    const std::unique_ptr<int> client_fd(static_cast<int*>(sock_fd));
    const int fd = *client_fd;

    int i_recvBytes;
    // 接收客户端发送的请求
    char data_recv[BUFFER_LENGTH + 1];
    // 需要返回给客户端的结果
    char data_send[BUFFER_LENGTH];
    // 需要返回给客户端的结果的长度
    int offset = 0;
    // 记录客户端当前正在执行的事务ID
    txn_id_t txn_id = INVALID_TXN_ID;

    std::string output = "establish client connection, sockfd: " + std::to_string(fd) + "\n";
    std::cout << output;

    while (true) {
        memset(data_recv, 0, sizeof(data_recv));

        i_recvBytes = read(fd, data_recv, BUFFER_LENGTH);

        if (i_recvBytes == 0) {
            std::cout << "Maybe the client has closed" << std::endl;
            break;
        }
        if (i_recvBytes == -1) {
            std::cout << "Client read error!" << std::endl;
            break;
        }
        
        const auto command = client_command(data_recv);
        if (command == ClientCommand::Exit) {
            std::cout << "Client exit." << std::endl;
            break;
        }
        if (command == ClientCommand::Crash) {
            // 模拟进程崩溃，输出标准提示后立即退出，保留未提交事务供下次启动恢复。
            constexpr char message[] = "Server crash\n";
            if (::write(STDOUT_FILENO, message, sizeof(message) - 1) < 0) {
            }
            _exit(1);
        }

        memset(data_send, '\0', BUFFER_LENGTH);
        offset = 0;

        // 开启事务，初始化系统所需的上下文信息（包括事务对象指针、锁管理器指针、日志管理器指针、存放结果的buffer、记录结果长度的变量）
        Context request_context(lock_manager.get(), log_manager.get(), nullptr, data_send, &offset);
        Context* context = &request_context;
        SetTransaction(&txn_id, context);

        // 用于判断是否已经调用了yy_delete_buffer来删除buf
        bool finish_analyze = false;
        // 词法分析和语法树使用共享状态，持锁解析和语义分析后再放手执行查询。
        pthread_mutex_lock(buffer_mutex);
        // 得到的 buf 是一个指向 Flex 输入缓冲区管理结构体的指针
        YY_BUFFER_STATE buf = yy_scan_string(data_recv);

        // 0-解析成功 1-语法错误 2-内存耗尽
        const int parse_status = yyparse();
        if (parse_status == 0) {
            if (ast::parse_tree != nullptr) {
                try {
                    lock_statement(*ast::parse_tree, context);
                    // analyze and rewrite
                    std::shared_ptr<Query> query = analyze->do_analyze(ast::parse_tree);
                    yy_delete_buffer(buf);
                    finish_analyze = true;
                    pthread_mutex_unlock(buffer_mutex);
                    // 优化器
                    // Query 已经绑定了表、列和条件。这里选择扫描、连接、投影等计划节点。
                    std::shared_ptr<Plan> plan = optimizer->plan_query(query, context);
                    // portal
                    std::shared_ptr<PortalStmt> portalStmt = portal->start(plan, context);
                    // Portal 执行刚构造的计划，并通过 Context 填充本次请求的响应缓冲区。
                    portal->run(portalStmt, ql_manager.get(), &txn_id, context);
                    portal->drop();
                } catch (TransactionAbortException &e) {
                    // 事务需要回滚，需要把abort信息返回给客户端并写入output.txt文件中
                    std::string str = "abort\n";
                    memcpy(data_send, str.c_str(), str.length());
                    data_send[str.length()] = '\0';
                    offset = str.length();

                    // 回滚事务
                    txn_manager->abort(context->txn_, log_manager.get());
                    std::cout << e.GetInfo() << std::endl;

                    std::fstream outfile;
                    outfile.open("output.txt", std::ios::out | std::ios::app);
                    outfile << str;
                    outfile.close();
                } catch (RMDBError &e) {
                    // 遇到异常，需要打印failure到output.txt文件中，并发异常信息返回给客户端
                    std::cerr << e.what() << std::endl;

                    memcpy(data_send, e.what(), e.get_msg_len());
                    data_send[e.get_msg_len()] = '\n';
                    data_send[e.get_msg_len() + 1] = '\0';
                    offset = e.get_msg_len() + 1;

                    // 将报错信息写入output.txt
                    std::fstream outfile;
                    outfile.open("output.txt",std::ios::out | std::ios::app);
                    outfile << "failure\n";
                    outfile.close();
                }
            }
        }
        if (parse_status != 0) {
            constexpr char failure[] = "failure\n";
            std::memcpy(data_send, failure, sizeof(failure));
            offset = sizeof(failure) - 1;
            std::ofstream("output.txt", std::ios::app) << failure;
        }
        if(finish_analyze == false) {
            yy_delete_buffer(buf);
            pthread_mutex_unlock(buffer_mutex);
        }
        // future TODO: 格式化 sql_handler.result, 传给客户端
        // send result with fixed format, use protobuf in the future
        // 先完成隐式事务并释放锁，再通知客户端语句已执行。
        if (!context->txn_->get_txn_mode()) {
            txn_manager->commit(context->txn_, context->log_mgr_);
        }
        if (send(fd, data_send, offset + 1, MSG_NOSIGNAL) == -1) {
            break;
        }
    }

    // Clear
    // 连接中断不能把未结束的事务留给其他客户端。
    auto* active = txn_manager->get_transaction(txn_id);
    if (active != nullptr && active->get_state() != TransactionState::COMMITTED &&
        active->get_state() != TransactionState::ABORTED) {
        txn_manager->abort(active, log_manager.get());
    }
    txn_manager->retire(txn_id);
    std::cout << "Terminating current client_connection..." << std::endl;
    close_client(fd);
    return nullptr;
}

// 建立监听套接字，接收客户端连接并启动线程处理请求。
void start_server() {
    // init mutex
    buffer_mutex = (pthread_mutex_t *)malloc(sizeof(pthread_mutex_t));
    pthread_mutex_init(buffer_mutex, nullptr);

    int sockfd_server;
    int fd_temp;
    struct sockaddr_in s_addr_in {};

    // 初始化连接
    sockfd_server = socket(AF_INET, SOCK_STREAM, 0);  // ipv4,TCP
    assert(sockfd_server != -1);
    int val = 1;
    setsockopt(sockfd_server, SOL_SOCKET, SO_REUSEADDR, &val, sizeof(val));

    // before bind(), set the attr of structure sockaddr.
    memset(&s_addr_in, 0, sizeof(s_addr_in));
    s_addr_in.sin_family = AF_INET;
    s_addr_in.sin_addr.s_addr = htonl(INADDR_ANY);
    s_addr_in.sin_port = htons(SOCK_PORT);
    fd_temp = bind(sockfd_server, (struct sockaddr *)(&s_addr_in), sizeof(s_addr_in));
    if (fd_temp == -1) {
        std::cout << "Bind error!" << std::endl;
        exit(1);
    }

    fd_temp = listen(sockfd_server, MAX_CONN_LIMIT);
    if (fd_temp == -1) {
        std::cout << "Listen error!" << std::endl;
        exit(1);
    }

    listening_socket = sockfd_server;
    while (!should_exit) {
        std::cout << "Waiting for new connection..." << std::endl;
        pthread_t thread_id;
        struct sockaddr_in s_addr_client {};
        socklen_t client_length = sizeof(s_addr_client);

        int sockfd = accept(sockfd_server, reinterpret_cast<struct sockaddr*>(&s_addr_client), &client_length);
        if (sockfd == -1) {
            if (!should_exit && errno != EINTR) {
                std::cerr << "Accept error: " << std::strerror(errno) << std::endl;
            }
            continue;
        }
        
        auto* client_fd = new (std::nothrow) int(sockfd);
        if (client_fd == nullptr) {
            close(sockfd);
            continue;
        }
        {
            std::lock_guard<std::mutex> lock(clients_mutex);
            clients.insert(sockfd);
        }
        const int status = pthread_create(&thread_id, nullptr, &client_handler, client_fd);
        if (status != 0) {
            delete client_fd;
            close_client(sockfd);
            // 资源不足时拒绝这一条连接，监听循环继续服务后续客户端。
            std::cerr << "Cannot create client thread: " << std::strerror(status) << std::endl;
            continue;
        }
        // 客户端经常重连。分离线程，让退出的线程及时释放栈和线程资源。
        pthread_detach(thread_id);

    }

    listening_socket = -1;
    close(sockfd_server);
    {
        std::unique_lock<std::mutex> lock(clients_mutex);
        for (const int fd : clients) {
            shutdown(fd, SHUT_RDWR);
        }
        clients_finished.wait(lock, [] { return clients.empty(); });
    }
    sm_manager->close_db();
    std::cout << " DB has been closed.\n";
    std::cout << "Server shuts down." << std::endl;
}

// 根据命令行指定的名称创建或打开数据库，运行恢复流程后启动服务。
int main(int argc, char **argv) {
    if (argc != 2) {
        // 需要指定数据库名称
        std::cerr << "Usage: " << argv[0] << " <database>" << std::endl;
        exit(1);
    }

    // 终端按下 Ctrl+C 时发出的中断信号
    signal(SIGINT, sigint_handler);
    try {
        std::cout << "\n"
                     "  _____  __  __ _____  ____  \n"
                     " |  __ \\|  \\/  |  __ \\|  _ \\ \n"
                     " | |__) | \\  / | |  | | |_) |\n"
                     " |  _  /| |\\/| | |  | |  _ < \n"
                     " | | \\ \\| |  | | |__| | |_) |\n"
                     " |_|  \\_\\_|  |_|_____/|____/ \n"
                     "\n"
                     "Welcome to RMDB!\n"
                     "Type 'help;' for help.\n"
                     "\n";
        // Database name is passed by args
        std::string db_name = argv[1];
        // 如果不存在，先调用 create_db(db_name) 初始化新建一个数据库
        if (!sm_manager->is_dir(db_name)) {
            // Database not found, create a new one
            sm_manager->create_db(db_name);
        }
        // 先打开数据库并加载元数据与文件句柄，再执行逻辑 WAL 恢复与索引重建。
        sm_manager->open_db(db_name);
        txn_manager->set_recovered_next_id(recovery->recover());
        buffer_pool_manager->set_before_write_dirty([]() {
            log_manager->flush_log_to_disk();
        });
        
        // 开启服务端，开始接受客户端连接
        start_server();
    } catch (RMDBError &e) {
        std::cerr << e.what() << std::endl;
        exit(1);
    }
    return 0;
}
