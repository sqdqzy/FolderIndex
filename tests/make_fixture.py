"""Build deterministic test folders for FolderIndex snapshots and benchmarks.

    python tests/make_fixture.py            # tests/fixture   (rich nested sample)
    python tests/make_fixture.py --big 20000  # tests/big       (N flat files, stress test)
"""
import ctypes
import os
import shutil
import sys
import time

HERE = os.path.dirname(os.path.abspath(__file__))
FILE_ATTRIBUTE_HIDDEN = 0x2
FILE_ATTRIBUTE_SYSTEM = 0x4


def set_hidden(path, hidden=True):
    attrs = ctypes.windll.kernel32.GetFileAttributesW(path)
    if attrs != -1:
        if hidden:
            attrs |= FILE_ATTRIBUTE_HIDDEN
        else:
            attrs &= ~FILE_ATTRIBUTE_HIDDEN
        ctypes.windll.kernel32.SetFileAttributesW(path, attrs)


def touch(path, size=0, mtime=None, hidden=False):
    os.makedirs(os.path.dirname(path), exist_ok=True)
    with open(path, "wb") as f:
        if size > 0:
            f.truncate(size)          # keeps the fixture small/sparse on NTFS
    if mtime is not None:
        os.utime(path, (mtime, mtime))
    if hidden:
        set_hidden(path)


def ts(y, mo, d, h=9, mi=30):
    return time.mktime((y, mo, d, h, mi, 0, 0, 0, -1))


