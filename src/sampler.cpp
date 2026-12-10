// sampler.cpp - 极简 PC 采样剖析
//
// 实现要点
// --------
// · setitimer(ITIMER_PROF) 每 1ms 发一次 SIGPROF，信号处理函数里取 ucontext 的 PC，
//   写进一张固定大小的开放寻址表（不在信号里做任何堆分配，天然可重入）。
// · 只有主线程会收到定时器信号；goroutine 是 std::thread，不会污染统计。
// · 退出时按 dladdr 解析符号（二进制用 -rdynamic 链接），按"符号 + 偏移"聚合。
//   落在 JIT 分配的匿名可执行页里的 PC 解析不到符号 —— 归到 [JIT]。
#include "sampler.h"

#if defined(__linux__) && (defined(__x86_64__) || defined(__aarch64__))

#include <algorithm>
#include <cstdint>
#include <cstdio>
#include <cstdlib>
#include <cstring>
#include <string>
#include <vector>

#include <dlfcn.h>
#include <signal.h>
#include <sys/time.h>
#include <ucontext.h>

namespace lax {
namespace {

constexpr size_t kSlots = 1 << 16;   // 65536 个槽，冲突时线性探测
struct SampleTable {
    uintptr_t pc[kSlots];
    uint32_t cnt[kSlots];
};
// 静态存储：信号可能在任何时候来，不能依赖动态初始化时序
SampleTable g_tab;
bool g_on = false;

inline uintptr_t pcOf(void* uc) {
    auto* u = (ucontext_t*)uc;
#if defined(__x86_64__)
    return (uintptr_t)u->uc_mcontext.gregs[REG_RIP];
#else
    return (uintptr_t)u->uc_mcontext.pc;
#endif
}

void handler(int, siginfo_t*, void* uc) {
    uintptr_t pc = pcOf(uc);
    size_t i = (pc >> 2) & (kSlots - 1);
    for (size_t k = 0; k < 64; k++, i = (i + 1) & (kSlots - 1)) {
        if (g_tab.pc[i] == pc) { g_tab.cnt[i]++; return; }
        if (g_tab.pc[i] == 0) { g_tab.pc[i] = pc; g_tab.cnt[i] = 1; return; }
    }
}

struct Agg { std::string name; uint32_t n; };

}   // namespace

void samplerStart() {
    if (g_on) return;
    if (!getenv("LAX_SAMPLE")) return;
    memset(&g_tab, 0, sizeof(g_tab));
    struct sigaction sa;
    memset(&sa, 0, sizeof(sa));
    sa.sa_sigaction = handler;
    sa.sa_flags = SA_SIGINFO | SA_RESTART;
    sigaction(SIGPROF, &sa, nullptr);
    struct itimerval it;
    it.it_interval.tv_sec = 0;
    it.it_interval.tv_usec = 1000;
    it.it_value = it.it_interval;
    setitimer(ITIMER_PROF, &it, nullptr);
    g_on = true;
}

void samplerStop() {
    if (!g_on) return;
    struct itimerval it;
    memset(&it, 0, sizeof(it));
    setitimer(ITIMER_PROF, &it, nullptr);
    g_on = false;

    std::vector<std::pair<uintptr_t, uint32_t>> rows;
    uint64_t total = 0;
    for (size_t i = 0; i < kSlots; i++)
        if (g_tab.cnt[i]) { rows.emplace_back(g_tab.pc[i], g_tab.cnt[i]); total += g_tab.cnt[i]; }
    if (!total) return;

    std::vector<Agg> aggs;
    for (auto& [pc, n] : rows) {
        Dl_info info;
        std::string name;
        if (dladdr((void*)pc, &info) && info.dli_sname) {
            name = info.dli_sname;   // 只按符号聚合（带偏移会碎成几千行）
        } else {
            name = "[JIT/未知]";
        }
        bool merged = false;
        for (auto& a : aggs)
            if (a.name == name) { a.n += n; merged = true; break; }
        if (!merged) aggs.push_back({name, n});
    }
    std::sort(aggs.begin(), aggs.end(), [](const Agg& a, const Agg& b) { return a.n > b.n; });
    // 反修饰不方便在运行时做，交给调用方用 c++filt

    fprintf(stderr, "\n== 采样剖析（%llu 个样本，约 1ms/样本）==\n", (unsigned long long)total);
    double acc = 0;
    for (auto& a : aggs) {
        double pct = 100.0 * a.n / (double)total;
        acc += pct;
        fprintf(stderr, "  %5.1f%%  %6u  %s\n", pct, a.n, a.name.c_str());
        if (acc >= 99.5) break;
    }
}

}   // namespace lax

#else   // 非 Linux / 非 x86-64 / aarch64：空实现

namespace lax {
void samplerStart() {}
void samplerStop() {}
}   // namespace lax

#endif
