#define SDL_MAIN_HANDLED
#include "desktop/shell.h"
#include <SDL3/SDL.h>
#include <SDL3/SDL_main.h>
#include <cmrc/cmrc.hpp>
#include <cstdio>
#include <map>
#include <nlohmann/json.hpp>
#include <optional>
#include <webview/api.h>
#ifdef _WIN32
#include <windows.h>

#include <commctrl.h>
#else
#include "indicator_watch.h"
#include <gtk/gtk.h>
#endif

CMRC_DECLARE(tray_assets);

namespace maaweb::desktop {
namespace {
    struct Button {
        SDL_TrayEntry* item = nullptr;
        bool enabled = false;
        Uint64 reset_at = 0;

        void enable(bool value)
        {
            if (enabled != value)
                SDL_SetTrayEntryEnabled(item, enabled = value);
        }
        void update(const std::string& label, bool available, const std::string& error)
        {
            enable(available);
            if (!error.empty()) {
                auto message = label + " (" + error + ")";
                std::fprintf(stderr, "MaaWeb tray: %s\n", message.c_str());
                SDL_SetTrayEntryLabel(item, message.c_str());
                reset_at = SDL_GetTicks() + 10000;
            } else if (reset_at && SDL_GetTicks() >= reset_at) {
                SDL_SetTrayEntryLabel(item, label.c_str());
                reset_at = 0;
            }
        }
    };

    class Tray {
        webview_t view;
        const ShellOptions& options;
        SDL_Tray* icon = nullptr;
        Button start, stop, toggle;
        SDL_TrayEntry* quit = nullptr;
        std::map<std::string, std::string> labels;
        bool hidden = false, exiting = false, pumping = false;
#ifdef _WIN32
        HWND window = nullptr;
        UINT_PTR timer = 0;
        bool ending = false;
        static LRESULT CALLBACK proc(HWND hwnd, UINT msg, WPARAM wp, LPARAM lp, UINT_PTR id, DWORD_PTR data)
        {
            auto& self = *reinterpret_cast<Tray*>(data);
            if (msg == WM_QUERYENDSESSION)
                self.ending = true;
            if (msg == WM_ENDSESSION)
                self.ending = wp != 0;
            if (msg == WM_CLOSE && !self.ending && self.close())
                return 0;
            if (msg == WM_TIMER && self.timer && wp == self.timer) {
                self.tick();
                return 0;
            }
            if (msg == WM_NCDESTROY) {
                RemoveWindowSubclass(hwnd, proc, id);
                self.window = nullptr;
            }
            return DefSubclassProc(hwnd, msg, wp, lp);
        }
#else
        GtkWidget* window = nullptr;
        guint timer = 0;
        std::optional<IndicatorWatch> watch;
        Uint64 next_check = 0;
        std::optional<bool> registered;
        Uint64 warn_at = 0;
#endif

        void visible(bool show)
        {
            if (!window || exiting || (!show && !toggle.enabled))
                return;
            hidden = !show;
            SDL_SetTrayEntryLabel(toggle.item, labels[show ? "hide" : "show"].c_str());
#ifdef _WIN32
            ShowWindow(window, show ? (IsIconic(window) ? SW_RESTORE : SW_SHOW) : SW_HIDE);
            if (show)
                SetForegroundWindow(window);
#else
            if (show) {
                gtk_window_deiconify(GTK_WINDOW(window));
                gtk_window_present(GTK_WINDOW(window));
            } else
                gtk_widget_hide(window);
#endif
        }
        bool close()
        {
            if (!options.close_to_tray || exiting || !toggle.enabled)
                return false;
            visible(false);
            return true;
        }
        static void SDLCALL clicked(void* data, SDL_TrayEntry* item)
        {
            auto& self = *static_cast<Tray*>(data);
            if (self.exiting || !self.window)
                return;
            if (item == self.quit) {
                self.exiting = true;
                webview_terminate(self.view);
            } else if (item == self.toggle.item) {
                self.visible(self.hidden);
            } else if (self.options.control) {
                self.options.control(item == self.start.item);
                self.start.enable(false);
                self.stop.enable(false);
            }
        }
        void tick()
        {
            if (pumping || exiting)
                return;
            pumping = true;
            SDL_PumpEvents();
#ifndef _WIN32
            if (warn_at && SDL_GetTicks() >= warn_at) {
                std::fputs("MaaWeb: tray unavailable, hiding disabled\n", stderr);
                warn_at = 0;
            }
            if (watch && SDL_GetTicks() >= next_check) {
                next_check = SDL_GetTicks() + 1000;
                watch->refresh();
            }
#endif
            if (!exiting && options.tray_state) {
                auto state = options.tray_state();
                start.update(labels["start"], state.can_start, labels[state.start_error]);
                stop.update(labels["stop"], state.can_stop, labels[state.stop_error]);
            }
            pumping = false;
        }
        bool menu()
        {
            auto fs = cmrc::tray_assets::get_filesystem();
            auto file = fs.open("desktop/resources/icon.png");
            auto surface = SDL_LoadPNG_IO(SDL_IOFromConstMem(file.begin(), file.size()), true);
            if (!surface)
                return false;
            icon = SDL_CreateTray(surface, options.title.c_str());
            SDL_DestroySurface(surface);
            if (!icon)
                return false;
            auto menu = SDL_CreateTrayMenu(icon);
            if (!menu)
                return false;
            auto locales = SDL_GetPreferredLocales(nullptr);
            bool chinese = locales && locales[0] && std::string_view(locales[0]->language) == "zh";
            SDL_free(locales);
            auto strings = fs.open("front/src/lib/i18n/locales/tray.json");
            auto translations = nlohmann::json::parse(strings.begin(), strings.end());
            for (auto& [key, value] : translations.items())
                labels[key] = value.at(chinese ? 1 : 0).get<std::string>();
            auto add = [&](const char* key, bool enabled = false) {
                auto item = SDL_InsertTrayEntryAt(menu, -1, labels.at(key).c_str(), SDL_TRAYENTRY_BUTTON | (enabled ? 0 : SDL_TRAYENTRY_DISABLED));
                if (item)
                    SDL_SetTrayEntryCallback(item, clicked, this);
                return item;
            };
            start.item = add("start");
            stop.item = add("stop");
            if (!SDL_InsertTrayEntryAt(menu, -1, nullptr, 0))
                return false;
            toggle.item = add("hide");
            quit = add("quit", true);
            return start.item && stop.item && toggle.item && quit;
        }

