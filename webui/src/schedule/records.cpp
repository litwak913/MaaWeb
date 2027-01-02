#include "schedule/records.h"

#include "schedule/game_calendar.h"

#include <algorithm>
#include <chrono>
#include <limits>
#include <stdexcept>
#include <utility>
#include <vector>

namespace maaweb::webui::schedule {
using Json = nlohmann::json;

namespace {

    struct PeriodKey {
        const char* field;
        decltype(&yj_date_key) key;
    };

    PeriodKey period_key(RecordPeriod period)
    {
        switch (period) {
        case RecordPeriod::Day:
            return { "yj_day", yj_date_key };
        case RecordPeriod::Month:
            return { "yj_month", yj_month_key };
        case RecordPeriod::IsoWeek:
            return { "iso_week", yj_week_key };
        }
        throw std::invalid_argument("未知的执行记录周期");
    }

    // 只有合法的定宽键才能按字典序比较，避免损坏的未来日期一直阻止执行。
    bool valid_key(std::string_view key, RecordPeriod period)
    {
        using namespace std::chrono;
        const auto number = [](std::string_view digits) {
            int value = 0;
            for (const char c : digits) {
                if (c < '0' || c > '9')
                    return 0;
                value = value * 10 + c - '0';
            }
            return value;
        };
        if (key.size() < 7 || key[4] != '-')
            return false;
        const year y { number(key.substr(0, 4)) };
        if (y == year { 0 })
            return false;
        if (period == RecordPeriod::IsoWeek) {
            if (key.size() != 8 || key[5] != 'W')
                return false;
            const int week = number(key.substr(6));
            const weekday jan1 { sys_days { y / January / 1 } };
            const bool long_year = jan1 == Thursday || (jan1 == Wednesday && y.is_leap());
            return week >= 1 && week <= (long_year ? 53 : 52);
        }
        const auto ym = y / number(key.substr(5, 2));
        if (period == RecordPeriod::Month)
            return key.size() == 7 && ym.ok();
        return key.size() == 10 && key[7] == '-' && (ym / number(key.substr(8))).ok();
    }

    bool valid_record(const Json& record, RecordPeriod period, std::string_view client)
    {
        const auto timestamp = record.find("at_ms");
        const auto key = record.find(period_key(period).field);
        return !client.empty() && record.size() == 3 && record.contains("client_type") && record.at("client_type") == client
            && timestamp != record.end() && timestamp->is_number_integer() && *timestamp >= 0
            && timestamp->get<std::uint64_t>() <= std::numeric_limits<std::int64_t>::max()
            && key != record.end() && key->is_string()
            && valid_key(key->get_ref<const std::string&>(), period);
    }

    std::string_view section(const Json& entry)
    {
        const auto type = entry.find("type");
        if (type != entry.end()) {
            if (*type == "Mall")
                return "mall";
            if (*type == "Award")
                return "award";
        }
        return { };
    }

    const Json& preferences(const Json& entry, std::string_view name)
    {
        static const auto empty = Json::object();
        const auto gui = entry.find("gui");
        if (gui == entry.end() || !gui->contains(name))
            return empty;
        const auto& prefs = gui->at(name);
        return prefs.is_object() ? prefs : empty;
    }

    void clear_records(Json& entry, std::string_view name)
    {
        const auto gui = entry.find("gui");
        if (gui == entry.end() || !gui->contains(name))
            return;
        const auto prefs = gui->find(name);
        if (!prefs->is_object() || !prefs->erase("records"))
            return;
        if (prefs->empty())
            gui->erase(prefs);
        if (gui->empty())
            entry.erase(gui);
    }

