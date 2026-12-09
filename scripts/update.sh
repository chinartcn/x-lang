#!/usr/bin/env bash
# update.sh - 更新仓库并下载与本机 CPU 匹配的最新预编译 lax
#
# 用法:
#   scripts/update.sh                 # git pull + 下载最新构建覆盖 build/native/lax
#   scripts/update.sh --check-only    # 只检查是否有新构建，不下载、不覆盖
#   scripts/update.sh --no-pull       # 不执行 git pull，仅下载构建
#   scripts/update.sh --force         # 即使本地已是该版本也重新下载
#   scripts/update.sh --self-test     # 仅自测架构映射，不联网
#   scripts/update.sh --test-mirrors  # 测试 GitHub 官方与各镜像的连通性
#
# 环境适配：
#   Termux / Android 自动改下 bionic 构建（glibc 二进制在 Android 上被 seccomp
#   以 SIGSYS 杀掉，静态/动态都跑不了）；其余平台下 glibc 构建。可用 LAX_LIBC
#   =glibc|bionic 强制指定。
#
# 网络回退：官方 → 超时/失败 → 镜像 → 失败（git pull / API / 下载均适用）。
# 可用环境变量调整：
#   LAX_MIRRORS           镜像前缀列表，空格分隔（默认 ghfast.top / gh-proxy.com / ghproxy.net）
#   LAX_CONNECT_TIMEOUT   连接超时秒数（默认 8）
#   LAX_MAX_TIME          单次请求总超时秒数（默认 60）
#   LAX_GIT_TIMEOUT       git pull 超时秒数（默认 45）
#   LAX_LIBC              glibc|bionic 强制 libc 类型（默认自动检测）
#   LAX_BASE_URL / LAX_API_URL  覆盖官方地址（便于测试或自托管）
set -euo pipefail

REPO="chinartcn/x-lang"
RELEASE_TAG="latest"
BASE_URL="${LAX_BASE_URL:-https://github.com/${REPO}/releases/download/${RELEASE_TAG}}"
API_URL="${LAX_API_URL:-https://api.github.com/repos/${REPO}/releases/tags/${RELEASE_TAG}}"
read -r -a MIRRORS <<< "${LAX_MIRRORS:-https://ghfast.top/ https://gh-proxy.com/ https://ghproxy.net/}"
CONNECT_TIMEOUT="${LAX_CONNECT_TIMEOUT:-8}"
MAX_TIME="${LAX_MAX_TIME:-60}"
GIT_TIMEOUT="${LAX_GIT_TIMEOUT:-45}"

SCRIPT_DIR="$(cd "$(dirname "${BASH_SOURCE[0]}")" && pwd)"
REPO_ROOT="$(cd "${SCRIPT_DIR}/.." && pwd)"
BIN_PATH="${REPO_ROOT}/build/native/lax"
STATE_FILE="${REPO_ROOT}/.lax-build-commit"

DO_PULL=1
CHECK_ONLY=0
FORCE=0

usage() { sed -n '2,/^[^#]/p' "$0" | grep '^#' | sed 's/^# \?//'; }

# 检测是否 bionic 环境（Termux / Android）。glibc 二进制在 Android 上会被
# seccomp 以 SIGSYS(Bad system call) 杀掉，静态/动态都不行，必须下 bionic 版。
detect_libc() {
    if [[ -n "${LAX_LIBC:-}" ]]; then
        case "$LAX_LIBC" in
            glibc|bionic) echo "$LAX_LIBC"; return 0 ;;
            *) echo "LAX_LIBC 只能是 glibc 或 bionic" >&2; return 1 ;;
        esac
    fi
    if [[ -n "${PREFIX:-}" && "$PREFIX" == *com.termux* ]] || \
       [[ "$(uname -o 2>/dev/null || true)" == "Android" ]] || \
       [[ -f /system/bin/linker64 || -f /system/bin/linker ]]; then
        echo "bionic"
    else
        echo "glibc"
    fi
}

