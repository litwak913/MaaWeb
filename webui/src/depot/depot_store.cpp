#include "depot/depot_store.h"

#include "config/atomic_json.h"
#include "config/config_store.h"

#include <nlohmann/json.hpp>
#include <spdlog/fmt/chrono.h>
#include <spdlog/spdlog.h>

#include <condition_variable>
#include <ctime>
#include <deque>
#include <fstream>
#include <iomanip>
#include <mutex>
#include <sstream>
#include <thread>
#include <utility>

namespace maaweb::webui::depot {
namespace {
    using Json = nlohmann::json;
    namespace fs = std::filesystem;

    fs::path snapshot_path(const fs::path& root, const std::string& client, const std::string& mode)
    {
        if (!config::is_valid_client_type(client) || (mode != "native" && mode != "stub"))
            return { };
        auto dir = root / "data" / "depot";
        if (mode == "stub")
            dir /= "stub";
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
} // namespace

Json read_snapshot(const fs::path& data_dir, const std::string& client, const std::string& mode)
{
    const auto file = snapshot_path(data_dir, client, mode);
    Json result { { "available", false }, { "client_type", client }, { "source", mode },
        { "synced_at", nullptr }, { "items", Json::object() } };
    std::ifstream in(file, std::ios::binary);
    if (!in)
        return result;
    const auto doc = Json::parse(in, nullptr, false);
    if (!doc.is_object() || !doc.contains("items") || !doc.contains("synced_at")
        || !valid_time(doc.at("synced_at")))
        return result;
    auto items = counts(doc.at("items"));
    if (items.empty() || items.size() != doc.at("items").size())
        return result;
    result["available"] = true;
    result["items"] = std::move(items);
    result["synced_at"] = doc.at("synced_at");
    return result;
}

struct DepotStore::Impl {
    fs::path root;
    Notify notify;
    std::mutex mutex;
    std::condition_variable_any cv;
    std::deque<Json> pending;

    // 只有 worker 读写识别中的状态；快照读取者只看原子提交成功的文件。
    std::int64_t task_id = 0;
    std::string client;
    fs::path file;
    Json final_items;
    bool template_error = false;
    std::jthread worker;

    Impl(fs::path dir, Notify callback)
        : root(std::move(dir))
        , notify(std::move(callback))
        , worker([this](std::stop_token stop) { run(stop); })
    {
    }

    void run(std::stop_token stop)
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
                spdlog::error("仓库事件处理异常: {}", e.what());
                task_id = 0;
            }
        }
    }

    void report(const char* state, std::size_t count, const char* code = nullptr) const
    {
        Json event { { "state", state }, { "task_id", task_id }, { "client_type", client },
            { "count", count } };
        if (code)
            event["code"] = code;
        notify(event);
    }

    void process(const Json& event)
    {
        const auto id = event.value("task_id", std::int64_t(0));
        const auto action = event.value("action", "");
        if (action == "start") {
            client = event.value("client_type", "");
            file = snapshot_path(root, client, event.value("core_mode", ""));
            task_id = file.empty() ? 0 : id;
            final_items.clear();
            template_error = false;
            return;
        }
        if (task_id <= 0 || id != task_id)
            return;
        if (action.empty()) {
            const auto what = event.at("source").value("what", "");
            if (what == "DepotTemplateLoadError") {
                template_error = true;
            } else if (what == "DepotInfo") {
                const auto& details = event.at("details");
                if (!details.is_object() || !details.contains("data"))
                    return;
                const auto& data = details.at("data");
                auto items = counts(data.is_string()
                        ? Json::parse(data.get_ref<const std::string&>(), nullptr, false)
                        : data);
                report("progress", items.size());
                if (details.contains("done") && details.at("done") == true)
                    final_items = std::move(items);
            }
            return;
        }
        if (action == "extra")
            return;
        if (action == "stopped") {
            report("stopped", 0);
        } else if (template_error) {
            report("failed", 0, "depot_template_error");
        } else if (action != "completed" || final_items.empty()) {
            report("failed", 0, action == "completed" ? "depot_empty" : "depot_failed");
        } else {
            const auto now = fmt::format("{:%Y-%m-%dT%H:%M:%SZ}", fmt::gmtime(std::time(nullptr)));
            std::string error;
            if (config::write_atomic_json(file, { { "synced_at", now }, { "items", final_items } },
                    false, error)) {
                report("saved", final_items.size());
            } else {
                spdlog::error("库存保存失败: {}", error);
                report("failed", 0, "depot_write_failed");
            }
        }
        task_id = 0;
    }
};

DepotStore::DepotStore(fs::path data_dir, Notify notify)
    : impl_(std::make_unique<Impl>(std::move(data_dir), std::move(notify)))
{
}

DepotStore::~DepotStore() = default;

void DepotStore::on_event(const std::string& type, const Json& payload)
{
    if ((type != "task_chain" && type != "subtask") || payload.value("task_chain", "") != "Depot")
        return;
    if (type == "subtask") {
        const auto what = payload.at("source").value("what", "");
        if (what != "DepotInfo" && what != "DepotTemplateLoadError")
            return;
    }
    {
        std::lock_guard lock(impl_->mutex);
        impl_->pending.push_back(payload);
    }
    impl_->cv.notify_one();
}

} // namespace maaweb::webui::depot
