// sampler.h - 极简采样剖析（仅开发期使用）
//
// 目的：回答"这 1.7 秒到底花在哪"。解释器的 LAX_PROF 只统计解释执行的指令数，
// JIT 之后大量代码跑在生成代码里，指令计数完全失真；这里改成定时采 PC，
// 对 JIT 代码同样有效（落在 JIT 页里的样本单独归类为 [JIT]）。
//
// 用法：LAX_SAMPLE=1 ./lax run foo.x
//   结束时打印按函数聚合的样本占比（含调用方无关的"自身时间"）。
//   不设该环境变量时完全不安装计时器，零开销。
#pragma once

namespace lax {

void samplerStart();   // 幂等；未启用时立即返回
void samplerStop();    // 打印报告；幂等

}   // namespace lax