# 把 uname -m + libc 类型映射到 CI 产物名（x86 无 bionic 版）
arch_to_asset() {
    local arch="$1" libc="${2:-glibc}" suffix=""
    [[ "$libc" == "bionic" ]] && suffix="-bionic"
    case "$arch" in
        x86_64|amd64)                echo "lax-linux-x86_64" ;;
        aarch64|arm64)               echo "lax-linux-aarch64${suffix}" ;;
        armv7l|armv7*|armv8l|armhf)  echo "lax-linux-armv7${suffix}" ;;
        i386|i486|i586|i686)         echo "lax-linux-i686" ;;
        *) return 1 ;;
    esac
}

self_test() {
    local got want fail=0 libc arch c
    # 每条：arch:libc:期望产物
    local cases=(
        "x86_64:glibc:lax-linux-x86_64"
        "aarch64:glibc:lax-linux-aarch64"
        "armv7l:glibc:lax-linux-armv7"
        "armv8l:glibc:lax-linux-armv7"
        "i686:glibc:lax-linux-i686"
        "aarch64:bionic:lax-linux-aarch64-bionic"
        "arm64:bionic:lax-linux-aarch64-bionic"
        "armv7l:bionic:lax-linux-armv7-bionic"
        "armv8l:bionic:lax-linux-armv7-bionic"
        "x86_64:bionic:lax-linux-x86_64"
    )
    for c in "${cases[@]}"; do
        arch="${c%%:*}"; c="${c#*:}"; libc="${c%%:*}"; want="${c#*:}"
        got="$(arch_to_asset "$arch" "$libc")"
        if [[ "$got" == "$want" ]]; then
            printf '  [PASS] %-10s/%-6s -> %s\n' "$arch" "$libc" "$got"
        else
            printf '  [FAIL] %-10s/%-6s -> %s (期望 %s)\n' "$arch" "$libc" "$got" "$want"
            fail=1
        fi
    done
    if arch_to_asset "mips64" >/dev/null 2>&1; then
        echo "  [FAIL] 未知架构未被拒绝"; fail=1
    else
        echo "  [PASS] 未知架构被正确拒绝"
    fi
    echo "当前机器: $(uname -m)/$(detect_libc) -> $(arch_to_asset "$(uname -m)" "$(detect_libc)")"
    exit "$fail"
}

# 测试官方与各镜像连通性（HEAD 请求，不下载内容）
test_mirrors() {
    local probe="https://api.github.com/repos/${REPO}" prefix
    echo "== 连通性测试 =="
    printf '  官方 %-28s : ' "api.github.com"
    if curl -fsSI --connect-timeout "$CONNECT_TIMEOUT" --max-time "$MAX_TIME" "$probe" >/dev/null 2>&1; then
        echo OK
    else
        echo "超时/失败"
    fi
    for prefix in "${MIRRORS[@]}"; do
        printf '  镜像 %-28s : ' "${prefix}"
        if curl -fsSI --connect-timeout "$CONNECT_TIMEOUT" --max-time "$MAX_TIME" \
             "${prefix}${probe}" >/dev/null 2>&1; then
            echo OK
        else
            echo "超时/失败"
        fi
    done
}

# 通用下载：官方 → 镜像，带连接/总超时；$1=URL $2=输出文件 $3=描述
fetch_file() {
    local url="$1" out="$2" desc="$3" prefix target
    echo "  → 官方源: ${url}"
    if curl -fL --connect-timeout "$CONNECT_TIMEOUT" --max-time "$MAX_TIME" \
         -o "$out" "$url" 2>/dev/null; then
        echo "  ✓ 官方源下载成功"
        return 0
    fi
    rm -f "$out"
    for prefix in "${MIRRORS[@]}"; do
        target="${prefix}${url}"
        echo "  → 镜像: ${prefix}"
        if curl -fL --connect-timeout "$CONNECT_TIMEOUT" --max-time "$MAX_TIME" \
             -o "$out" "$target" 2>/dev/null; then
            echo "  ✓ 镜像下载成功: ${prefix}"
            return 0
        fi
        rm -f "$out"
    done
    echo "  ✗ ${desc}：官方与所有镜像均失败" >&2
    return 1
}