    // 对齐 WPF 修改购买目标时清除对应商店的完成记录。总开关不影响目标，子项缺省为开启。
    void clear_changed_targets(Json& records, RecordIds& ids, const Json& before, const Json& after)
    {
        const auto changed = [&](const char* key) {
            const auto enabled = [key](const Json& prefs) {
                return !prefs.contains(key) || prefs.at(key) == true;
            };
            return enabled(before) != enabled(after);
        };
        if (std::ranges::any_of(kGreenTicketTargets, changed)) {
            records.erase("green");
            ++ids.green;
        }
        if (std::ranges::any_of(kYellowTicketTargets, changed)) {
            records.erase("yellow");
            ++ids.yellow;
        }
    }

} // namespace

Json make_record(RecordPeriod period, std::int64_t at_ms, std::string_view client_type)
{
    const auto [field, key] = period_key(period);
    return { { "client_type", client_type }, { field, key(at_ms, client_type) }, { "at_ms", at_ms } };
}

bool record_due(const Json& record, RecordPeriod period, std::int64_t now_ms, std::string_view client_type)
{
    if (!valid_record(record, period, client_type))
        return true;
    const auto [field, key] = period_key(period);
    return record.at(field).get_ref<const std::string&>() < key(now_ms, client_type);
}

const Json& task_records(const Json& entry)
{
    static const auto empty = Json::object();
    const auto name = section(entry);
    if (name.empty())
        return empty;
    const auto& prefs = preferences(entry, name);
    const auto it = prefs.find("records");
    return it != prefs.end() && it->is_object() ? *it : empty;
}

bool patch_task_records(Json& entry, const Json& patch, std::string_view client_type)
{
    const auto name = section(entry);
    if (name.empty() || !patch.is_object() || patch.empty())
        return false;
    if (const auto gui = entry.find("gui"); gui != entry.end()
        && (!gui->is_object() || (gui->contains(name) && !gui->at(name).is_object())))
        return false;
    const bool mall = name == "mall";
    for (const auto& [key, record] : patch.items()) {
        const bool known = mall ? key == "credit_fight" || key == "visit_friends"
                                : key == "green" || key == "yellow" || key == "red";
        if (!known || !valid_record(record, mall ? RecordPeriod::Day : RecordPeriod::Month, client_type))
            return false;
    }
    auto records = task_records(entry);
    records.update(patch);
    entry["gui"][name]["records"] = std::move(records);
    return true;
}

void clear_task_records(Json& queue)
{
    for (auto& entry : queue) {
        const auto name = section(entry);
        if (!name.empty())
            clear_records(entry, name);
    }
}

bool merge_task_records(Json& queue, const Json& stored, std::vector<RecordIds>& ids, const Json* source_indices)
{
    if (source_indices && (!source_indices->is_array() || source_indices->size() != queue.size()))
        return false;
    std::vector<bool> used(source_indices ? stored.size() : 0);
    std::vector<RecordIds> next(queue.size());
    for (std::size_t i = 0; i < queue.size(); ++i) {
        auto& entry = queue.at(i);
        const auto name = section(entry);
        if (!name.empty())
            clear_records(entry, name);
        std::size_t source = i;
        if (source_indices) {
            const auto& index = source_indices->at(i);
            if (index.is_null())
                continue;
            if (!index.is_number_integer() || index < 0 || index.get<std::uint64_t>() >= stored.size())
                return false;
            source = index.get<std::size_t>();
            if (used[source])
                return false;
            used[source] = true;
        }
        if (!stored.is_array() || source >= stored.size() || !stored.at(source).contains("type")
            || !entry.contains("type") || stored.at(source).at("type") != entry.at("type")) {
            if (source_indices)
                return false;
            continue;
        }
        if (name.empty())
            continue;
        next[i] = ids.at(source);
        const auto& old = stored.at(source);
        auto records = task_records(old);
        if (name == "award")
            clear_changed_targets(records, next[i], preferences(old, name), preferences(entry, name));
        if (!records.empty())
            entry["gui"][name]["records"] = std::move(records);
    }
    ids = std::move(next);
    return true;
}

} // namespace maaweb::webui::schedule
