#include "recognition/recognition_store.h"

#include "config/config_store.h"
#include "util/file_io.h"

#include <nlohmann/json.hpp>
#include <spdlog/fmt/chrono.h>
#include <spdlog/spdlog.h>

#include <algorithm>
#include <condition_variable>
#include <ctime>
#include <deque>
#include <iomanip>
#include <mutex>
#include <sstream>
#include <thread>
#include <utility>

namespace maaweb::webui::recognition {
namespace {
    using Json = nlohmann::json;
    namespace fs = std::filesystem;

    const char* event_name(Kind kind)
    {
        if (kind == Kind::Recruit)
            return "recruit";
        if (kind == Kind::OperBox)
            return "operbox";
        return "depot";
    }

    fs::path snapshot_path(const fs::path& root, const std::string& client, const std::string& mode, Kind kind)
    {
        if (!config::is_valid_client_type(client) || (mode != "native" && mode != "stub"))
            return { };
        auto dir = root / "data" / event_name(kind);
        if (mode == "stub")
            dir /= "stub";
        if (kind == Kind::OperBox)
            return dir / client / "OperBoxData.json";
        return dir / (client + ".json");
    }

    Json counts(const Json& input)
    {
        Json result = Json::object();
        if (!input.is_object())
            return result;
        for (const auto& [id, count] : input.items()) {
            if (!id.empty() && count.is_number_integer() && count >= 0 && count <= 2147483647) {
                result[id] = count;
            }
        }
        return result;
    }

    bool valid_time(const Json& value)
    {
        if (!value.is_string())
            return false;
        const auto& text = value.get_ref<const std::string&>();
        std::tm time { };
        std::istringstream in(text);
        return text.size() == 20 && text.back() == 'Z'
            && (in >> std::get_time(&time, "%Y-%m-%dT%H:%M:%SZ"));
    }

    template <typename Predicate>
    bool valid_array(const Json& obj, const char* key, Predicate valid)
    {
        const auto it = obj.find(key);
        return it != obj.end() && it->is_array() && !it->empty()
            && std::all_of(it->begin(), it->end(), valid);
    }

    bool text(const Json& value)
    {
        return value.is_string() && !value.get_ref<const std::string&>().empty();
    }

    bool number(const Json& obj, const char* key, int min, int max)
    {
        auto it = obj.find(key);
        return it != obj.end() && it->is_number_integer() && *it >= min && *it <= max;
    }

    bool valid_recruit(const Json& result)
    {
        return number(result, "level", 1, 6) && valid_array(result, "tags", text)
            && valid_array(result, "result", [](const Json& group) {
                   return number(group, "level", 1, 6) && valid_array(group, "tags", text)
                       && valid_array(group, "opers", [](const Json& op) {
                              return number(op, "level", 1, 6) && op.contains("id") && text(op.at("id"))
                                  && op.contains("name") && text(op.at("name"));
                          });
               });
    }

    bool valid_operbox(const Json& result)
    {
        return result.contains("done") && result.at("done") == true
            && valid_array(result, "own_opers", [](const Json& op) {
                   return op.contains("id") && text(op.at("id")) && op.contains("name") && text(op.at("name"))
                       && op.contains("own") && op.at("own") == true && number(op, "level", 0, 90)
                       && number(op, "elite", 0, 2) && number(op, "potential", 0, 6)
                       && number(op, "rarity", 0, 6);
               });
    }
} // namespace

Json recruit_params()
{
    // AutoRecruitTask::is_calc_only_task 以 confirm 中的 -1 识别计算模式。
    return { { "select", Json::array() }, { "confirm", { -1 } }, { "times", 0 },
        { "set_time", false }, { "refresh", false }, { "expedite", false } };
}

Json read_snapshot(const fs::path& data_dir, const std::string& client, const std::string& mode, Kind kind)
{
    Json result { { "available", false }, { "client_type", client }, { "synced_at", nullptr } };
    if (kind == Kind::Depot) {
        result["source"] = mode;
        result["items"] = Json::object();
    } else {
        result["core_mode"] = mode;
        if (kind == Kind::OperBox) {
            result["own_opers"] = Json::array();
            result["source"] = "local";
        } else {
            result["level"] = 0;
            result["tags"] = Json::array();
            result["result"] = Json::array();
        }
    }
    const auto doc = util::read_json_file(snapshot_path(data_dir, client, mode, kind));
    const auto time_key = kind == Kind::OperBox ? "syncTime" : "synced_at";
    if (!doc || !doc->is_object() || !doc->contains(time_key) || !valid_time(doc->at(time_key)))
        return result;
    if (kind == Kind::Depot) {
        if (!doc->contains("items"))
            return result;
        auto items = counts(doc->at("items"));
        if (items.empty() || items.size() != doc->at("items").size())
            return result;
        result["items"] = std::move(items);
    } else if (kind == Kind::Recruit) {
        if (!valid_recruit(*doc))
            return result;
        for (auto key : { "level", "tags", "result" })
            result[key] = doc->at(key);
    } else {
        if (!valid_operbox(*doc) || !doc->contains("source") || doc->at("source") != "local")
            return result;
        result["own_opers"] = doc->at("own_opers");
    }
    result["available"] = true;
    result["synced_at"] = doc->at(time_key);
    return result;
}

struct RecognitionStore::Impl {
    fs::path root;
    Notify notify;
    std::mutex mutex;
    std::condition_variable_any cv;
    std::deque<Json> pending;

