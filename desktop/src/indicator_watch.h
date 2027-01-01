#pragma once

#include <gio/gio.h>
#include <unistd.h>

#include <functional>
#include <memory>
#include <optional>
#include <string>
#include <string_view>
#include <utility>

namespace maaweb::desktop {
// Only permit hiding while a host and our own AppIndicator are both registered.
// Each watcher owner gets a separate request lifetime, including across restarts.
class IndicatorWatch {
    static constexpr auto name = "org.kde.StatusNotifierWatcher";
    static constexpr auto host_prefix = "org.kde.StatusNotifierHost-";
    struct Owner {
        std::string address;
        std::function<void(bool)> update;
        bool pending = false;
        bool dirty = false;
        std::optional<bool> plasma;

        Owner(std::string address, std::function<void(bool)> update)
            : address(std::move(address))
            , update(std::move(update))
        {
        }
    };
    std::shared_ptr<Owner> owner_;
    std::function<void(bool)> update_;
    guint watch_ = 0;
    guint subscription_ = 0;
    guint host_subscription_ = 0;
    GDBusConnection* bus_ = nullptr;

    static bool registered(GVariant* reply)
    {
        gboolean host = false;
        GVariant* props = g_variant_get_child_value(reply, 0);
        GVariantIter* items = nullptr;
        bool found = false;
        if (g_variant_lookup(props, "IsStatusNotifierHostRegistered", "b", &host) && host && g_variant_lookup(props, "RegisteredStatusNotifierItems", "as", &items)) {
            // SDL 3.4.22 get_appindicator_id(), normalized for D-Bus object paths.
            const auto prefix = "/org/ayatana/NotificationItem/sdl_appindicator_" + std::to_string(getpid()) + "_";
            const char* item;
            while (g_variant_iter_next(items, "&s", &item))
                if (std::string_view(item).find(prefix) != std::string_view::npos)
                    found = true;
            g_variant_iter_free(items);
        }
        g_variant_unref(props);
        return found;
    }

    static bool host_present(GVariant* reply)
    {
        GVariant* names = g_variant_get_child_value(reply, 0);
        GVariantIter iter;
        g_variant_iter_init(&iter, names);
        const char* item;
        bool found = false;
        while (g_variant_iter_next(&iter, "&s", &item))
            if (std::string_view(item).starts_with(host_prefix)) {
                found = true;
                break;
            }
        g_variant_unref(names);
        return found;
    }

    // Plasma's kded watcher hardcodes IsStatusNotifierHostRegistered=true and
    // keeps reporting it after plasmashell exits. Identify that watcher so we
    // can additionally require an actual StatusNotifierHost bus name.
    static bool plasma_process(guint32 pid)
    {
        const auto path = "/proc/" + std::to_string(pid) + "/comm";
        gchar* contents = nullptr;
        gsize length = 0;
        if (!g_file_get_contents(path.c_str(), &contents, &length, nullptr))
            return false;
        const bool found = std::string_view(contents, length).starts_with("kded");
        g_free(contents);
        return found;
    }

    static std::shared_ptr<Owner> retrieve(gpointer data)
    {
        return std::unique_ptr<std::weak_ptr<Owner>>(static_cast<std::weak_ptr<Owner>*>(data))->lock();
    }

    void reset()
    {
        owner_.reset();
        if (bus_) {
            if (subscription_)
                g_dbus_connection_signal_unsubscribe(bus_, subscription_);
            if (host_subscription_)
                g_dbus_connection_signal_unsubscribe(bus_, host_subscription_);
            subscription_ = 0;
            host_subscription_ = 0;
            g_clear_object(&bus_);
        }
    }

    static void finish(GDBusConnection* bus, const std::shared_ptr<Owner>& owner, bool available)
    {
        owner->pending = false;
        if (owner->dirty) {
            owner->dirty = false;
            owner->pending = true;
            request(bus, owner);
            return;
        }
        owner->update(available);
    }

    static void fetch_props(GDBusConnection* bus, const std::shared_ptr<Owner>& owner)
    {
        g_dbus_connection_call(bus, owner->address.c_str(), "/StatusNotifierWatcher",
            "org.freedesktop.DBus.Properties", "GetAll", g_variant_new("(s)", name),
            G_VARIANT_TYPE("(a{sv})"), G_DBUS_CALL_FLAGS_NONE, 1000, nullptr, received_props,
            new std::weak_ptr<Owner>(owner));
    }

    static void request(GDBusConnection* bus, const std::shared_ptr<Owner>& owner)
    {
        if (!owner->plasma.has_value()) {
            g_dbus_connection_call(bus, "org.freedesktop.DBus", "/org/freedesktop/DBus",
                "org.freedesktop.DBus", "GetConnectionUnixProcessID", g_variant_new("(s)", owner->address.c_str()),
                G_VARIANT_TYPE("(u)"), G_DBUS_CALL_FLAGS_NONE, 1000, nullptr, received_pid,
                new std::weak_ptr<Owner>(owner));
            return;
        }
        fetch_props(bus, owner);
    }

