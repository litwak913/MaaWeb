#pragma once

#include <nlohmann/json.hpp>

#include <cstddef>
#include <filesystem>
#include <optional>
#include <string>
#include <string_view>
#include <vector>

namespace maaweb::webui::resources {

// 单份基建方案文件与导入请求的上限（内置与导入共用同一套校验）。
inline constexpr std::size_t kInfrastPlanMaxBytes = std::size_t { 1024 } * 1024;
inline constexpr int kInfrastPlanMaxDepth = 64;
inline constexpr std::size_t kInfrastPlanMaxPlans = 64;
inline constexpr std::size_t kInfrastPlanMaxPeriods = 48;
inline constexpr std::size_t kInfrastPlanMaxTitleBytes = 256;
inline constexpr std::size_t kInfrastPlanMaxTextBytes = 4096;

struct InfrastPlanPeriod {
    std::string start; // 归一为 HH:mm
    std::string end; // 归一为 HH:mm
};

struct InfrastPlanEntry {
    std::size_t index = 0; // 恒为 plans 数组下标（对齐 WPF plan.Index = i）
    std::optional<std::string> name;
    std::optional<std::string> description;
    std::optional<std::string> description_post;
    std::vector<InfrastPlanPeriod> period;
};

// 已通过校验的方案文档：document 保留全部未知字段，供详情回显与落盘。
struct InfrastPlanDocument {
    nlohmann::json document;
    std::optional<std::string> title;
    std::optional<std::string> description;
    std::vector<InfrastPlanEntry> plans;
};

struct InfrastPlanError {
    std::string code; // infrast_plan_too_large / invalid_infrast_plan / infrast_plan_not_found
    std::string field; // JSON Pointer（根为 ""）
    std::string reason; // invalid_json / expected_object / too_deep / invalid_field
};

// 纯解析与校验：根必须是对象，plans 为非空数组，period 为 [[start,end], …]。
// 未知字段原样保留；失败时 error.code 为稳定错误码。
std::optional<InfrastPlanDocument> parse_infrast_plan(std::string_view bytes, InfrastPlanError& error);

// 单段 .json 文件名（与 Copilot 上传同名规则）：无路径分隔符、无控制字符、不以点开头。
bool valid_infrast_plan_filename(std::string_view name);

// 接受 H:mm / HH:mm（00–23 时、00–59 分），成功时写入两位小时的归一值。
bool valid_hhmm(std::string_view text, std::string& normalized);

// 逻辑 ID：builtin/<单段 .json> 或 imported/<32 位小写十六进制>.json。
struct InfrastPlanId {
    std::string source; // builtin | imported
    std::string filename;

    std::string id() const { return source + "/" + filename; }
};

std::optional<InfrastPlanId> parse_infrast_plan_id(std::string_view id);

struct InfrastPlanResolution {
    std::string id;
    std::string path; // UTF-8 绝对路径，仅供 daemon 下发 core
    std::size_t plan_count = 0;
    std::vector<InfrastPlanEntry> plans; // 同一次校验得到的名称与归一化时段，保持文件顺序
};

struct InfrastPlanResolve {
    InfrastPlanResolution target;
    // infrast_plan_not_found / infrast_plan_out_of_scope / invalid_infrast_plan
    std::string error;

    bool ok() const { return error.empty(); }
};

struct InfrastPlanImport {
    nlohmann::json summary; // 成功时为列表项摘要
    std::string error; // invalid_infrast_filename / infrast_plan_too_large /
                       // invalid_infrast_plan / infrast_plan_write_failed
    std::string field;
    std::string reason;

    bool ok() const { return error.empty(); }
};

// 内置方案目录（<resource_dir>/custom_infrast）与导入目录（<data_dir>/infrast）的受控访问。
// 每次请求读盘、不缓存、不持锁；读取不触碰 core 与网络。
class InfrastPlanStore {
public:
    InfrastPlanStore(std::filesystem::path resource_dir, std::filesystem::path data_dir);

    // GET /api/resources/infrast-plans：内置按文件名升序在前，导入按 id 升序在后。
    nlohmann::json snapshot() const;

    // GET /api/resources/infrast-plans/{id}：未知 ID、文件缺失或校验失败返回 nullopt。
    std::optional<nlohmann::json> detail(std::string_view id) const;

    // POST /api/resources/infrast-plans：filename 只做展示与扩展名校验，路径由 daemon 分配。
    InfrastPlanImport import_plan(std::string_view filename, std::string_view content) const;

    // 任务参数联动：接受逻辑 ID 或受控目录内的旧绝对路径，返回绝对路径与计划快照。
    InfrastPlanResolve resolve(std::string_view filename_or_id) const;

private:
    std::filesystem::path dir_for(std::string_view source) const;
    bool usable(std::string_view source) const;
    std::optional<InfrastPlanDocument> load(std::string_view source, std::string_view filename,
        InfrastPlanError& error) const;
    std::optional<InfrastPlanId> legacy_id(std::string_view value) const;
    // 导入时保留的原始上传名仅用于展示，按导入文件独立旁存，避免并发写共享索引。
    std::string display_filename(std::string_view source, std::string_view filename) const;
    void write_display_filename(std::string_view physical, std::string_view original) const;

    std::filesystem::path builtin_dir_;
    std::filesystem::path imported_dir_;
};

} // namespace maaweb::webui::resources
