// CoreNative 并发测试用的最小 C API。只导出装载器需要的符号，避免在 Windows
// 上声明导出 AsstCaller.h 中其余未实现的函数。
#include "core/asst/AsstPort.h"
#undef ASSTAPI_PORT
#define ASSTAPI_PORT
#include "core/asst/AsstCaller.h"

#include <atomic>
#include <chrono>
#include <deque>
#include <semaphore>

struct AsstExtAPI {
    AsstApiCallback callback;
    void* arg;
    std::atomic<bool> connected { false };
    std::binary_semaphore resume { 0 };

    // 回调只通知测试线程；实际等待在假 core 内。超时让锁回归时测试也能退出。
    bool pause()
    {
        callback(0, "{}", arg);
        return resume.try_acquire_for(std::chrono::seconds(5)) && connected.load();
    }
};

AsstHandle ASST_DLL_EXPORT ASST_CALL AsstCreateEx(AsstApiCallback callback, void* arg)
{
    // 保留失效句柄的存储，提前销毁会导致截图失败，测试本身不会解引用悬空指针。
    static std::deque<AsstExtAPI> handles;
    auto& handle = handles.emplace_back();
    handle.callback = callback;
    handle.arg = arg;
    return &handle;
}

void ASST_DLL_EXPORT ASST_CALL AsstDestroy(AsstHandle handle) { handle->connected = false; }
AsstBool ASST_DLL_EXPORT ASST_CALL AsstConnected(AsstHandle handle) { return handle->connected.load(); }

AsstAsyncCallId ASST_DLL_EXPORT ASST_CALL AsstAsyncConnect(
    AsstHandle handle, const char*, const char*, const char*, AsstBool)
{
    handle->connected = true;
    return 1;
}

AsstBool ASST_DLL_EXPORT ASST_CALL AsstSetInstanceOption(AsstHandle handle, AsstInstanceOptionKey, const char*)
{
    handle->resume.release();
    return true;
}

AsstAsyncCallId ASST_DLL_EXPORT ASST_CALL AsstAsyncScreencap(AsstHandle handle, AsstBool block)
{
    return block && handle->pause() ? 2 : 0;
}

AsstSize ASST_DLL_EXPORT ASST_CALL AsstGetImage(AsstHandle handle, void* buffer, AsstSize size)
{
    if (!size || !handle->pause()) {
        return 0;
    }
    *static_cast<unsigned char*>(buffer) = 0x89;
    return 1;
}

AsstBool ASST_DLL_EXPORT ASST_CALL AsstSetUserDir(const char*) { return true; }
AsstBool ASST_DLL_EXPORT ASST_CALL AsstLoadResource(const char*) { return true; }
ASST_DLL_EXPORT const char* ASST_CALL AsstGetVersion() { return "slow-core"; }
AsstSize ASST_DLL_EXPORT ASST_CALL AsstGetNullSize() { return 0; }
AsstBool ASST_DLL_EXPORT ASST_CALL AsstRunning(AsstHandle) { return false; }
AsstBool ASST_DLL_EXPORT ASST_CALL AsstStart(AsstHandle) { return false; }
AsstBool ASST_DLL_EXPORT ASST_CALL AsstStop(AsstHandle) { return false; }
void ASST_DLL_EXPORT ASST_CALL AsstSetConnectionExtras(const char*, const char*) { }
AsstTaskId ASST_DLL_EXPORT ASST_CALL AsstAppendTask(AsstHandle, const char*, const char*) { return 0; }
AsstBool ASST_DLL_EXPORT ASST_CALL AsstSetTaskParams(AsstHandle, AsstTaskId, const char*) { return false; }
