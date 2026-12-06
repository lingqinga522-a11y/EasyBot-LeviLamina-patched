#include "easybot/MemoryUsage.h"

// 单独一个编译单元，避免 windows.h 与游戏头文件互相污染
#include <windows.h>
#include <psapi.h>

namespace easybot {

long long processMemoryMb() {
    PROCESS_MEMORY_COUNTERS_EX counters{};
    if (GetProcessMemoryInfo(
            GetCurrentProcess(),
            reinterpret_cast<PROCESS_MEMORY_COUNTERS*>(&counters),
            sizeof(counters)
        )) {
        return static_cast<long long>(counters.WorkingSetSize / (1024 * 1024));
    }
    return 0;
}

} // namespace easybot