    public:
        Tray(webview_t w, const ShellOptions& o)
            : view(w)
            , options(o)
        {
        }
        bool install()
        {
            if (!menu())
                return false;
#ifdef _WIN32
            window = static_cast<HWND>(webview_get_window(view));
            auto id = reinterpret_cast<UINT_PTR>(this);
            if (!window || !SetWindowSubclass(window, proc, id, id))
                return false;
            timer = SetTimer(window, id, 50, nullptr);
            if (!timer)
                return false;
            toggle.enable(true);
#else
            window = GTK_WIDGET(webview_get_window(view));
            if (!window)
                return false;
            g_signal_connect(window, "destroy", G_CALLBACK(+[](GtkWidget*, Tray* self) { self->window = nullptr; }), this);
            g_signal_connect(window, "delete-event", G_CALLBACK(+[](GtkWidget*, GdkEvent*, Tray* self) -> gboolean { return self->close(); }), this);
            auto pump = [](gpointer data) -> gboolean {
                static_cast<Tray*>(data)->tick();
                return G_SOURCE_CONTINUE;
            };
            timer = g_timeout_add_full(G_PRIORITY_DEFAULT, 50, pump, this, nullptr);
            if (!timer)
                return false;
            watch.emplace([this](bool available) {
                if (registered == available)
                    return;
                // AppIndicator may still be registering on the first query.
                warn_at = available ? 0 : SDL_GetTicks() + (registered ? 1 : 2000);
                registered = available;
                toggle.enable(available);
                if (!available && hidden)
                    visible(true);
            });
#endif
            tick();
            return true;
        }
        ~Tray()
        {
            exiting = true;
#ifdef _WIN32
            if (window) {
                if (timer)
                    KillTimer(window, timer);
                RemoveWindowSubclass(window, proc, reinterpret_cast<UINT_PTR>(this));
            }
#else
            if (timer)
                g_source_remove(timer);
            if (window)
                g_signal_handlers_disconnect_by_data(window, this);
            watch.reset();
#endif
            if (icon)
                SDL_DestroyTray(icon);
        }
    };
}

webview_error_t run_with_tray(webview_t view, const ShellOptions& options)
{
    SDL_SetMainReady();
    SDL_SetHint(SDL_HINT_NO_SIGNAL_HANDLERS, "1");
#ifdef _WIN32
    SDL_SetHint(SDL_HINT_WINDOWS_ENABLE_MESSAGELOOP, "0");
#endif
    std::optional<Tray> tray;
    if (!SDL_Init(SDL_INIT_EVENTS) || !tray.emplace(view, options).install()) {
        std::fprintf(stderr, "MaaWeb: tray initialization failed, hiding disabled (%s)\n", SDL_GetError());
        tray.reset();
    }
    auto result = webview_run(view);
    tray.reset();
    SDL_Quit();
    return result;
}
}
