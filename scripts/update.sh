#!/usr/bin/env bash
# update.sh - 更新仓库并下载与本机 CPU 匹配的最新预编译 lax
#
# 用法:
#   scripts/update.sh                 # git pull + 下载最新构建覆盖 build/native/lax
#   scripts/update.sh --check-only    # 只检查是否有新构建，不下载、不覆盖
#   scripts/update.sh --no-pull       # 不执行 git pull，仅下载构建
#   scripts/update.sh --force         # 即使本地已是该版本也重新下载
#   scripts/update.sh --self-test     # 仅自测架构映射，不联网
#
set -euo pipefail

REPO="chinartcn/x-lang"
RELEASE_TAG="latest"
BASE_URL="https://github.com/${REPO}/releases/download/${RELEASE_TAG}"
API_URL="https://api.github.com/repos/${REPO}/releases/tags/${RELEASE_TAG}"

SCRIPT_DIR="$(cd "$(dirname "${BASH_SOURCE[0]}")" && pwd)"
REPO_ROOT="$(cd "${SCRIPT_DIR}/.." && pwd)"
BIN_PATH="${REPO_ROOT}/build/native/lax"
STATE_FILE="${REPO_ROOT}/.lax-build-commit"

DO_PULL=1
CHECK_ONLY=0
FORCE=0

usage() { sed -n '2,10p' "$0" | sed 's/^# \?//'; }

# 把 uname -m 映射到 CI 产物名
arch_to_asset() {
    case "$1" in
        x86_64|amd64)            echo "lax-linux-x86_64" ;;
        aarch64|arm64)           echo "lax-linux-aarch64" ;;
        armv7l|armv7*|armv8l|armhf) echo "lax-linux-armv7" ;;
        i386|i486|i586|i686)     echo "lax-linux-i686" ;;
        *) return 1 ;;
    esac
}

self_test() {
    local got want fail=0
    local cases=(
        "x86_64:lax-linux-x86_64"
        "amd64:lax-linux-x86_64"
        "aarch64:lax-linux-aarch64"
        "arm64:lax-linux-aarch64"
        "armv7l:lax-linux-armv7"
        "armv8l:lax-linux-armv7"
        "armhf:lax-linux-armv7"
        "i686:lax-linux-i686"
        "i386:lax-linux-i686"
    )
    for c in "${cases[@]}"; do
        got="$(arch_to_asset "${c%%:*}")"
        want="${c#*:}"
        if [[ "$got" == "$want" ]]; then
            printf '  [PASS] %-10s -> %s\n' "${c%%:*}" "$got"
        else
            printf '  [FAIL] %-10s -> %s (期望 %s)\n' "${c%%:*}" "$got" "$want"
            fail=1
        fi
    done
    if arch_to_asset "mips64" >/dev/null 2>&1; then
        echo "  [FAIL] 未知架构未被拒绝"; fail=1
    else
        echo "  [PASS] 未知架构被正确拒绝"
    fi
    echo "当前机器: $(uname -m) -> $(arch_to_asset "$(uname -m)")"
    exit "$fail"
}

while [[ $# -gt 0 ]]; do
    case "$1" in
        --check-only) CHECK_ONLY=1 ;;
        --no-pull)    DO_PULL=0 ;;
        --force)      FORCE=1 ;;
        --self-test)  self_test ;;
        -h|--help)    usage; exit 0 ;;
        *) echo "未知参数: $1" >&2; usage >&2; exit 2 ;;
    esac
    shift
done

for tool in curl tar sha256sum; do
    command -v "$tool" >/dev/null 2>&1 || { echo "缺少依赖: $tool" >&2; exit 1; }
done

ARCH="$(uname -m)"
ASSET="$(arch_to_asset "$ARCH")" || {
    echo "不支持的 CPU 架构: $ARCH（支持的架构: x86_64/aarch64/armv7l/armv8l/i686）" >&2
    exit 1
}
echo "== 架构: $ARCH -> $ASSET =="

# ---- 1. 更新源码 ----
if (( DO_PULL )); then
    echo "== 更新源码 =="
    cd "$REPO_ROOT"
    BEFORE="$(git rev-parse HEAD)"
    git pull --ff-only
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
    local json remote_commit=""
    if ! json="$(curl -fsSL "$API_URL" 2>/dev/null)"; then
        echo "无法查询 GitHub API（可能是网络问题或速率限制）" >&2
        return 2
    fi
    # 从 release notes 的 "commit \`SHA\`" 中提取
    remote_commit="$(printf '%s' "$json" | python3 -c '
import json, re, sys
try:
    d = json.load(sys.stdin)
except Exception:
    sys.exit(0)
body = d.get("body") or ""
m = re.search(r"commit\s+[`\s]*([0-9a-f]{7,40})", body, re.I)
print(m.group(1) if m else "")
' 2>/dev/null || true)"

    if [[ -z "$remote_commit" ]]; then
        echo "最新 release: $(printf '%s' "$json" | python3 -c 'import json,sys; print(json.load(sys.stdin).get("tag_name","?"))' 2>/dev/null || echo '?')"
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
curl -fL --retry 3 -o "${TMPDIR}/${ASSET}.tar.gz" \
    "${BASE_URL}/${ASSET}.tar.gz"
curl -fL --retry 3 -o "${TMPDIR}/${ASSET}.tar.gz.sha256" \
    "${BASE_URL}/${ASSET}.tar.gz.sha256"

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
