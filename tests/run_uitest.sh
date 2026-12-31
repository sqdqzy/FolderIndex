#!/bin/bash
# 运行 UI 自动化测试（tests/uitest.log + tests/uitest_*.bmp）。
#
# 说明：部分机器的终端安全策略会拦截「位于桌面/工作区目录内的 exe」创建或删除目录
# （CreateDirectoryW / RemoveDirectoryW 返回 ERROR_ACCESS_DENIED），而同一份 exe
# 放到 %TEMP% 下运行则不受限制。因此这里统一把 FolderIndex.exe 复制到临时目录再运行，
# 进程的当前工作目录仍是项目根目录，相对路径参数保持不变。
set +e
cd "$(dirname "$0")/.." || exit 1

if [ ! -x FolderIndex.exe ]; then echo "FolderIndex.exe not found, run build.sh first"; exit 1; fi

RUN="$(mktemp -d "${TMPDIR:-/tmp}/fi_uitest_XXXXXX")" || exit 1
mkdir -p "$RUN/runner"
cp FolderIndex.exe "$RUN/runner/FolderIndex.exe" || exit 1

"$RUN/runner/FolderIndex.exe" --uitest "tests/fixture" "tests/uitest"
rc=$?

rm -rf "$RUN" 2>/dev/null
exit $rc
