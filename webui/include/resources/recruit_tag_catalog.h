#pragma once

#include "main/export.h"

#include <array>
#include <filesystem>
#include <functional>
#include <memory>
#include <string>
#include <string_view>

#include <nlohmann/json.hpp>

namespace maaweb::webui::resources {

// 3 星倾向候选（对齐 MaaWpfGui RecruitTaskUserControlModel._autoRecruitTagList，顺序固定）。
// 元素为中文 canonical TagId（即 tags[].id），不是客户端本地化 client_name。
inline constexpr std::array<std::string_view, 16> kPreferCandidateTagIds = {
    "近战位",
    "远程位",
    "先锋干员",
    "近卫干员",
    "狙击干员",
    "重装干员",
    "医疗干员",
    "辅助干员",
    "术师干员",
    "治疗",
    "费用回复",
    "输出",
    "生存",
    "群攻",
    "防护",
    "减速",
};

// 客户端词条文件相对 resource_dir（<core>/resource）的路径：
// Official/Bilibili -> recruitment.json；其余 -> global/<client_type>/resource/recruitment.json。
MAAWEB_UI_API std::filesystem::path recruit_client_tags_relative_path(
    std::string_view client_type);

// 纯构建函数（供 RecruitTagCatalog 与 doctest 使用；不抛异常）：
// 按 MaaWpfGui DataHelper.InitRecruitTag 规则读取客户端 recruitment.json 的 tags 对象。
//   - tags[]：{ id（中文 canonical TagId，preserve_tags 存值）, client_name（客户端词条值，
//     first_tags 存值）, labels（zh-cn/zh-tw/en-us/ja-jp/ko-kr 五种界面语言显示名，缺失回退 client_name） }；
//   - 客户端文件缺失/损坏/无有效词条时返回 available=false, source="none", tags=[]，
//     不抛错也不返回 5xx；显示标签文件单独缺失只按词条回退 client_name。
MAAWEB_UI_API nlohmann::json build_recruit_tags_snapshot(
    const std::filesystem::path& resource_dir, std::string_view client_type);

// 只读公招 Tag 词典（带文件指纹缓存与 client_type 分桶缓存；线程安全）。
// provider 应返回配置层认可的客户端类型；未提供时返回降级空词典。
// resource_dir 为空或不存在时仍可构造，snapshot() 恒返回降级空词典；文件变化后下次调用自动重算。
class MAAWEB_UI_API RecruitTagCatalog {
public:
    RecruitTagCatalog(std::filesystem::path resource_dir,
        std::function<std::string()> client_type_provider);
    ~RecruitTagCatalog();

    RecruitTagCatalog(const RecruitTagCatalog&) = delete;
    RecruitTagCatalog& operator=(const RecruitTagCatalog&) = delete;

    nlohmann::json snapshot();

private:
    struct Impl;
    std::unique_ptr<Impl> impl_;
};

} // namespace maaweb::webui::resources
