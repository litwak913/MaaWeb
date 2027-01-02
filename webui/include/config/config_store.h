#pragma once

#include "main/options.h"
#include "schedule/records.h"

#include <cstddef>
#include <filesystem>
#include <memory>
#include <optional>
#include <string>
#include <string_view>
#include <vector>

#include <nlohmann/json.hpp>

namespace maaweb::webui::config {

// 配置 schema 版本（version 不识别即拒绝启动，不做静默猜测）
inline constexpr int kSchemaVersion = 1;

// ---- 三层优先级：显式 CLI > 配置文件 > 内置默认 ----
// 独立纯函数，doctest 全组合覆盖；daemon 装配各调用一次。

// 文档原始字段读取（缺失/无效 → nullopt / 空串；daemon 另用于启动日志的来源标注）
std::optional<ListenSpec> doc_listen(const nlohmann::json& doc);
std::string doc_token(const nlohmann::json& doc);

// ---- 全局游戏设置（单一客户端类型事实来源）----
// 合法取值对齐 MaaWpfGui ClientTypeExtension.ToCustomString（core 实例选项/任务参数同款字符串）。
inline constexpr std::string_view kDefaultClientType = "Official";
bool is_valid_client_type(std::string_view value);
// 单一读取口：game.client_type 优先；缺失/非法时兼容读取旧 connection.client_type；
// 均不可用时回落 kDefaultClientType（不做自动写盘迁移）。
std::string doc_client_type(const nlohmann::json& doc);

// connection.config 是否为 PC 连接模式（去首尾空白后精确等于 "PC"）。
bool doc_is_pc_connection(const nlohmann::json& doc);

// third_party 可缺省，旧文档读取时不补写。
std::string doc_third_party_penguin_id(const nlohmann::json& doc);
bool doc_third_party_bool(const nlohmann::json& doc, std::string_view key, bool fallback);

// 按优先级合并配置；load_and_init 已为缺少 token 的文档补齐该字段。
ListenSpec resolve_listen(const std::optional<ListenSpec>& cli, const nlohmann::json& doc);
std::string resolve_token(const std::string& cli, const nlohmann::json& doc);

// ---- PUT 后的重启提示 ----
// daemon 启动时生效的值及其来源，保存配置不会改变这份快照。
struct RestartBaseline {
    ListenSpec listen;
    std::string token;
    bool listen_from_cli = false;
    bool token_from_cli = false;
};

struct RestartHint {
    // 保存后仍有未被 CLI 覆盖的 listen/token 与启动值不同。
    bool restart_required = false;
    // 仅提示本次保存改动且被 CLI 覆盖的字段（空 = 无）。
    std::string warning;
};
// after 为通过 PUT 校验并成功保存的文档。与启动快照 running 比较决定是否提示重启，
// 仅在判断本次是否改动 CLI 覆盖的字段时与 before 比较。
RestartHint restart_hint(const RestartBaseline& running,
    const nlohmann::json& before, const nlohmann::json& after);

// ---- 启动装载结果（!ok = 拒启，结构化原因走 stderr/日志）----
struct InitResult {
    bool ok = false;
    std::string error;
};

// ---- 只读配置探测（壳探测用）----
// 与 load_and_init 同款解析/版本/备份采纳判定，不校验 listen，不写盘、不生成 token：
// 缺失 ok=true + exists=false；主文件损坏时采纳有效 .bak；双坏/版本不支持 ok=false。
struct ReadonlyConfig {
    bool ok = false;
    bool exists = false;
    nlohmann::json doc;
    std::string error;
};

ReadonlyConfig read_config_readonly(const std::filesystem::path& file_path);

// ---- PUT /api/config 结果（整份替换）----
// 客户端收到 code/params，error 详情仅用于日志与测试。
struct ApplyResult {
    bool ok = false;
    int status = 400; // 失败时的 HTTP 状态：400 校验 / 500 写盘
    std::string code; // 稳定机器码（config_* / invalid_task_queue / config_write_failed）
    nlohmann::json params = nlohmann::json::object(); // 空对象 = 响应省略 params
    std::string error; // 人读详情（写入日志，不直接返回给客户端）
    nlohmann::json saved; // PUT 成功时返回锁内合并记录后的配置或队列
};

// 仅校验整份 PUT 的基础字段。tasks::ConfigUpdate 继续校验队列与基建方案。
// 启动装载与壳只读探测不走此路径。
ApplyResult validate_config_fields(const nlohmann::json& body);

// config/maaweb.json 读写。持有完整 JSON 文档——未知字段
// 原样保留透传（向前兼容，避免旧版本写坏新版本配置）。
class ConfigStore {
public:
    // file_path：maaweb.json 完整路径（daemon 传 exe 同目录默认或 --config 覆盖）
    explicit ConfigStore(std::filesystem::path file_path);
    ~ConfigStore();

    ConfigStore(const ConfigStore&) = delete;
    ConfigStore& operator=(const ConfigStore&) = delete;

    // 启动装载（进程生命周期调一次）：
    //  文件不存在 → 生成 token + 写完整骨架
    //  存在 → 解析 + version/listen 类型校验：version 不识别或 listen 显式非 object → 拒启
    //        （不碰 .bak——静默猜测比拒绝更危险）；解析失败 → .bak 采纳回写，
    //        .bak 缺失/同坏/listen 非法 → 拒启
    //  listen 缺失/null → 补默认 host/port；listen.token 缺失/为空 → 生成补写
    //  （写盘失败时记录错误，继续使用内存中的 token）
    // 约束：成功返回后文档 token 恒非空。
    InitResult load_and_init();

    // GET /api/config：配置原文，含明文 token
    nlohmann::json document() const;

    // 配置及同一时刻的记录标识。后者只随内部启动决策传递，不进入 JSON。
    struct StartSnapshot {
        nlohmann::json doc;
        std::vector<schedule::RecordIds> record_ids;
    };
    StartSnapshot snapshot_for_start() const;

    // 整份 PUT 比对用的旧 listen、game 和 connection。仅在需要比对队列时复制 task_queue。
    nlohmann::json snapshot_for_update(bool include_queue) const;

    // 事件消费线程只读已提交的客户端快照，不等待配置落盘。
    bool is_txwy() const;

    // 仅允许 penguin_id / yituliu_id；缺失或为空才写，成功落盘返回 true。
    bool update_third_party_id_if_empty(std::string_view key, std::string value);

    // 异步写回必须携带启动时的标识，跟随移位的条目，剔除目标已变的商店。
    // 同步按当前下标写入时可省略标识。任务类型、客户端或记录非法时整批拒绝。
    bool apply_task_records(std::size_t index, nlohmann::json patch,
        std::optional<schedule::RecordIds> expected = std::nullopt);

    // PUT /api/tasks：只替换 task_queue 槽位，保留文档其余字段与未知字段；
    // .bak 滚动 + tmp/rename 原子写，成功才更新内存。
    ApplyResult apply_task_queue(nlohmann::json queue, const nlohmann::json* source_indices = nullptr);

private:
    // 整份替换仅向完整校验的实现开放，写盘失败时 GET 仍返回旧配置。
    friend struct ConfigCommit;
    ApplyResult replace_document(nlohmann::json validated, bool importing);

    struct Impl;
    std::unique_ptr<Impl> impl_;
};

} // namespace maaweb::webui::config
