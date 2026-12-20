#pragma once

// MSVC 下 SHARED 库符号需显式导出（entry 侧按 dllimport 消费）；
// 其他平台默认可见性即可。
#if defined(_WIN32)
#if defined(MAAWEB_UI_BUILD)
#define MAAWEB_UI_API __declspec(dllexport)
#else
#define MAAWEB_UI_API __declspec(dllimport)
#endif
#else
#define MAAWEB_UI_API
#endif
