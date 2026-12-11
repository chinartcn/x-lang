#include <atomic>
// alloc.cpp - 小对象分配器
//
// 为什么要自己管：解释器跑起来以后，几乎每个动作都要分配一个小对象
// （Value 数组、字符串、迭代器、参数表……）。实测同一份脚本一次运行
// 有 1200 万次 new/delete，采样里 malloc+free 合计占 7%。glibc 的
// tcache 已经不慢，但它仍然要为每次分配做尺寸归一化、走一趟桶查找。
//
// 做法（Chunk + 每线程空闲链表 + 空闲链复用）：
//   · 起步 mmap 一块 1GiB 的虚拟地址空间（MAP_NORESERVE，物理页按需提交）
//   · 按 64KiB 切成 chunk，每个 chunk 只服务一个尺寸类，chunk 首字节记下
//     尺寸类编号 → 释放时用「地址 & ~(64K-1)」直接取回编号，不需要任何
//     对象头（16 字节的对齐因此保持不变，也不给每个对象增加额外空间）
//   · 每线程每个尺寸类各有一条侵入式空闲链表（复用被释放的对象内存本身），
//     分配只做「弹链表 / 指针加法」，释放只做「压链表」，都无锁无系统调用
//
// 正确性边界：
//   · 区域用 [g_regionBase, g_regionEnd) 精确界定。落在这之外的指针一律
//     交给 free()。因此大对象、以及区域耗尽后的退路，走的都是普通 malloc，
//     两边不会互相误判（不会出现「malloc 指针被当成分级对象」）。
//   · 对象可以在 A 线程分配、B 线程释放：chunk 只在进程退出时才失效，
//     释放方只是把它压进自己的空闲链表。
//   · 地址对齐：chunk 起点按 64KiB 对齐，对象尺寸都是 16 的倍数，
//     因此返回的指针满足 max_align_t（16 字节）对齐。
//
// 关闭方式：定义 LAX_NO_SLAB_ALLOC 编译，或在 sanitizer 构建里自动关闭
// （ASAN/TSAN 需要看到真实的 malloc/free，否则它们会失明）。

#include <cstdlib>
#include <cstdint>
#include <new>
#include <mutex>

#if defined(__SANITIZE_ADDRESS__) || defined(__SANITIZE_THREAD__) || \
    defined(LAX_NO_SLAB_ALLOC)
#define LAX_SLAB_DISABLED 1
#endif

#ifndef LAX_SLAB_DISABLED

#include <sys/mman.h>