    // 只有 worker 读写识别中的状态；快照读取者只看原子提交成功的文件。
    std::int64_t task_id = 0;
    std::string client;
    fs::path file;
    Kind kind = Kind::Depot;
    std::string chain;
    Json snapshot;
    std::size_t count = 0;
    bool template_error = false;
    std::jthread worker;

    Impl(fs::path dir, Notify callback)
        : root(std::move(dir))
        , notify(std::move(callback))
        , worker([this](const std::stop_token& stop) { run(stop); })
    {
    }

    void run(const std::stop_token& stop)
    {
        for (;;) {
            Json event;
            {
                std::unique_lock lock(mutex);
                cv.wait(lock, stop, [&] { return !pending.empty(); });
                if (pending.empty())
                    return;
                event = std::move(pending.front());
                pending.pop_front();
            }
            try {
                process(event);
            } catch (const std::exception& e) {
                spdlog::error("识别事件处理异常: {}", e.what());
                task_id = 0;
            }
        }
    }

    void report(const char* state, std::size_t count, const std::string& code = { }) const
    {
        Json event { { "state", state }, { "task_id", task_id }, { "client_type", client },
            { "count", count } };
        if (!code.empty())
            event["code"] = code;
        notify(event_name(kind), event);
    }

    void collect(const Json& event)
    {
        if (kind == Kind::Depot) {
            if (event.at("source").at("what") == "DepotTemplateLoadError") {
                template_error = true;
                return;
            }
            const auto& details = event.at("details");
            if (!details.contains("data"))
                return;
            const auto& data = details.at("data");
            auto items = counts(data.is_string()
                    ? Json::parse(data.get_ref<const std::string&>(), nullptr, false)
                    : data);
            report("progress", items.size());
            if (details.contains("done") && details.at("done") == true) {
                count = items.size();
                snapshot = { { "items", std::move(items) } };
            }
        } else if (kind == Kind::Recruit) {
            if (event.at("kind") == "recruit_tags_detected") {
                // 重试时丢弃上次计算，避免新标签配上旧组合。
                count = 0;
                snapshot = nullptr;
            } else {
                const auto& params = event.at("params");
                count = valid_recruit(params) ? params.at("result").size() : 0;
                if (count)
                    snapshot = params;
            }
            report("progress", count);
        } else {
            report("progress", event.at("count").get<std::size_t>());
            if (event.at("done") == true) {
                count = valid_operbox(event) ? event.at("own_opers").size() : 0;
                if (count)
                    snapshot = { { "done", true }, { "own_opers", event.at("own_opers") }, { "source", "local" } };
            }
        }
    }

    void process(const Json& event)
    {
        const auto id = event.value("task_id", std::int64_t(0));
        const auto action = event.value("action", "");
        const auto& name = event.at("task_chain");
        if (action == "start") {
            chain = name.get<std::string>();
            if (chain == "Depot")
                kind = Kind::Depot;
            else if (chain == "Recruit")
                kind = Kind::Recruit;
            else
                kind = Kind::OperBox;
            client = event.value("client_type", "");
            file = snapshot_path(root, client, event.value("core_mode", ""), kind);
            task_id = file.empty() ? 0 : id;
            snapshot = nullptr;
            count = 0;
            template_error = false;
            return;
        }
        if (task_id <= 0 || id != task_id || name != chain)
            return;
        if (action.empty()) {
            collect(event);
            return;
        }
        const std::string prefix = event_name(kind);
        if (action == "stopped") {
            report("stopped", 0);
        } else if (template_error) {
            report("failed", 0, "depot_template_error");
        } else if (action != "completed" || !count) {
            report("failed", 0, prefix + (action == "completed" ? "_empty" : "_failed"));
        } else {
            snapshot[kind == Kind::OperBox ? "syncTime" : "synced_at"]
                = fmt::format("{:%Y-%m-%dT%H:%M:%SZ}", fmt::gmtime(std::time(nullptr)));
            std::string error;
            if (util::write_atomic_json(file, snapshot, false, error)) {
                report("saved", count);
            } else {
                spdlog::error("{} 快照保存失败: {}", chain, error);
                report("failed", 0, prefix + "_write_failed");
            }
        }
        task_id = 0;
        snapshot = nullptr;
    }
};

RecognitionStore::RecognitionStore(fs::path data_dir, Notify notify)
    : impl_(std::make_unique<Impl>(std::move(data_dir), std::move(notify)))
{
}

RecognitionStore::~RecognitionStore() = default;

void RecognitionStore::on_event(const std::string& type, const Json& payload)
{
    const auto chain = payload.value("task_chain", "");
    if (chain != "Depot" && chain != "Recruit" && chain != "OperBox")
        return;
    if (type == "task_chain") {
        if (payload.value("action", "") == "extra"
            || (chain == "Recruit" && payload.value("run_source", "") != "tool"))
            return;
    } else if (type == "subtask" && chain == "Depot") {
        const auto what = payload.at("source").value("what", "");
        if (what != "DepotInfo" && what != "DepotTemplateLoadError")
            return;
    } else if (type == "subtask" && chain == "Recruit") {
        const auto kind = payload.value("kind", "");
        if (kind != "recruit_result" && kind != "recruit_tags_detected")
            return;
    } else if (type != "operbox.info" || chain != "OperBox") {
        return;
    }
    {
        std::lock_guard lock(impl_->mutex);
        impl_->pending.push_back(payload);
    }
    impl_->cv.notify_one();
}

} // namespace maaweb::webui::recognition
