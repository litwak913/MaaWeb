#pragma once

#include "main/options.h"

#include <filesystem>
#include <memory>
#include <optional>
#include <string>
#include <string_view>

#include <nlohmann/json.hpp>

namespace maaweb::webui::config {

// 配置 schema 版本（001 迁移策略：version 不识别即拒绝启动，不做静默猜测）
inline constexpr int kSchemaVersion = 1;

// ---- 三层优先级（Q2 裁决）：显式 CLI > 配置文件 > 内置默认 ----
// 独立纯函数，doctest 全组合覆盖；daemon 装配各调用一次。

// 文档原始字段读取（缺失/无效 → nullopt / 空串；daemon 另用于启动日志的来源标注）
std::optional<ListenSpec> doc_listen(const nlohmann::json& doc);
std::string doc_token(const nlohmann::json& doc);

// ---- 全局游戏设置（013 S1：单一客户端类型事实来源）----
// 合法取值对齐 MaaWpfGui ClientTypeExtension.ToCustomString（core 实例选项/任务参数同款字符串）。
inline constexpr std::string_view kDefaultClientType = "Official";
bool is_valid_client_type(std::string_view value);
// 单一读取口：game.client_type 优先；缺失/非法时兼容读取旧 connection.client_type；
// 均不可用时回落 kDefaultClientType（不做自动写盘迁移）。
std::string doc_client_type(const nlohmann::json& doc);

// 有效值合并（001 "三层优先级" 的实现点；Q3：token 首启生成，配置层落缺后永非空）
ListenSpec resolve_listen(const std::optional<ListenSpec>& cli, const nlohmann::json& doc);
std::string resolve_token(const std::string& cli, const nlohmann::json& doc);

// ---- PUT 后的重启提示（Q15 两档语义）----
struct RestartHint {
    // 有效 listen/token 与运行值不同 → 需重启才生效（Q4a：PUT 不热应用）
    bool restart_required = false;
    // CLI 覆盖使配置修改不生效时的提示（空 = 无）
    std::string warning;
};
RestartHint restart_hint(const std::optional<ListenSpec>& cli_listen, const std::string& cli_token,
    const nlohmann::json& before, const nlohmann::json& after);

// ---- 启动装载结果（!ok = 拒启，结构化原因走 stderr/日志）----
struct InitResult {
    bool ok = false;
    std::string error;
};

// ---- 只读配置探测（M4 壳探测用）----
// 与 load_and_init 同款解析/版本/备份采纳判定，但绝不写盘、不生成 token：
// 缺失 ok=true + exists=false；主文件损坏时采纳有效 .bak；双坏/版本不支持 ok=false。
struct ReadonlyConfig {
    bool ok = false;
    bool exists = false;
    nlohmann::json doc;
    std::string error;
};

ReadonlyConfig read_config_readonly(const std::filesystem::path& file_path);

// ---- PUT /api/config 结果（Q4a 整份替换；成功后文档即传入 body 本身）----
// M3 错误体 code 化：code/params 是 wire 契约，error 仅供日志与测试人读详情。
struct ApplyResult {
    bool ok = false;
    int status = 400; // 失败时的 HTTP 状态：400 校验 / 500 写盘（Q13b）
    std::string code; // 稳定机器码（config_* / invalid_task_queue / config_write_failed）
    nlohmann::json params = nlohmann::json::object(); // 空对象 = 响应省略 params
    std::string error; // 人读详情（写入日志，不直接返回给客户端）
};

// PUT /api/config 完整纯校验（object/version/listen/token/game/task_queue），无副作用。
// HTTP 在断连/热更新前调用，ConfigStore::apply 落盘前复用同一校验顺序。
// 只校验不规范化：task_queue 规范化由 tasks::validate_task_queue 另行产出。
ApplyResult validate_config(const nlohmann::json& body);

// config/maaweb.json 读写（001 配置 schema）。持有完整 JSON 文档——未知字段
// 原样保留透传（Q7：向前兼容，避免旧版本写坏新版本配置）。
class ConfigStore {
public:
    // file_path：maaweb.json 完整路径（daemon 传 exe 同目录默认或 --config 覆盖，Q2c）
    explicit ConfigStore(std::filesystem::path file_path);
    ~ConfigStore();

    ConfigStore(const ConfigStore&) = delete;
    ConfigStore& operator=(const ConfigStore&) = delete;

    // 启动装载（进程生命周期调一次）：
    //  文件不存在 → 生成 token + 写完整骨架（Q14a；Q3 无条件生成）
    //  存在 → 解析 + version/listen 类型校验：version 不识别或 listen 显式非 object → 拒启
    //        （不碰 .bak——静默猜测比拒绝更危险）；解析失败 → .bak 采纳回写，
    //        .bak 缺失/同坏/listen 非法 → 拒启（Q5a）
    //  listen 缺失/null → 补默认 host/port；listen.token 缺失/为空 → 生成补写
    //  （写盘失败按 Q13a：error 日志、token 留内存继续）
    // 约束：成功返回后文档 token 恒非空（Q3）。
    InitResult load_and_init();

    // GET /api/config：文档原文（Q12 明文含 token，已过鉴权者本就持有）
    nlohmann::json document() const;

    // PUT /api/config：严格 schema 校验 → .bak 滚动（Q6）→ tmp+rename 原子写 →
    // 成功才更新内存（Q13b：GET 与磁盘一致，无"内存一套、重启另一套"漂移）。
    // listen.token 允许置空——下次启动会被 Q3 重新生成，不构成永久清空。
    // POSIX 侧文件权限 0600（含 token 的秘密文件）。
    ApplyResult apply(const nlohmann::json& body);

    // PUT /api/tasks（M3）：只替换 task_queue 槽位，保留文档其余字段与未知字段；
    // 与 apply 同款 .bak 滚动 + tmp/rename 原子写，成功才更新内存。
    ApplyResult apply_task_queue(const nlohmann::json& queue);

private:
    struct Impl;
    std::unique_ptr<Impl> impl_;
};

} // namespace maaweb::webui::config