# API 查询：优先 gh（有认证、不受匿名限流）→ 官方 curl → 镜像 → 失败
fetch_json() {
    local url="$1" out="$2" api_path prefix target
    if command -v gh >/dev/null 2>&1; then
        api_path="${url#https://api.github.com/}"
        if timeout "$MAX_TIME" gh api "$api_path" >"$out" 2>/dev/null && [[ -s "$out" ]]; then
            echo "  ✓ API 来源: gh（已认证）"
            return 0
        fi
    fi
    echo "  → API 官方源"
    if curl -fsSL --connect-timeout "$CONNECT_TIMEOUT" --max-time "$MAX_TIME" \
         -o "$out" "$url" 2>/dev/null && [[ -s "$out" ]]; then
        echo "  ✓ API 来源: 官方源"
        return 0
    fi
    for prefix in "${MIRRORS[@]}"; do
        target="${prefix}${url}"
        echo "  → API 镜像: ${prefix}"
        if curl -fsSL --connect-timeout "$CONNECT_TIMEOUT" --max-time "$MAX_TIME" \
             -o "$out" "$target" 2>/dev/null && [[ -s "$out" ]]; then
            echo "  ✓ API 来源: ${prefix}"
            return 0
        fi
    done
    echo "  ✗ API：gh / 官方 / 所有镜像均失败" >&2
    return 1
}

# git pull：官方 → 镜像（临时替换 remote URL，结束后恢复），带超时
git_pull_once() {
    local low_speed=(-c http.lowSpeedLimit=1024 -c http.lowSpeedTime=15)
    if command -v timeout >/dev/null 2>&1; then
        GIT_TERMINAL_PROMPT=0 timeout "$GIT_TIMEOUT" git "${low_speed[@]}" pull --ff-only 2>&1
    else
        GIT_TERMINAL_PROMPT=0 git "${low_speed[@]}" pull --ff-only 2>&1
    fi
}

git_pull_with_fallback() {
    cd "$REPO_ROOT"
    local orig_url prefix mirror_url
    orig_url="$(git config --get remote.origin.url || echo "https://github.com/${REPO}")"
    echo "  → 官方源: ${orig_url}"
    if git_pull_once; then
        echo "  ✓ 源码已通过官方源更新"
        return 0
    fi
    for prefix in "${MIRRORS[@]}"; do
        case "$orig_url" in
            https://github.com/*) mirror_url="${prefix}${orig_url}" ;;
            git@github.com:*)     mirror_url="${prefix}https://github.com/${orig_url#git@github.com:}" ;;
            *)                    mirror_url="${prefix}https://github.com/${REPO}" ;;
        esac
        echo "  → 镜像源: ${prefix}"
        git remote set-url origin "$mirror_url"
        if git_pull_once; then
            git remote set-url origin "$orig_url"
            echo "  ✓ 源码已通过镜像更新: ${prefix}"
            return 0
        fi
    done
    git remote set-url origin "$orig_url"
    echo "  ✗ git pull：官方与所有镜像均失败" >&2
    return 1
}

while [[ $# -gt 0 ]]; do
    case "$1" in
        --check-only) CHECK_ONLY=1 ;;
        --no-pull)    DO_PULL=0 ;;
        --force)      FORCE=1 ;;
        --self-test)  self_test ;;
        --test-mirrors) test_mirrors; exit 0 ;;
        -h|--help)    usage; exit 0 ;;
        *) echo "未知参数: $1" >&2; usage >&2; exit 2 ;;
    esac
    shift
done

for tool in curl tar sha256sum; do
    command -v "$tool" >/dev/null 2>&1 || { echo "缺少依赖: $tool" >&2; exit 1; }
done

ARCH="$(uname -m)"
LIBC="$(detect_libc)" || exit 1
ASSET="$(arch_to_asset "$ARCH" "$LIBC")" || {
    echo "不支持的 CPU 架构: $ARCH（支持的架构: x86_64/aarch64/armv7l/armv8l/i686）" >&2
    exit 1
}
# 状态文件按 libc 区分：从 glibc 切到 bionic 时强制重新下载（旧的坏二进制不能复用）
STATE_FILE="${REPO_ROOT}/.lax-build-commit-${LIBC}"
echo "== 架构: $ARCH / $LIBC -> $ASSET =="

