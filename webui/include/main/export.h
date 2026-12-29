#pragma once

#if defined(MAAWEB_UI_STATIC)
#define MAAWEB_UI_API
#elif defined(_WIN32)
#if defined(MAAWEB_UI_BUILD)
#define MAAWEB_UI_API __declspec(dllexport)
#else
#define MAAWEB_UI_API __declspec(dllimport)
#endif
#else
#define MAAWEB_UI_API __attribute__((visibility("default")))
#endif