    static void received_pid(GObject* source, GAsyncResult* result, gpointer data)
    {
        auto owner = retrieve(data);
        auto reply = g_dbus_connection_call_finish(G_DBUS_CONNECTION(source), result, nullptr);
        if (!owner) {
            if (reply)
                g_variant_unref(reply);
            return;
        }
        bool plasma = false;
        if (reply) {
            guint32 pid = 0;
            g_variant_get(reply, "(u)", &pid);
            plasma = plasma_process(pid);
            g_variant_unref(reply);
        }
        owner->plasma = plasma;
        fetch_props(G_DBUS_CONNECTION(source), owner);
    }

    static void received_props(GObject* source, GAsyncResult* result, gpointer data)
    {
        auto owner = retrieve(data);
        auto reply = g_dbus_connection_call_finish(G_DBUS_CONNECTION(source), result, nullptr);
        if (!owner) {
            if (reply)
                g_variant_unref(reply);
            return;
        }
        const bool watcher_registered = reply && registered(reply);
        if (reply)
            g_variant_unref(reply);
        if (!watcher_registered) {
            finish(G_DBUS_CONNECTION(source), owner, false);
            return;
        }
        if (!owner->plasma.value_or(false)) {
            finish(G_DBUS_CONNECTION(source), owner, true);
            return;
        }
        g_dbus_connection_call(G_DBUS_CONNECTION(source), "org.freedesktop.DBus", "/org/freedesktop/DBus",
            "org.freedesktop.DBus", "ListNames", nullptr, G_VARIANT_TYPE("(as)"),
            G_DBUS_CALL_FLAGS_NONE, 1000, nullptr, received_names,
            new std::weak_ptr<Owner>(owner));
    }

    static void received_names(GObject* source, GAsyncResult* result, gpointer data)
    {
        auto owner = retrieve(data);
        auto reply = g_dbus_connection_call_finish(G_DBUS_CONNECTION(source), result, nullptr);
        if (!owner) {
            if (reply)
                g_variant_unref(reply);
            return;
        }
        const bool available = reply && host_present(reply);
        if (reply)
            g_variant_unref(reply);
        finish(G_DBUS_CONNECTION(source), owner, available);
    }

    static void changed(GDBusConnection*, const char*, const char*, const char*, const char*, GVariant*, gpointer ptr)
    {
        static_cast<IndicatorWatch*>(ptr)->refresh();
    }

    static void host_changed(GDBusConnection*, const char*, const char*, const char*, const char*, GVariant* parameters, gpointer ptr)
    {
        const char* changed = nullptr;
        const char* old_owner = nullptr;
        const char* new_owner = nullptr;
        g_variant_get(parameters, "(&s&s&s)", &changed, &old_owner, &new_owner);
        if (std::string_view(changed).starts_with(host_prefix))
            static_cast<IndicatorWatch*>(ptr)->refresh();
    }

    static void appeared(GDBusConnection* bus, const char*, const char* address, gpointer data)
    {
        auto& self = *static_cast<IndicatorWatch*>(data);
        self.reset();
        self.bus_ = G_DBUS_CONNECTION(g_object_ref(bus));
        self.owner_ = std::make_shared<Owner>(address, self.update_);
        self.subscription_ = g_dbus_connection_signal_subscribe(bus, address, nullptr, nullptr,
            "/StatusNotifierWatcher", nullptr, G_DBUS_SIGNAL_FLAGS_NONE, changed, data, nullptr);
        self.host_subscription_ = g_dbus_connection_signal_subscribe(bus, "org.freedesktop.DBus",
            "org.freedesktop.DBus", "NameOwnerChanged", "/org/freedesktop/DBus", nullptr,
            G_DBUS_SIGNAL_FLAGS_NONE, host_changed, data, nullptr);
        self.refresh();
    }

    static void vanished(GDBusConnection*, const char*, gpointer data)
    {
        auto& self = *static_cast<IndicatorWatch*>(data);
        self.reset();
        self.update_(false);
    }

public:
    void refresh()
    {
        if (!owner_)
            return;
        if (owner_->pending) {
            owner_->dirty = true;
            return;
        }
        owner_->pending = true;
        owner_->dirty = false;
        request(bus_, owner_);
    }

    explicit IndicatorWatch(std::function<void(bool)> update)
        : update_(std::move(update))
    {
        watch_ = g_bus_watch_name(G_BUS_TYPE_SESSION, name, G_BUS_NAME_WATCHER_FLAGS_NONE,
            appeared, vanished, this, nullptr);
    }
    IndicatorWatch(const IndicatorWatch&) = delete;
    IndicatorWatch& operator=(const IndicatorWatch&) = delete;

    ~IndicatorWatch()
    {
        if (watch_)
            g_bus_unwatch_name(watch_);
        reset();
    }
};
}