# ---- 1. 更新源码 ----
if (( DO_PULL )); then
    echo "== 更新源码 =="
    BEFORE="$(git rev-parse HEAD)"
    if ! git_pull_with_fallback; then
        echo "警告: 源码更新失败，继续尝试下载预编译构建" >&2
    fi
    AFTER="$(git rev-parse HEAD)"
    if [[ "$BEFORE" != "$AFTER" ]]; then
        echo "仓库已更新: ${BEFORE:0:7} -> ${AFTER:0:7}"
    else
        echo "源码已是最新 (${AFTER:0:7})"
    fi
fi

LOCAL_COMMIT="$(cat "$STATE_FILE" 2>/dev/null || echo '')"

# ---- 2. 检查更新 ----
check_update() {
    local tmpjson remote_commit=""
    tmpjson="$(mktemp)"
    trap 'rm -f "$tmpjson"' RETURN
    if ! fetch_json "$API_URL" "$tmpjson"; then
        return 2
    fi
    remote_commit="$(python3 -c '
import json, re, sys
try:
    d = json.load(open(sys.argv[1]))
except Exception:
    sys.exit(0)
body = d.get("body") or ""
m = re.search(r"commit\s+[`\s]*([0-9a-f]{7,40})", body, re.I)
print(m.group(1) if m else "")
' "$tmpjson" 2>/dev/null || true)"

    if [[ -z "$remote_commit" ]]; then
        echo "无法从 release notes 解析 commit，跳过版本比较"
        return 0
    fi
    echo "最新构建 commit : ${remote_commit:0:12}"
    echo "本地构建 commit : ${LOCAL_COMMIT:-（未安装预编译版）}"
    if [[ -n "$LOCAL_COMMIT" && "$remote_commit" == "$LOCAL_COMMIT"* ]]; then
        echo "结果: 已是最新构建，无需下载"
        return 0
    fi
    echo "结果: 有新构建可下载"
    return 1
}

if (( CHECK_ONLY )); then
    check_update || true
    exit 0
fi

# ---- 3. 下载并校验 ----
TMPDIR="$(mktemp -d)"
trap 'rm -rf "$TMPDIR"' EXIT

echo "== 下载 ${ASSET} =="
fetch_file "${BASE_URL}/${ASSET}.tar.gz" "${TMPDIR}/${ASSET}.tar.gz" "构建包" || exit 1
fetch_file "${BASE_URL}/${ASSET}.tar.gz.sha256" "${TMPDIR}/${ASSET}.tar.gz.sha256" "校验文件" || exit 1

echo "== 校验 SHA256 =="
(cd "$TMPDIR" && sha256sum -c "${ASSET}.tar.gz.sha256")

echo "== 解压并检查版本 =="
tar -xzf "${TMPDIR}/${ASSET}.tar.gz" -C "$TMPDIR" lax BUILD_INFO.txt
REMOTE_COMMIT="$(grep '^commit=' "$TMPDIR/BUILD_INFO.txt" | cut -d= -f2 || true)"

if (( ! FORCE )) && [[ -n "$LOCAL_COMMIT" && -n "$REMOTE_COMMIT" && "$REMOTE_COMMIT" == "$LOCAL_COMMIT"* && -x "$BIN_PATH" ]]; then
    echo "本地已是最新构建 (${REMOTE_COMMIT:0:7})，跳过覆盖（用 --force 强制）"
    exit 0
fi

# ---- 4. 覆盖本地二进制 ----
mkdir -p "$(dirname "$BIN_PATH")"
install -m 0755 "${TMPDIR}/lax" "$BIN_PATH"
[[ -n "$REMOTE_COMMIT" ]] && echo "$REMOTE_COMMIT" > "$STATE_FILE"

echo "== 完成 =="
echo "二进制: $BIN_PATH"
echo "构建版本: ${REMOTE_COMMIT:0:12}"
"$BIN_PATH" version 2>/dev/null || true