namespace {

constexpr size_t kChunk = 64 * 1024;            // 每个 chunk 的大小
constexpr size_t kReserve = 1ull << 30;         // 预留虚拟地址（按需提交）
constexpr int kSmallStep = 16;                  // 小尺寸按 16 字节分级
constexpr int kSmallMax = 1024;                 // ≤1024 走 16 字节细分
constexpr int kSmallClasses = kSmallMax / kSmallStep;   // 64
constexpr int kClasses = kSmallClasses + 5;     // 之后按 2 的幂到 32KiB

char* g_regionBase = nullptr;    // 区域起点（64KiB 对齐）
char* g_regionEnd = nullptr;     // 区域终点（不含）
char* g_bump = nullptr;          // 下一个待切出的 chunk
std::mutex g_mapMu;              // 只在切 chunk 时拿一次
// 区域是否已经用尽。用尽之后每次分配都还会走到 newChunk，如果那里照旧
// 抢 g_mapMu 再算一遍剩余空间，长跑程序（分配量大、区域已满）就会把
// 全局锁变成常态热点。置位后所有线程直接短路。
std::atomic<bool> g_exhausted{false};

struct FreeNode { FreeNode* next; };
struct ClassState {
    FreeNode* free = nullptr;    // 空闲链表（被释放对象的复用链）
    char* cur = nullptr;         // 当前 chunk 的游标
    char* end = nullptr;         // 当前 chunk 的终点
};
thread_local ClassState g_cls[kClasses];

// n → 尺寸类编号；-1 表示走 malloc
inline int classOf(size_t n) {
    // n == 0 也要落到最小尺寸类：原来返回 0，而 classSize(0) == 0，
    // 于是 new(0) 每次都返回同一个地址（违反「不同对象地址不同」）。
    if (n == 0) n = 1;
    if (n <= kSmallMax) return (int)((n + kSmallStep - 1) / kSmallStep);   // 1..64
    size_t c = kSmallMax;
    int i = kSmallClasses;
    while (c < n && i < kClasses - 1) { c <<= 1; i++; }
    return n <= c ? i : -1;
}
inline size_t classSize(int i) {
    if (i <= kSmallClasses) return (size_t)i * kSmallStep;
    return kSmallMax << (i - kSmallClasses);
}

// 新切一个 chunk 给尺寸类 i
inline void newChunk(int i) {
    if (g_exhausted.load(std::memory_order_relaxed)) return;
    std::lock_guard<std::mutex> lk(g_mapMu);
    if (g_exhausted.load(std::memory_order_relaxed)) return;   // 双检
    if (!g_regionBase) {
        // 多要 一个 chunk，用于把起点抬到 64KiB 对齐（下标计算依赖这一点）
        void* m = mmap(nullptr, kReserve + kChunk, PROT_READ | PROT_WRITE,
                       MAP_PRIVATE | MAP_ANONYMOUS | MAP_NORESERVE, -1, 0);
        if (m == MAP_FAILED) return;
        uintptr_t a = ((uintptr_t)m + kChunk - 1) & ~(uintptr_t)(kChunk - 1);
        g_regionBase = (char*)a;
        g_regionEnd = (char*)m + kReserve + kChunk;
        g_bump = g_regionBase;
    }
    if ((size_t)(g_regionEnd - g_bump) < kChunk) {          // 区域用尽 → 调用方走 malloc
        g_exhausted.store(true, std::memory_order_relaxed);
        return;
    }
    char* c = g_bump;
    g_bump += kChunk;
    *(uint8_t*)c = (uint8_t)i;      // chunk 头记尺寸类
    g_cls[i].cur = c + 64;
    g_cls[i].end = c + kChunk;
}

inline void* slabAlloc(size_t n) {
    const int i = classOf(n);
    if (i < 0) return nullptr;
    const size_t sz = classSize(i);
    if (sz > kChunk / 2) return nullptr;
    ClassState& st = g_cls[i];
    if (st.free) {
        FreeNode* f = st.free;
        st.free = f->next;
        return f;
    }
    if (st.cur && (size_t)(st.end - st.cur) >= sz) {
        void* p = st.cur;
        st.cur += sz;
        return p;
    }
    newChunk(i);
    if (!g_cls[i].cur || (size_t)(g_cls[i].end - g_cls[i].cur) < sz) return nullptr;
    void* p = g_cls[i].cur;
    g_cls[i].cur += sz;
    return p;
}

inline bool slabFree(void* p) {
    if (!g_regionBase) return false;
    char* c = (char*)p;
    if (c < g_regionBase || c >= g_regionEnd) return false;
    const int i = *(uint8_t*)((uintptr_t)c & ~(uintptr_t)(kChunk - 1));
    // chunk 头里的类号来自内存本身，不校验就直接当下标用 g_cls[i]：
    // 指针刚好落在区域内的野地址会写到越界位置。范围外一律当作
    // 「不是本分配器的对象」交回 malloc/free 路径。
    if (i < 0 || i >= kClasses) return false;
    FreeNode* f = (FreeNode*)p;
    f->next = g_cls[i].free;
    g_cls[i].free = f;
    return true;
}

}   // namespace

void* operator new(size_t n) {
    if (void* p = slabAlloc(n)) return p;
    void* p = std::malloc(n ? n : 1);
    if (!p) throw std::bad_alloc();
    return p;
}
void* operator new[](size_t n) { return operator new(n); }

void operator delete(void* p) noexcept {
    if (!p) return;
    if (!slabFree(p)) std::free(p);
}
void operator delete[](void* p) noexcept { operator delete(p); }
void operator delete(void* p, size_t) noexcept { operator delete(p); }
void operator delete[](void* p, size_t) noexcept { operator delete(p); }

#endif   // LAX_SLAB_DISABLED