def build_fixture(root):
    if os.path.exists(root):
        shutil.rmtree(root)
    os.makedirs(root)

    # ---- root level files
    touch(os.path.join(root, "README.txt"), 1820, ts(2026, 3, 14, 10, 5))
    touch(os.path.join(root, "项目总览.md"), 4210, ts(2026, 6, 1, 21, 40))
    touch(os.path.join(root, "销售数据-2026.csv"), 88_400, ts(2026, 11, 11, 11, 11))
    touch(os.path.join(root, "年度日志.log"), 1_530_000, ts(2026, 12, 30, 23, 59))
    touch(os.path.join(root, "架构图.png"), 512_300, ts(2026, 8, 18, 15, 22))
    touch(os.path.join(root, "产品演示.mp4"), 48_200_000, ts(2026, 9, 9, 9, 9))
    touch(os.path.join(root, "部署脚本.sh"), 960, ts(2026, 5, 20, 8, 0))
    touch(os.path.join(root, "很长的文件名-" + "超长名称测试" * 9 + ".txt"), 2048, ts(2025, 1, 2, 3, 4))
    touch(os.path.join(root, ".secret-config"), 120, ts(2025, 4, 5, 6, 7), hidden=True)

    # ---- 项目资料 : 12 entries -> should be capped (5 shown + "还有 7 项")
    proj = os.path.join(root, "项目资料")
    os.makedirs(proj)
    files = [
        ("01-需求文档.md", 12_400, ts(2026, 1, 8, 9, 15)),
        ("02-设计稿.png", 2_340_000, ts(2026, 1, 20, 14, 2)),
        ("03-预算表.xlsx", 45_800, ts(2026, 2, 3, 10, 30)),
        ("04-会议纪要.docx", 31_200, ts(2026, 2, 11, 16, 45)),
        ("05-接口说明.txt", 8_900, ts(2026, 2, 18, 11, 0)),
        ("06-原型图.jpg", 1_204_000, ts(2026, 3, 2, 9, 50)),
        ("07-测试用例.xlsx", 66_300, ts(2026, 3, 15, 17, 20)),
        ("08-发布计划.md", 5_600, ts(2026, 4, 1, 8, 40)),
        ("09-合同.pdf", 890_000, ts(2026, 4, 22, 13, 5)),
        ("10-验收单.pdf", 420_000, ts(2026, 5, 6, 10, 10)),
        ("11-归档.zip", 15_600_000, ts(2026, 5, 30, 18, 0)),
        ("12-备份.rar", 8_900_000, ts(2026, 6, 12, 20, 30)),
    ]
    for name, size, mt in files:
        touch(os.path.join(proj, name), size, mt)

    # ---- 源代码 : sub folders (kept small so everything shows)
    src = os.path.join(root, "源代码")
    os.makedirs(src)
    touch(os.path.join(src, "main.c"), 9_800, ts(2026, 7, 1, 10, 0))
    touch(os.path.join(src, "util.c"), 4_200, ts(2026, 7, 1, 10, 2))
    touch(os.path.join(src, "README.md"), 1_500, ts(2026, 7, 2, 9, 30))
    deep = os.path.join(src, "模块", "解析器", "词法分析")
    os.makedirs(deep)
    touch(os.path.join(deep, "lexer.c"), 18_000, ts(2026, 7, 3, 11, 11))
    touch(os.path.join(deep, "lexer.h"), 2_100, ts(2026, 7, 3, 11, 12))
    touch(os.path.join(deep, "tests", "case_01.txt") if False else os.path.join(deep, "用例.txt"), 700, ts(2026, 7, 3, 11, 30))
    os.makedirs(os.path.join(src, "模块", "解析器", "语法分析"))
    touch(os.path.join(src, "模块", "解析器", "语法分析", "parser.c"), 22_500, ts(2026, 7, 4, 15, 0))
    touch(os.path.join(src, "模块", "构建脚本.bat"), 320, ts(2026, 7, 5, 8, 0))

    # ---- 素材 / 图片 : 15 images -> capped
    pics = os.path.join(root, "素材", "图片")
    os.makedirs(pics)
    for i in range(1, 16):
        touch(os.path.join(pics, "照片-%02d.jpg" % i), 300_000 + i * 41_312, ts(2026, 10, i, 14, i * 3))

    # ---- 素材 / 视频
    vids = os.path.join(root, "素材", "视频")
    os.makedirs(vids)
    touch(os.path.join(vids, "产品演示.mp4"), 48_200_000, ts(2026, 9, 9, 9, 9))
    touch(os.path.join(vids, "录屏-01.mp4"), 12_700_000, ts(2026, 9, 10, 10, 30))
    touch(os.path.join(vids, "片头.mkv"), 5_600_000, ts(2026, 9, 10, 10, 35))

    # ---- boundary folders: exactly 10 vs 11 files
    ten = os.path.join(root, "边界-10个文件")
    os.makedirs(ten)
    for i in range(1, 11):
        touch(os.path.join(ten, "file-%02d.txt" % i), 100 * i, ts(2026, 4, i, 8, 0))
    eleven = os.path.join(root, "边界-11个文件")
    os.makedirs(eleven)
    for i in range(1, 12):
        touch(os.path.join(eleven, "item-%02d.log" % i), 100 * i, ts(2026, 4, i, 9, 0))

    # ---- empty folder, hidden folder
    os.makedirs(os.path.join(root, "空文件夹"))
    git = os.path.join(root, ".git")
    os.makedirs(git)
    touch(os.path.join(git, "HEAD"), 23, ts(2026, 6, 1, 12, 0))
    touch(os.path.join(git, "config"), 210, ts(2026, 6, 1, 12, 0))
    set_hidden(git)

    # give the root folder a deterministic mtime
    os.utime(root, (ts(2026, 12, 31, 19, 0), ts(2026, 12, 31, 19, 0)))


def build_big(root, n):
    if os.path.exists(root):
        shutil.rmtree(root)
    os.makedirs(root)
    base = ts(2026, 1, 1, 0, 0)
    for i in range(n):
        name = "记录-%05d-%s.dat" % (i, ("报告" if i % 3 == 0 else "数据" if i % 3 == 1 else "备份"))
        with open(os.path.join(root, name), "wb") as f:
            f.truncate((i * 7919) % 500000)   # sparse: logical size only
        os.utime(os.path.join(root, name), (base + i * 60, base + i * 60))
    sub = os.path.join(root, "子目录")
    os.makedirs(sub)
    for i in range(12):
        touch(os.path.join(sub, "nested-%02d.txt" % i), 512, base + i * 3600)
    os.utime(root, (base, base))


def main():
    if "--big" in sys.argv:
        n = int(sys.argv[sys.argv.index("--big") + 1])
        root = os.path.join(HERE, "big")
        t0 = time.time()
        build_big(root, n)
        print("built", root, n, "files in %.2fs" % (time.time() - t0))
    else:
        root = os.path.join(HERE, "fixture")
        build_fixture(root)
        print("built", root)


if __name__ == "__main__":
    main()
