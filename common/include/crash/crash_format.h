#pragma once

#include <cstddef>
#include <cstdint>

namespace maaweb::crash {

struct LocalTime {
    std::int64_t year = 0;
    unsigned month = 0;
    unsigned day = 0;
    unsigned hour = 0;
    unsigned minute = 0;
    unsigned second = 0;
    unsigned millisecond = 0;
};

// 把 Unix epoch 毫秒与固定 UTC 偏移换算成本地时间。纯算术实现，
// 可在信号处理器中调用，也便于用固定输入测试时间边界。
LocalTime local_time_from_epoch_ms(std::int64_t epoch_ms, std::int64_t utc_offset_seconds) noexcept;

// 固定缓冲写入器：不分配内存、不加锁、不报告错误。容量耗尽后停止写入并置 truncated。
// 输出不自动补 NUL；调用方按 size() 取实际写入的字节数。
class LineWriter {
public:
    LineWriter(char* buffer, std::size_t capacity) noexcept;

    void append(char value) noexcept;
    void append(const char* text) noexcept;
    void append_unsigned(std::uint64_t value, std::size_t min_width = 0) noexcept;
    void append_signed(std::int64_t value) noexcept;
    void append_hex(std::uint64_t value) noexcept;
    void append_timestamp(const LocalTime& time) noexcept;

    const char* data() const noexcept { return buffer_; }
    std::size_t size() const noexcept { return size_; }
    bool truncated() const noexcept { return truncated_; }

private:
    void append_bytes(const char* data, std::size_t size) noexcept;

    char* buffer_;
    std::size_t capacity_;
    std::size_t size_ = 0;
    bool truncated_ = false;
};

} // namespace maaweb::crash
