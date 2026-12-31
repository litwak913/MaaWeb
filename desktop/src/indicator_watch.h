#pragma once

#include <gio/gio.h>
#include <unistd.h>

#include <functional>
#include <memory>
#include <string>
#include <string_view>

namespace maaweb::desktop {
// Only permit hiding while a host and our own AppIndicator are both registered.
// Each watcher owner gets a separate request lifetime, including across restarts.
class IndicatorWatch {
    static constexpr auto name = "org.kde.StatusNotifierWatcher";
    struct Owner {
        std::string address;
        std::function<void(bool)> update;
        bool pending = false;
    };
    std::shared_ptr<Owner> owner_;
    std::function<void(bool)> update_;
    guint watch_ = 0;
    guint subscription_ = 0;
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

    void reset()
    {
        owner_.reset();
        if (bus_) {
            g_dbus_connection_signal_unsubscribe(bus_, subscription_);
            g_clear_object(&bus_);
        }
    }

    static void received(GObject* source, GAsyncResult* result, gpointer data)
    {
        std::unique_ptr<std::weak_ptr<Owner>> weak(static_cast<std::weak_ptr<Owner>*>(data));
        auto reply = g_dbus_connection_call_finish(G_DBUS_CONNECTION(source), result, nullptr);
        if (auto owner = weak->lock()) {
            owner->pending = false;
            owner->update(reply && registered(reply));
        }
        if (reply)
            g_variant_unref(reply);
    }

    static void changed(GDBusConnection*, const char*, const char*, const char*, const char*, GVariant*, gpointer ptr)
    {
        static_cast<IndicatorWatch*>(ptr)->refresh();
    }

    static void appeared(GDBusConnection* bus, const char*, const char* address, gpointer data)
    {
        auto& self = *static_cast<IndicatorWatch*>(data);
        self.reset();
        self.bus_ = G_DBUS_CONNECTION(g_object_ref(bus));
        self.owner_ = std::make_shared<Owner>(Owner { address, self.update_ });
        self.subscription_ = g_dbus_connection_signal_subscribe(bus, address, nullptr, nullptr,
            "/StatusNotifierWatcher", nullptr, G_DBUS_SIGNAL_FLAGS_NONE, changed, data, nullptr);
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
        if (!owner_ || owner_->pending)
            return;
        owner_->pending = true;
        g_dbus_connection_call(bus_, owner_->address.c_str(), "/StatusNotifierWatcher",
            "org.freedesktop.DBus.Properties", "GetAll", g_variant_new("(s)", name),
            G_VARIANT_TYPE("(a{sv})"), G_DBUS_CALL_FLAGS_NONE, 1000, nullptr, received,
            new std::weak_ptr<Owner>(owner_));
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
